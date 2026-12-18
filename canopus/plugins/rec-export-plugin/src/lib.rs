mod protocol;

use std::sync::{Mutex, OnceLock};

use protocol::{
    cmd_close, cmd_del, cmd_get, cmd_getm, cmd_list, cmd_open, cmd_ping, default_save_filename,
    format_duration, format_recording_title, format_size, parse_chunk_frame, parse_text_response,
    supports_getm, RecordingEntry, TextResponse, BURST_WINDOW_CHUNKS, MAX_CHUNK_LEN, MODULE_ID,
    REFILL_BATCH_CHUNKS,
};

wit_bindgen::generate!({
    path: "wit",
    world: "psys-world-v4-canopusconnect",
    generate_all,
});

use crate::astrobox::psys_host_v4::canopusconnect::{self, Payload};
use crate::astrobox::psys_host_v4::device;
use crate::astrobox::psys_host_v4::dialog::{
    self, DialogButton, DialogInfo, DialogStyle, DialogType, FilterConfig,
};
use crate::astrobox::psys_host_v4::ui::{self, Element, ElementType, Event as UiEvent, FlexDirection};
use crate::exports::astrobox::psys_plugin_v4::canopusconnect as plugin_connect;
use crate::exports::astrobox::psys_plugin_v4::event as plugin_event;
use crate::exports::astrobox::psys_plugin_v4::lifecycle as plugin_lifecycle;

const MAX_RETRIES: u8 = 4;
const UI_PROGRESS_STEP_BYTES: u32 = 16 * 1024;
const WRITE_BATCH_BYTES: usize = (MAX_CHUNK_LEN as usize) * 6;

#[derive(Debug, Clone)]
struct TransferState {
    session_id: u64,
    file_name: String,
    display_name: String,
    total_size: u32,
    offset: u32,
    next_req_offset: u32,
    in_flight_chunks: u32,
    use_burst: bool,
    write_buf: Vec<u8>,
    flushing: bool,
    eof_received: bool,
    last_rendered_offset: u32,
    retries: u8,
}

#[derive(Debug, Default)]
struct PluginState {
    root_element_id: Option<String>,
    device_addr: Option<String>,
    device_name: Option<String>,
    listening: bool,
    module_version: Option<String>,
    status: String,
    recordings: Vec<RecordingEntry>,
    list_loading: bool,
    transfer: Option<TransferState>,
}

static STATE: OnceLock<Mutex<PluginState>> = OnceLock::new();

fn state() -> &'static Mutex<PluginState> {
    STATE.get_or_init(|| {
        Mutex::new(PluginState {
            status: "点击「刷新列表」连接手表 rec_export 模块".to_string(),
            ..Default::default()
        })
    })
}

async fn send_cmd(addr: &str, cmd: String) -> Result<(), String> {
    canopusconnect::send(addr.to_string(), MODULE_ID.to_string(), Payload::Text(cmd)).await
}

fn rerender_current() {
    let element_id = {
        let guard = state().lock().unwrap();
        guard.root_element_id.clone()
    };
    if let Some(id) = element_id {
        render_ui(&id);
    }
}

