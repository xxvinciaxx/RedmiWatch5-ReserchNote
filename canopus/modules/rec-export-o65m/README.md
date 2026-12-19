# rec_export (o65m 3.110.078)

Export stock REDMI Watch 5 eSIM voice recordings (`/data/app/recorder`, Ogg Opus 16 kHz mono, named `%lld` / `%lld-%02d` with no extension) via **two modes**:

1. **High-speed `bt-net` plain-HTTP PUT push (`v1.2.1+`, unthrottled, 5–8x faster than BLE L2)**:
   - Open **Canopus Manager → 录音导出** on the watch and tap **「一键高速导出全部录音」** (or trigger remotely via CanopusConnect `PUSH` / `PUSH_ALL`).
   - Spawns a low-priority background NuttX `curl -T` task (`prio = 60`, `stack = 16 KB`) via verified firmware `task_create` (`0x605c8811`) + `waitpid` (`0x605c569d`) + `curl_main` (`0x60769255`) so the watch UI stays responsive.
   - `v1.3.0` adds true HTTP resumable upload & already-uploaded skip: probes `GET /upload_status/<name>?size=<N>` before uploading, skips `DONE` files, resumes `PARTIAL <offset>` via `curl -C <offset> -T` (`Content-Range`), and scales `--max-time` dynamically (300–7200 s) for large recordings.
   - `v1.2.4` adds persistent failed-recording tracking (`failed_list.txt` in module storage), an on-watch **「仅导出失败的录音」** retry button, and `PUSH_FAILED` / `LIST_FAILED` CanopusConnect commands so partial failures can be retried without re-uploading already succeeded recordings.
   - `v1.2.3` restores safe `--limit-rate 100k` pacing, adds a `500 ms` inter-file cooldown, reuses a single periodic poll timer across batches, and bumps `CURL_TASK_STACK` to `20 KB` to prevent `bt-net` / NuttX IOB exhaustion reboots on LAN transfers.
   - `v1.2.2` adds an on-watch **「修改电脑接收 IP」** sub-page (common LAN subnet presets + per-octet `+100/+10/+1/-1/-10/0` editor) so Windows/macOS/Linux users without the debug bridge can set a PC LAN receiver IP directly on the watch.
   - `v1.2.1` removes the artificial `--limit-rate 120k` cap (read-only Flash reads do not hold the LittleFS write lock), passes `-H "Expect:"` (kept in `SHF_STRINGS` for `elf-verifier`) to eliminate `Expect: 100-continue` RTT stalls, and tightens `CURL_POLL_MS` from `1000 ms` to `200 ms` for faster multi-file sequencing.
   - Default receiver URL: `http://127.0.0.1:8768` (pairs with zero-dependency Python hub [`rec_export_server/rec_server.py`](../../../rec_export_server/rec_server.py) running directly in **Android Termux** over `bt-net`, even offline without Wi-Fi, or on Windows/macOS/Linux PCs).
   - **Beginner-friendly setup guide**: see [`rec_export_server/README.md`](../../../rec_export_server/README.md).
2. **100% backward-compatible CanopusConnect BLE L2 (`0x43`) fallback (`~20 KB/s`)**:
   - Works out of the box with phone-side AstroBox / OronBox plugins.

## Protocol (`module_id = "rec_export"`)

Strict 1-request = 1-response framing to fit Canopus Supervisor's 2-slot outgoing event queue (`CANOPUS_CONNECT_DATA_MAX = 480`).

### BLE L2 Chunked Transfer Commands (v1.0.0+)
- `PING` -> TEXT `PONG rec_export 1.3.0`
- `LIST [start]` -> TEXT `LIST <total> <start> <returned>\n<idx> <size> <dur_sec> <name>\n...`
- `OPEN <filename>` -> TEXT `OK <size> <filename>` or `ERR <reason>`
- `GET <offset> <len>` -> BINARY 12-byte little-endian header + up to 464 bytes of payload:
  - `[0..1]`: `'R'`, `'E'`
  - `[2..3]`: `flags` (`u16` LE, bit 0 = EOF)
  - `[4..7]`: `offset` (`u32` LE)
  - `[8..9]`: `data_len` (`u16` LE)
  - `[10..11]`: `crc16` (`u16` LE, CRC-16/CCITT-FALSE, poly `0x1021`, init `0xFFFF`)
- `GETM <offset> <count>` -> Zero-deadlock burst stream (up to 6 chunks/burst, 10 ms background pump on BUSY)
- `CLOSE` -> TEXT `OK CLOSED`
- `DEL <filename>` -> TEXT `OK DEL <filename>` or `ERR <reason>`

### High-Speed `bt-net` Push Commands (v1.2.0+)
- `GET_URL` -> TEXT `OK URL <base_url>` (default `http://127.0.0.1:8768`, stored in module-private `server_url.txt`)
- `SET_URL <base_url>` -> TEXT `OK URL <base_url>` or `ERR BAD_URL`
- `PUSH <filename> [base_url]` -> TEXT `OK PUSH_START 1 <filename>` or `ERR <BUSY|BAD_NAME|NOT_FOUND|BAD_URL|PUSH_FAIL>`
- `PUSH_ALL [base_url]` -> TEXT `OK PUSH_START <count>` or `ERR <EMPTY|BUSY|BAD_URL|PUSH_FAIL>`
- `PUSH_FAILED [base_url]` -> TEXT `OK PUSH_START <count>` or `ERR <NO_FAILED|BUSY|BAD_URL|PUSH_FAIL>`
- `LIST_FAILED` -> TEXT `FAILED <count>\n<name1>\n...`
- `PUSH_STATUS` -> TEXT `STATUS <idle|running|done|error> <done>/<total> <ok> <fail> [cur_file]`

## Build

```bash
export CANOPUS_ROOT=/Users/vvvv/redmiwatch5esim/Canopus
"$CANOPUS_ROOT/target/release/canopus" build --manifest canopus/modules/rec-export-o65m/Canopus.toml
"$CANOPUS_ROOT/target/release/canopus" package --manifest canopus/modules/rec-export-o65m/Canopus.toml --output out_canopus/rec_export-1.3.0.canopus
```
