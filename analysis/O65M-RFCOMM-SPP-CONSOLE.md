# o65m (Redmi Watch 5 eSIM, FW 3.110.078) Bluetooth RFCOMM SPP / `euv_pty` Console Analysis

- **Firmware binary**: `vela_ap.bin` (unpacked AP image)
- **Load base**: `0x605C0000`
- **Size**: `0x014F6000` (`21,979,136` bytes)
- **SHA-256**: `5854008a0df5e2d2a04e0dc1187403bcbf56c7b0254d6c5d589cbb311457f400`
- **Verification script**: `scripts/audit_rfcomm_spp.py`

## 1. Correction to Earlier Notes (String VAs vs. Function VAs)

`analysis/NATIVE-DEBUG-AND-WAMR.md` previously referenced `0x6121CA6C` and `0x6121C954` as function addresses. Direct inspection of `vela_ap.bin` proves both are **`.rodata` string literals**:

| Rodata VA | Exact String |
| --- | --- |
| `0x6121CA6C` | `"miwear_rfcomm_server_init"` |
| `0x6121C954` | `"[%s] %s: %s rfcomm_pty_read_start \n"` |
| `0x6121CA30` | `"pty_open_callback"` |
| `0x6121CA44` | `"connection_state_callback"` |
| `0x6121CA60` | `"rfcomm_send"` |
| `0x6121C918` | `"[%s] %s: %s rfcomm_pty_read_stop \n"` |
| `0x6121C9FC` | `"[%s] %s: server_start failed, scn:%d, uuid: 0x%04x\n"` |
| `0x6121C9D8` | `"[%s] %s: spp register app failed\n"` |
| `0x6121C844` | `"[%s] %s: reopen fd %d\n"` |
| `0x6121C85C` | `"[%s] %s: euv_pty open failed\n"` |
| `0x6121C87C` | `"[%s] %s: euv_pty_init failed\n"` |
| `0x6121C8BC` | `"[%s] %s: ### [%s] port %d [SPP Disconnected]\n"` |
| `0x6121C8EC` | `"[%s] %s: ### [%s] port %d [SPP Connected]\n"` |

Literal-pool cross-references resolve all real Thumb-2 code to **`0x608EBE78`–`0x608EC3B6`** (plus `euv_pty_*` / `bt_*spp*` helpers at **`0x610D353C`–`0x610D6AE8`**).

## 2. Verified Function Map (ARM Thumb-2)

| Symbol | Entry VA | Callable VA | Role / Observed Prototype |
| --- | --- | --- | --- |
| `miwear_rfcomm_server_init` | `0x608EC34C` | `0x608EC34D` | `int(void)` — registers SPP callbacks, builds UUID16 `0x1101`, starts RFCOMM server on SCN `5` |
| `pty_open_callback` | `0x608EBEAC` | `0x608EBEAD` | Opens PTY fd (`O_RDWR = 3`), disables `ECHO` (`~0x08`), calls `euv_pty_init` and `euv_pty_read_start(..., 0x800, pty_read_cb)` |
| `connection_state_callback` | `0x608EBF84` | `0x608EBF85` | Handles SPP state `0` (Disconnected) and `2` (Connected); stores port & MTU, tears down PTY on disconnect |
| `pty_read_cb` | `0x608EC044` | `0x608EC045` | Forwards PTY read bytes to SPP TX (`0x61044754`); stops PTY reads if TX queue > `45` (`0x2D`) and arms 1000 ms timer |
| `spp_pty_timer_cb` | `0x608EC104` | `0x608EC105` | Restarts `euv_pty_read_start` once TX queue ≤ `14` (`0x0E`) |
| `rfcomm_send` | `0x608EC164` | `0x608EC165` | `int(const void *buf, int len, cb, void *arg)` — allocates `len + 0x20`, tracks 4096 B flow window, calls `euv_pty_write` |
| `pty_write_cb` | `0x608EBE78` | `0x608EBE79` | Updates completed byte counter (`g_rfcomm_ctx + 0x28`), invokes optional send callback, frees buffer |
| `rfcomm_async_cb` | `0x608EBF50` | `0x608EBF51` | Dispatches deferred send completion callback and frees 12-byte event struct |
| `rfcomm_pty_read_start_helper` | `0x608EC2E4` | `0x608EC2E5` | Resumes `euv_pty_read_start` when link is ready and TX queue ≤ `14` |
| `bt_app_init` | `0x608F43FC` | `0x608F43FD` | Calls `miwear_rfcomm_server_init` at `0x608F4412` during Bluetooth bring-up |
| `bt_uuid_create_uuid16` | `0x610D353C` | `0x610D353D` | `int(bt_uuid_t *out, uint16_t uuid16)` |
| `bt_spp_register_app` | `0x610D6A8C` | `0x610D6A8D` | `void *(void *ins, const spp_callbacks_t *cbs)` |
| `bt_sal_spp_server_start` | `0x610D6AE8` | `0x610D6AE9` | `int(void *ins, void *handle, uint8_t scn, const bt_uuid_t *uuid, int max_conn)` |
| `euv_pty_init` | `0x610D3BA0` | `0x610D3BA1` | `euv_pty_t *(uv_loop_t *loop, int fd, int type)` |
| `euv_pty_read_start` | `0x610D3A3C` | `0x610D3A3D` | `int(euv_pty_t *pty, size_t size, read_cb_t cb)` |
| `euv_pty_read_stop` | `0x610D3AFC` | `0x610D3AFD` | `int(euv_pty_t *pty)` |
| `euv_pty_write` | `0x610D3B28` | `0x610D3B29` | `int(euv_pty_t *pty, const void *buf, size_t len, write_cb_t cb)` |