fn render_ui(element_id: &str) {
    let guard = state().lock().unwrap();

    let mut root = Element::new(ElementType::Div, None)
        .flex()
        .flex_direction(FlexDirection::Column)
        .padding(16)
        .width_full();

    let title = Element::new(ElementType::P, Some("手表录音导出 (o65m CanopusConnect)"))
        .size(18)
        .margin_bottom(6);

    let dev_label = match (&guard.device_name, &guard.device_addr, &guard.module_version) {
        (Some(name), Some(addr), Some(ver)) => {
            let mode = if supports_getm(Some(ver.as_str())) {
                "高速流式"
            } else {
                "兼容模式"
            };
            format!("已连接: {name} ({addr}) · rec_export v{ver} ({mode})")
        }
        (Some(name), Some(addr), None) => format!("设备: {name} ({addr})"),
        _ => "未检测到已连接手表，请先在 AstroBox / OronBox 连接设备".to_string(),
    };
    let dev_el = Element::new(ElementType::P, Some(&dev_label))
        .size(13)
        .text_color("#8892A0")
        .margin_bottom(10);

    let mut bar = Element::new(ElementType::Div, None)
        .flex()
        .flex_direction(FlexDirection::Row)
        .margin_bottom(12);

    let mut refresh_btn = Element::new(
        ElementType::Button,
        Some(if guard.list_loading {
            "正在扫描..."
        } else {
            "刷新列表"
        }),
    )
    .padding(10)
    .radius(8)
    .bg("#2B5BE8")
    .text_color("#FFFFFF")
    .margin_right(8)
    .on(UiEvent::Click, "refresh");

    if guard.transfer.is_some() || guard.list_loading {
        refresh_btn = refresh_btn.disabled();
    }
    bar = bar.child(refresh_btn);

    if guard.transfer.is_some() {
        let cancel_btn = Element::new(ElementType::Button, Some("取消导出"))
            .padding(10)
            .radius(8)
            .bg("#C93B3B")
            .text_color("#FFFFFF")
            .on(UiEvent::Click, "cancel-export");
        bar = bar.child(cancel_btn);
    }

    let status_text = if let Some(tx) = &guard.transfer {
        let pct = if tx.total_size > 0 {
            ((tx.offset as u64) * 100 / (tx.total_size as u64)).min(100)
        } else {
            0
        };
        format!(
            "正在导出 {} · {} / {} ({}%)",
            tx.display_name,
            format_size(tx.offset),
            format_size(tx.total_size),
            pct
        )
    } else {
        guard.status.clone()
    };

    let status_box = Element::new(ElementType::Div, None)
        .padding(10)
        .radius(8)
        .bg("#1E2430")
        .margin_bottom(12)
        .child(
            Element::new(ElementType::P, Some(&status_text))
                .size(13)
                .text_color("#D8E2F0"),
        );

    root = root
        .child(title)
        .child(dev_el)
        .child(bar)
        .child(status_box);

    if guard.recordings.is_empty() {
        let empty = Element::new(
            ElementType::P,
            Some("暂无录音文件（确认手表已启用 rec_export 模块并录有音频）"),
        )
        .size(13)
        .text_color("#8892A0");
        root = root.child(empty);
    } else {
        let busy = guard.transfer.is_some();
        for (i, rec) in guard.recordings.iter().enumerate() {
            let rec_title = format_recording_title(&rec.name);
            let meta = format!(
                "{} · {} · {} (16kHz Opus)",
                format_size(rec.size),
                format_duration(rec.duration_sec, rec.size),
                rec.name
            );

            let info_col = Element::new(ElementType::Div, None)
                .flex()
                .flex_direction(FlexDirection::Column)
                .child(
                    Element::new(ElementType::P, Some(&rec_title))
                        .size(14)
                        .text_color("#F2F5FA"),
                )
                .child(
                    Element::new(ElementType::P, Some(&meta))
                        .size(12)
                        .text_color("#8892A0"),
                );

            let mut export_btn = Element::new(ElementType::Button, Some("导出"))
                .padding(8)
                .radius(6)
                .bg("#1F8A4C")
                .text_color("#FFFFFF")
                .margin_right(6)
                .on(UiEvent::Click, &format!("export:{i}"));

            let mut del_btn = Element::new(ElementType::Button, Some("删除"))
                .padding(8)
                .radius(6)
                .bg("#6B2737")
                .text_color("#FFFFFF")
                .on(UiEvent::Click, &format!("del:{i}"));

            if busy {
                export_btn = export_btn.disabled();
                del_btn = del_btn.disabled();
            }

            let btn_row = Element::new(ElementType::Div, None)
                .flex()
                .flex_direction(FlexDirection::Row)
                .margin_top(6)
                .child(export_btn)
                .child(del_btn);

            let card = Element::new(ElementType::Div, None)
                .flex()
                .flex_direction(FlexDirection::Column)
                .padding(10)
                .radius(8)
                .bg("#161B24")
                .margin_bottom(8)
                .child(info_col)
                .child(btn_row);

            root = root.child(card);
        }
    }

    ui::render(element_id, root);
}

