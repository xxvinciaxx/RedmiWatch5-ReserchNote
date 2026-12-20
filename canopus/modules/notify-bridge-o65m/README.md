# `notify-bridge-o65m`（v0.1.0）

REDMI Watch 5 eSIM（`o65m` `3.110.078`）快应用托管通知、灵动胶囊与点击跳回路由桥接模块。

## 目录结构

- `Canopus.toml` — Canopus ABI v2 模块构建清单
- `notify_bridge.c` — Freestanding C99 守护模块（File IPC 扫描、持久化定时调度、倒计时胶囊刷新、点击写入 `notify_action.json` 并调用 `quickapp_launch_app`）
- `symbols/redmi-watch-5-esim-3.110.078.quickapp.quickapp_launch_app.json` — `quickapp_launch_app`（`0x60A49E85`）静态核验符号定义
- `quickapp_sdk/notify_client.js` — 快应用 ES Module SDK
- `motion_vg_pill_ex/` — `motion-vg-o65m` 交互式灵动胶囊 ABI 扩展头文件与补丁说明

## 构建与部署

1. 将本目录放入 `RedmiWatch5-ReserchNote/canopus/modules/notify-bridge-o65m/`。
2. 按 `motion_vg_pill_ex/motion_vg_pill_ex.patch.md` 更新 `motion-vg-o65m`（如暂不更新，`notify_bridge` 会自动降级到旧版 `show_pill` 或 `ctx->notify->post`）。
3. 使用 Canopus SDK 构建并推送：
   ```bash
   canopus build --module canopus/modules/notify-bridge-o65m --target redmi-watch-5-esim-3.110.078
   ```
4. 将 `quickapp_sdk/notify_client.js` 复制到快应用工程的 `src/common/`，并在首页 `onShow()` 调用 `notify.consumePendingAction(router)`。