## 3. Verified Protocol & Runtime Parameters

- **SPP UUID16**: `0x1101` (`movw r1, #0x1101` at `0x608EC364`)
- **RFCOMM Server Channel Number (SCN)**: `5` (`movs r2, #5` at `0x608EC376`)
- **Max connections / server flag**: `1` (`movs r5, #1` at `0x608EC362`, passed on stack `[sp]`)
- **Callback table (`0x6121CAF8`)**:
  - `+0x00`: `0x00000000`
  - `+0x04`: `0x608EBEAD` (`pty_open_callback`)
  - `+0x08`: `0x608EBF85` (`connection_state_callback`)
- **Context global `g_rfcomm_ctx` (`0x61B7F770`)**:
  - `+0x08`: active port (`int32_t`, `-1` when disconnected)
  - `+0x0C`: negotiated MTU (`uint16_t`, `0xFFFF` when disconnected)
  - `+0x10`: SPP app handle from `bt_spp_register_app`
  - `+0x14`: `euv_pty_t *` handle from `euv_pty_init`
  - `+0x18`: `uint8_t pty_opened`
  - `+0x19`: `uint8_t pty_suspended`
  - `+0x1C`: backpressure resume timer handle (`1000 ms`)
  - `+0x20..+0x2F`: TX submitted & completed 64-bit byte counters (`4096 B` window)
- **Backpressure thresholds**:
  - High watermark: `45` (`cmp r0, #0x2d; bhi` at `0x608EC060`) → `euv_pty_read_stop` + 1000 ms timer
  - Low watermark: `14` (`cmp r0, #0xe; bhi` at `0x608EC116`) → `euv_pty_read_start(..., 0x800, pty_read_cb)`

## 4. Key Disassembly Excerpts

### `miwear_rfcomm_server_init` (`0x608EC34C`)

```asm
0x608ec34c: push   {r4, r5, r7, lr}
0x608ec352: bl     #0x608e58bc                 ; get bt_instance
0x608ec356: ldr    r1, [pc, #0x60]             ; 0x6121caf8 (spp_callbacks)
0x608ec358: bl     #0x610d6a8c                 ; bt_spp_register_app
0x608ec35c: ldr    r4, [pc, #0x5c]             ; 0x61b7f770 (g_rfcomm_ctx)
0x608ec35e: str    r0, [r4, #0x10]             ; ctx->spp_handle = handle
0x608ec360: cbz    r0, #0x608ec3a6             ; log "spp register app failed"
0x608ec362: movs   r5, #1
0x608ec364: movw   r1, #0x1101                 ; UUID16 = 0x1101 (SPP)
0x608ec368: adds   r0, r7, #4
0x608ec36a: bl     #0x610d353c                 ; bt_uuid_create_uuid16
0x608ec36e: bl     #0x608e58bc                 ; get bt_instance
0x608ec372: ldr    r1, [r4, #0x10]             ; spp_handle
0x608ec374: adds   r3, r7, #4                  ; &uuid
0x608ec376: movs   r2, #5                      ; scn = 5
0x608ec378: str    r5, [sp]                    ; flag/max_conn = 1
0x608ec37a: bl     #0x610d6ae8                 ; bt_sal_spp_server_start
```

### `pty_open_callback` (`0x608EBEAC`)

```asm
0x608ebeac: push   {r4, r7, lr}
0x608ebeb2: movs   r1, #3                      ; O_RDWR
0x608ebeb4: ldr    r0, [r7, #0x30]             ; pty device path
0x608ebeb6: bl     #0x60b75ffc                 ; open(path, O_RDWR)
0x608ebed2: bl     #0x606066a0                 ; tcgetattr(fd, &tio)
0x608ebeda: bic    r3, r3, #8                  ; tio.c_lflag &= ~ECHO
0x608ebee4: bl     #0x606066b0                 ; tcsetattr(fd, TCSANOW, &tio)
0x608ebee8: bl     #0x608ecc00                 ; bt_loop_getter()
0x608ebeec: mov    r1, r4                      ; fd
0x608ebeee: movs   r2, #2                      ; type = 2
0x608ebef0: bl     #0x610d3ba0                 ; euv_pty_init(loop, fd, 2)
0x608ebefa: mov.w  r1, #0x800                  ; 2048-byte read buffer
0x608ebefe: ldr    r2, [pc, #0x44]             ; 0x608ec045 (pty_read_cb)
0x608ebf00: bl     #0x610d3a3c                 ; euv_pty_read_start
```

## 5. Activation & Offline Console Notes

- `miwear_rfcomm_server_init` is **already invoked automatically** during normal Bluetooth initialization (`bt_app_init` at `0x608F4412`). No separate firmware patch is required to start the SPP server on SCN `5` (`UUID 0x1101`).
- Because the stock `btport` SPP bridge already owns the `euv_pty` master/slave pair with `ECHO` disabled, connecting a host Bluetooth RFCOMM client to **channel 5** provides a direct bidirectional serial stream bridged to the watch-side PTY without requiring IP/`bt-net`.
- **Important**: On paired Linux/macOS hosts, verify whether `miwear_bluetooth` expects companion framing (e.g., MiWear L2 packetization above `rfcomm_send`) versus raw NSH bytes before binding `getty`/`nsh` directly to the slave PTY.
- On the watch side, **do not** modify `target.toml` or `canopus_target_config.h` blindly; symbol JSONs in `Canopus` (`targets/redmi-watch-5-esim-3.110.078/symbols/`) record the static-recovered addresses for future supervised module experiments.

## 6. Reproducing the Audit

```bash
python3 scripts/audit_rfcomm_spp.py --bin /tmp/vela_ap.bin
```