async fn ensure_connected_and_refresh() {
    let devices = device::get_connected_device_list().await;
    let Some(dev) = devices.into_iter().next() else {
        {
            let mut g = state().lock().unwrap();
            g.device_addr = None;
            g.device_name = None;
            g.listening = false;
            g.list_loading = false;
            g.status = "未找到已连接的手表，请先连接 REDMI Watch 5 eSIM".to_string();
        }
        rerender_current();
        return;
    };

    let need_listen = {
        let mut g = state().lock().unwrap();
        let changed = g.device_addr.as_deref() != Some(dev.addr.as_str()) || !g.listening;
        g.device_addr = Some(dev.addr.clone());
        g.device_name = Some(dev.name.clone());
        g.recordings.clear();
        g.list_loading = true;
        g.status = "正在建立 CanopusConnect 通道并获取录音列表...".to_string();
        changed
    };
    rerender_current();

    if need_listen {
        if let Err(err) = canopusconnect::listen(dev.addr.clone(), MODULE_ID.to_string()).await {
            {
                let mut g = state().lock().unwrap();
                g.listening = false;
                g.list_loading = false;
                g.status = format!("订阅 rec_export 失败: {err}");
            }
            rerender_current();
            return;
        }
        state().lock().unwrap().listening = true;
    }

    if let Err(err) = send_cmd(&dev.addr, cmd_ping()).await {
        {
            let mut g = state().lock().unwrap();
            g.list_loading = false;
            g.status = format!("发送 PING 失败（请检查手表端 rec_export 模块是否已激活）: {err}");
        }
        rerender_current();
    }
}

async fn start_export(idx: usize) {
    let (addr, entry, use_burst) = {
        let g = state().lock().unwrap();
        if g.transfer.is_some() {
            return;
        }
        let Some(addr) = g.device_addr.clone() else {
            return;
        };
        let Some(entry) = g.recordings.get(idx).cloned() else {
            return;
        };
        let use_burst = supports_getm(g.module_version.as_deref());
        (addr, entry, use_burst)
    };

    let display_name = format_recording_title(&entry.name);
    let save_name = default_save_filename(&entry.name);

    let session = match dialog::save_file_start(FilterConfig {
        multiple: false,
        extensions: vec!["opus".to_string()],
        default_directory: String::new(),
        default_file_name: save_name,
    })
    .await
    {
        Ok(s) => s,
        Err(_) => {
            state().lock().unwrap().status = "已取消保存".to_string();
            rerender_current();
            return;
        }
    };

    {
        let mut g = state().lock().unwrap();
        g.transfer = Some(TransferState {
            session_id: session.session_id,
            file_name: entry.name.clone(),
            display_name: display_name.clone(),
            total_size: entry.size,
            offset: 0,
            next_req_offset: 0,
            in_flight_chunks: 0,
            use_burst,
            write_buf: Vec::with_capacity(WRITE_BATCH_BYTES),
            flushing: false,
            eof_received: false,
            last_rendered_offset: 0,
            retries: 0,
        });
        g.status = format!("正在打开 {} ...", display_name);
    }
    rerender_current();

    if let Err(err) = send_cmd(&addr, cmd_open(&entry.name)).await {
        dialog::save_file_abort(session.session_id).await;
        {
            let mut g = state().lock().unwrap();
            g.transfer = None;
            g.status = format!("打开文件失败: {err}");
        }
        rerender_current();
    }
}

async fn cancel_export() {
    let (addr, tx) = {
        let mut g = state().lock().unwrap();
        let tx = g.transfer.take();
        g.status = "已取消导出".to_string();
        (g.device_addr.clone(), tx)
    };
    if let Some(tx) = tx {
        dialog::save_file_abort(tx.session_id).await;
    }
    if let Some(addr) = addr {
        let _ = send_cmd(&addr, cmd_close()).await;
    }
    rerender_current();
}

async fn confirm_and_delete(idx: usize) {
    let (addr, entry) = {
        let g = state().lock().unwrap();
        if g.transfer.is_some() {
            return;
        }
        let Some(addr) = g.device_addr.clone() else {
            return;
        };
        let Some(entry) = g.recordings.get(idx).cloned() else {
            return;
        };
        (addr, entry)
    };

    let display_name = format_recording_title(&entry.name);
    let res = dialog::show_dialog(
        DialogType::Alert,
        DialogStyle::Website,
        DialogInfo {
            title: "删除手表录音".to_string(),
            content: format!(
                "确定删除手表上的 {} ({}) 吗？此操作不可恢复。",
                display_name,
                format_size(entry.size)
            ),
            buttons: vec![
                DialogButton {
                    id: "confirm".to_string(),
                    primary: true,
                    content: "确认删除".to_string(),
                },
                DialogButton {
                    id: "cancel".to_string(),
                    primary: false,
                    content: "取消".to_string(),
                },
            ],
        },
    )
    .await;

    if res.clicked_btn_id != "confirm" {
        return;
    }

    if let Err(err) = send_cmd(&addr, cmd_del(&entry.name)).await {
        state().lock().unwrap().status = format!("删除请求发送失败: {err}");
        rerender_current();
    }
}

async fn handle_text_message(device_addr: &str, text: &str) {
    match parse_text_response(text) {
        TextResponse::Pong { version, .. } => {
            {
                let mut g = state().lock().unwrap();
                g.module_version = Some(version);
                g.recordings.clear();
            }
            let _ = send_cmd(device_addr, cmd_list(0)).await;
        }
        TextResponse::List(page) => {
            let next_start = {
                let mut g = state().lock().unwrap();
                g.recordings.extend(page.entries);
                let loaded = g.recordings.len() as u32;
                if page.returned > 0 && loaded < page.total {
                    Some(loaded)
                } else {
                    g.list_loading = false;
                    g.status = format!("已发现 {} 条录音", g.recordings.len());
                    None
                }
            };
            rerender_current();
            if let Some(start) = next_start {
                let _ = send_cmd(device_addr, cmd_list(start)).await;
            }
        }
        TextResponse::OkOpen { size, name } => {
            let first_cmd = {
                let mut g = state().lock().unwrap();
                if let Some(tx) = g.transfer.as_mut() {
                    tx.total_size = size;
                    tx.file_name = name;
                    tx.offset = 0;
                    tx.retries = 0;
                    tx.write_buf.clear();
                    tx.flushing = false;
                    tx.eof_received = false;
                    if tx.use_burst && size > 0 {
                        let total_chunks = size.div_ceil(MAX_CHUNK_LEN);
                        let initial = total_chunks.min(BURST_WINDOW_CHUNKS);
                        tx.next_req_offset = (initial * MAX_CHUNK_LEN).min(size);
                        tx.in_flight_chunks = initial;
                        Some(cmd_getm(0, initial))
                    } else {
                        tx.next_req_offset = MAX_CHUNK_LEN.min(size);
                        tx.in_flight_chunks = 1;
                        Some(cmd_get(0, MAX_CHUNK_LEN))
                    }
                } else {
                    None
                }
            };
            rerender_current();
            if let Some(cmd) = first_cmd {
                let _ = send_cmd(device_addr, cmd).await;
            }
        }
        TextResponse::OkDeleted { name } => {
            {
                let mut g = state().lock().unwrap();
                g.recordings.retain(|r| r.name != name);
                g.status = format!("已删除手表录音: {}", format_recording_title(&name));
            }
            rerender_current();
        }
        TextResponse::OkClosed => {}
        TextResponse::Err(reason) => {
            let aborted = {
                let mut g = state().lock().unwrap();
                g.list_loading = false;
                g.status = format!("手表返回错误: {reason}");
                g.transfer.take()
            };
            if let Some(tx) = aborted {
                dialog::save_file_abort(tx.session_id).await;
            }
            rerender_current();
        }
        TextResponse::Unknown(raw) => {
            state().lock().unwrap().status = format!("收到未知消息: {raw}");
            rerender_current();
        }
    }
}

/// Serialized write/finish drain loop: guarantees strict FIFO `save_file_write_chunk`
/// ordering even if the host dispatches `on_message` callbacks concurrently.
async fn drain_write_queue(device_addr: &str) {
    loop {
        enum DrainOp {
            Write { sid: u64, buf: Vec<u8> },
            Finish { sid: u64, display_name: String, total_bytes: u32 },
            Done,
        }

        let op = {
            let mut g = state().lock().unwrap();
            let Some(tx) = g.transfer.as_mut() else {
                return;
            };
            if !tx.write_buf.is_empty()
                && (tx.eof_received || tx.write_buf.len() >= WRITE_BATCH_BYTES)
            {
                DrainOp::Write {
                    sid: tx.session_id,
                    buf: std::mem::take(&mut tx.write_buf),
                }
            } else if tx.eof_received {
                let finished = g.transfer.take().unwrap();
                DrainOp::Finish {
                    sid: finished.session_id,
                    display_name: finished.display_name,
                    total_bytes: finished.offset,
                }
            } else {
                tx.flushing = false;
                DrainOp::Done
            }
        };

        match op {
            DrainOp::Write { sid, buf } => {
                if let Err(err) = dialog::save_file_write_chunk(sid, buf).await {
                    dialog::save_file_abort(sid).await;
                    {
                        let mut g = state().lock().unwrap();
                        g.transfer = None;
                        g.status = format!("写入本地文件失败: {err:?}");
                    }
                    let _ = send_cmd(device_addr, cmd_close()).await;
                    rerender_current();
                    return;
                }
            }
            DrainOp::Finish {
                sid,
                display_name,
                total_bytes,
            } => {
                let finish_res = dialog::save_file_finish(sid).await;
                let _ = send_cmd(device_addr, cmd_close()).await;
                {
                    let mut g = state().lock().unwrap();
                    g.status = match finish_res {
                        Ok(()) => {
                            format!("导出完成: {} ({})", display_name, format_size(total_bytes))
                        }
                        Err(e) => format!("保存收尾失败: {e:?}"),
                    };
                }
                rerender_current();
                return;
            }
            DrainOp::Done => return,
        }
    }
}

async fn handle_binary_message(device_addr: &str, bytes: &[u8]) {
    let parsed = match parse_chunk_frame(bytes) {
        Ok(frame) => frame,
        Err(err) => {
            let retry_cmd = {
                let mut g = state().lock().unwrap();
                let Some(tx) = g.transfer.as_mut() else {
                    return;
                };
                if tx.retries < MAX_RETRIES {
                    tx.retries += 1;
                    tx.in_flight_chunks = 1;
                    tx.next_req_offset = (tx.offset + MAX_CHUNK_LEN).min(tx.total_size);
                    Ok(cmd_get(tx.offset, MAX_CHUNK_LEN))
                } else {
                    let aborted = g.transfer.take().unwrap();
                    g.status = format!("校验失败超过重试上限: {err}");
                    Err(aborted.session_id)
                }
            };
            match retry_cmd {
                Ok(cmd) => {
                    let _ = send_cmd(device_addr, cmd).await;
                }
                Err(sid) => {
                    dialog::save_file_abort(sid).await;
                    let _ = send_cmd(device_addr, cmd_close()).await;
                    rerender_current();
                }
            }
            return;
        }
    };

    enum StepAction {
        Ignore,
        Retry {
            cmd: String,
        },
        Abort {
            session_id: u64,
        },
        Continue {
            next_cmd: Option<String>,
            redraw: bool,
            start_drain: bool,
        },
    }

    let action = {
        let mut g = state().lock().unwrap();
        let Some(tx) = g.transfer.as_mut() else {
            return;
        };

        if parsed.offset < tx.offset || tx.eof_received {
            StepAction::Ignore
        } else if parsed.offset > tx.offset {
            if tx.retries < MAX_RETRIES {
                tx.retries += 1;
                tx.in_flight_chunks = 1;
                tx.next_req_offset = (tx.offset + MAX_CHUNK_LEN).min(tx.total_size);
                StepAction::Retry {
                    cmd: cmd_get(tx.offset, MAX_CHUNK_LEN),
                }
            } else {
                let aborted = g.transfer.take().unwrap();
                g.status = format!(
                    "偏移量不匹配（期望 {} 收到 {}），导出中止",
                    aborted.offset, parsed.offset
                );
                StepAction::Abort {
                    session_id: aborted.session_id,
                }
            }
        } else {
            if !parsed.data.is_empty() {
                tx.write_buf.extend_from_slice(parsed.data);
            }
            tx.offset += parsed.data.len() as u32;
            tx.retries = 0;
            tx.in_flight_chunks = tx.in_flight_chunks.saturating_sub(1);

            let is_eof = parsed.eof || tx.offset >= tx.total_size;
            if is_eof {
                tx.eof_received = true;
            }

            let next_cmd = if is_eof {
                None
            } else if tx.use_burst {
                if tx.next_req_offset < tx.total_size
                    && tx.in_flight_chunks <= BURST_WINDOW_CHUNKS - REFILL_BATCH_CHUNKS
                {
                    let rem = (tx.total_size - tx.next_req_offset).div_ceil(MAX_CHUNK_LEN);
                    let want = rem.min(REFILL_BATCH_CHUNKS);
                    let req_off = tx.next_req_offset;
                    tx.next_req_offset =
                        (tx.next_req_offset + want * MAX_CHUNK_LEN).min(tx.total_size);
                    tx.in_flight_chunks += want;
                    Some(cmd_getm(req_off, want))
                } else if tx.in_flight_chunks == 0 && tx.offset < tx.total_size {
                    let rem = (tx.total_size - tx.offset).div_ceil(MAX_CHUNK_LEN);
                    let want = rem.min(BURST_WINDOW_CHUNKS);
                    let req_off = tx.offset;
                    tx.next_req_offset =
                        (tx.offset + want * MAX_CHUNK_LEN).min(tx.total_size);
                    tx.in_flight_chunks = want;
                    Some(cmd_getm(req_off, want))
                } else {
                    None
                }
            } else {
                tx.next_req_offset = (tx.offset + MAX_CHUNK_LEN).min(tx.total_size);
                tx.in_flight_chunks = 1;
                Some(cmd_get(tx.offset, MAX_CHUNK_LEN))
            };

            let redraw = !is_eof
                && tx.offset.saturating_sub(tx.last_rendered_offset) >= UI_PROGRESS_STEP_BYTES;
            if redraw {
                tx.last_rendered_offset = tx.offset;
            }

            let need_flush = is_eof || tx.write_buf.len() >= WRITE_BATCH_BYTES;
            let start_drain = if need_flush && !tx.flushing {
                tx.flushing = true;
                true
            } else {
                false
            };

            StepAction::Continue {
                next_cmd,
                redraw,
                start_drain,
            }
        }
    };

    match action {
        StepAction::Ignore => {}
        StepAction::Retry { cmd } => {
            let _ = send_cmd(device_addr, cmd).await;
        }
        StepAction::Abort { session_id } => {
            dialog::save_file_abort(session_id).await;
            let _ = send_cmd(device_addr, cmd_close()).await;
            rerender_current();
        }
        StepAction::Continue {
            next_cmd,
            redraw,
            start_drain,
        } => {
            if let Some(cmd) = next_cmd {
                let _ = send_cmd(device_addr, cmd).await;
            }
            if redraw {
                rerender_current();
            }
            if start_drain {
                drain_write_queue(device_addr).await;
            }
        }
    }
}

struct RecExportPlugin;

impl plugin_lifecycle::Guest for RecExportPlugin {
    async fn on_load() {
        ensure_connected_and_refresh().await;
    }
}

impl plugin_event::Guest for RecExportPlugin {
    async fn on_event(_event_type: plugin_event::EventType, _event_payload: String) -> String {
        String::new()
    }

    async fn on_ui_event(
        event_id: String,
        _ui_event: UiEvent,
        _event_payload: String,
    ) -> String {
        if event_id == "refresh" {
            ensure_connected_and_refresh().await;
        } else if event_id == "cancel-export" {
            cancel_export().await;
        } else if let Some(idx_str) = event_id.strip_prefix("export:") {
            if let Ok(idx) = idx_str.parse::<usize>() {
                start_export(idx).await;
            }
        } else if let Some(idx_str) = event_id.strip_prefix("del:") {
            if let Ok(idx) = idx_str.parse::<usize>() {
                confirm_and_delete(idx).await;
            }
        }
        String::new()
    }

    async fn on_ui_render(element_id: String) {
        {
            let mut g = state().lock().unwrap();
            g.root_element_id = Some(element_id.clone());
        }
        render_ui(&element_id);
    }

    async fn on_card_render(_card_id: String) {}
}

impl plugin_connect::Guest for RecExportPlugin {
    async fn on_message(device_addr: String, module: String, payload: Payload) {
        if module != MODULE_ID {
            return;
        }
        match payload {
            Payload::Text(text) => handle_text_message(&device_addr, &text).await,
            Payload::Binary(bytes) => handle_binary_message(&device_addr, &bytes).await,
        }
    }
}

export!(RecExportPlugin);
