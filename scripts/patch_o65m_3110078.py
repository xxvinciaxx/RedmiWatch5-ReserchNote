#!/usr/bin/env python3
"""
patch_o65m_3110078.py — Strictly verified constant/table patcher for
REDMI Watch 5 eSIM (o65m, FW 3.110.078) OTA zip (vela_ap.bin + opt-in vela_sensor.bin).
"""

import argparse
import hashlib
import os
import sys
import zipfile
from typing import Callable, List, Tuple

EXPECTED_AP_SIZE = 21_979_136
EXPECTED_AP_SHA256 = "5854008a0df5e2d2a04e0dc1187403bcbf56c7b0254d6c5d589cbb311457f400"
BASE_ADDR = 0x605C0000

EXPECTED_SENSOR_SIZE = 876_544
EXPECTED_SENSOR_SHA256 = "42a771bd3a993563434ac3ef869b0912e8d25cca4c43c582720ccc0f0645254b"
SENSOR_BASE_ADDR = 0x0000A000

# Pre-verified constant/data table expectations (file offsets in vela_ap.bin)
QA_LIMIT_OFF = 0x4882D4
QA_LIMIT_EXPECT = bytes.fromhex("132826dc")
QA_LIMIT_ORIG = bytes.fromhex("1328")
QA_LIMIT_NEW = bytes.fromhex("ff28")

WF_LIMIT_OFF = 0x55EC10
WF_LIMIT_EXPECT = bytes.fromhex("132c01d9")
WF_LIMIT_ORIG = bytes.fromhex("132c")
WF_LIMIT_NEW = bytes.fromhex("ff2c")

QA_SPACE_OFF = 0x4882F4
WF_SPACE_OFF = 0x55EC2E
SPACE_EXPECT = bytes.fromhex("b2f1af5f73f10003")
SPACE_ORIG = bytes.fromhex("b2f1af5f")
SPACE_NEW = bytes.fromhex("b2f1007f")  # cmp.w r2, #0x02000000 (32 MB)

MENU_TABLE_OFF = 0x14AD49C
MENU_ENTRY_SIZE = 28
MENU_ENTRY_0_EXPECT = bytes.fromhex("b0622961502b296100000000350000000a0000002d69a76000000000")
MENU_ENTRY_6_EXPECT = bytes.fromhex("f46329612464296100000000370000000a0000002d69a76000000000")

PPG_TABLE_SLOT_OFF = 0x12BA458
PPG_TABLE_SLOT_ORIG = bytes.fromhex("a82c2161")  # ORB_ID(sensor_humi) = 0x61212CA8
PPG_TABLE_SLOT_NEW = bytes.fromhex("18302161")   # ORB_ID(sensor_ppgd) = 0x61213018

HUMI_CB_OFF = 0x7A9608  # VA 0x60D69608 (120-byte batch loop unpacking all 24B sensor_ppgd samples)
HUMI_CB_ORIG = bytes.fromhex(
    "f0b587b004afd0b31546c2b3d0e93d23"
    "014650f8046c0c1f304627f1c9fe18b3"
    "d5ed027afdeee77a304617ee901a28f1"
    "55fa9fed197b01238ded007b03970293"
    "d4e93e23c7e90001304628f165fb0b46"
    "0246304627f1ccfed7e90023304627f1"
    "c7fe0c37bd46f0bd0d4a40f293130320"
    "0c49009239f08eff"
)
HUMI_CB_NEW = bytes.fromhex(
    "2de9f04188b006af98b392b3182b30d3"
    "154602eb0308d0e93d2350f8046c041f"
    "304627f1c5fe20b3d4e93e23032b20d0"
    "a968304628f152fa9fed177b01238ded"
    "007b03970293d4e93e23c7e900013046"
    "28f162fb0b460246304627f1c9fed7e9"
    "0023304627f1c4fe183505f118034345"
    "dad908b0bde8f081"
)
HUMI_CB_LIT_OFF = 0x7A96A0  # VA 0x60D696A0 (JS_UNDEFINED literal loaded by vldr d7, [pc, #92])
HUMI_CB_LIT_EXPECT = bytes.fromhex("0000000003000000")

# Enforce 40 ms (25 Hz, unbatched batch=0) on jse_sensor Humidity slot (magic == 8)
PPG_DEFAULT_INTERVAL_OFF = 0x7A9F72  # VA 0x60D69F72 ("get interval failed" log block)
PPG_DEFAULT_INTERVAL_EXPECT = bytes.fromhex("40f20e3303208f4a9649009539f00dfb")
PPG_DEFAULT_INTERVAL_NEW = bytes.fromhex("b9f1080f04d128237b6100f0dbb800bf")

PPG_FIRST_SUB_BR_OFF = 0x7AA1A0  # VA 0x60D6A1A0 (1st-subscribe missing-interval branch)
PPG_FIRST_SUB_BR_EXPECT = bytes.fromhex("e9e6")
PPG_FIRST_SUB_BR_NEW = bytes.fromhex("e7e6")

# Background QuickApp keep-alive: disable 60s music_timeout_cb kill (VA 0x60A49018)
QAPP_BG_TIMEOUT_OFF = 0x489018
QAPP_BG_TIMEOUT_EXPECT = bytes.fromhex("90b58fb0144c02af")
QAPP_BG_TIMEOUT_NEW = bytes.fromhex("7047")  # bx lr

# Watchface Compass widget (app_id 0x18) -> Heart Rate Broadcast (0x00160038)
WF_CLICK_CMP_OFF = 0x96F878  # VA 0x60F2F878: cmp r5, #0x42 -> cmp r5, #0x18
WF_CLICK_CMP_EXPECT = bytes.fromhex("422dc7e91386")
WF_CLICK_CMP_NEW = bytes.fromhex("182d")

WF_CLICK_BODY_OFF = 0x96F8EA  # VA 0x60F2F8EA: str r1, [r7, #8]; nop*2; ldr r3, [pc, #0x94]; nop; ldr r3, [r3, #4]; nop
WF_CLICK_BODY_EXPECT = bytes.fromhex("c7e905132549254b79629b683a739847")
WF_CLICK_BODY_NEW = bytes.fromhex("b96000bf00bf254b00bf5b6800bf")

WF_CLICK_LIT_OFF = 0x96F97C  # VA 0x60F2F97C: "com.synapsor.watch.xiaomi" -> 0x00160038
WF_CLICK_LIT_EXPECT = bytes.fromhex("207d9061")
WF_CLICK_LIT_NEW = bytes.fromhex("38001600")

# Persistent background Heart Rate Broadcast (--hr-broadcast-bg):
# 1) Unblock crown/key hijack in hook_on_keyevent (VA 0x60B4EF5A: bne -> nop)
HR_BG_KEYHOOK_OFF = 0x58EF5A
HR_BG_KEYHOOK_EXPECT = bytes.fromhex("78d12b68")
HR_BG_KEYHOOK_NEW = bytes.fromhex("00bf")

# 2) Compact hr_boardcasting on_destroy (VA 0x60A544D4..0x60A5450F):
#    zeroes all 7 UI pointers and returns without stopping BLE HRS or clearing g_hr_broadcast_running;
#    places explicit hr_broadcast_stop() helper at VA 0x60A544F8 (stop_adv + disconnect + deinit + flag=0)
HR_BG_DESTROY_OFF = 0x4944D4
HR_BG_DESTROY_EXPECT = bytes.fromhex(
    "01f016f901f042f900f0baff0c490d4b0c600d480d4a0e490e4d0f4e1c600460"
    "0e4b14600c6006200d4a0e4934602c60b2f730f00c4b1c70f8bd00bf"
)
HR_BG_DESTROY_NEW = bytes.fromhex(
    "0f4b1c600f4b1c600f4b1c600f4b1c600f4b1c600f4b1c600f4b1c60f8bd00bf"
    "00bf00bf08b501f003f901f02ff900f0a7ff00220c4b1a7008bd00bf"
)

# 3) Explicit Quit button in hr.boardcast (hr_quit.settings callback, VA 0x60A54AAC):
#    calls hr_broadcast_stop() (VA 0x60A544F8) when user taps Quit, then closes page
HR_BG_QUIT_BNE_OFF = 0x494AB8
HR_BG_QUIT_BNE_EXPECT = bytes.fromhex("0ad12c22")
HR_BG_QUIT_BNE_NEW = bytes.fromhex("0cd1")

HR_BG_QUIT_TAIL_OFF = 0x494AD0
HR_BG_QUIT_TAIL_EXPECT = bytes.fromhex("3037bd4680bd00bf")
HR_BG_QUIT_TAIL_NEW = bytes.fromhex("fff712fd0cb080bd")

# Watchface Compass widget (app_id 0x18) -> Start HR Broadcast + Launch Outdoor Cycling (sport_id=6):
# Calls app_heartrate_init (0x60A5531C) + app_heartrate_start_adv (0x60A554C4), sets g_hr_broadcast_running=1,
# then calls launch_sport_checked(6) (0x60AB140C, ride_outdoor.sport)
WF_RIDE_BODY_OFF = 0x96F8D6  # VA 0x60F2F8D6..0x60F2F8FB (38 bytes)
WF_RIDE_BODY_EXPECT = bytes.fromhex(
    "3d1d2c2200212846c5f693dd09222549264b2846c7e905132549254b79629b683a739847d5e7"
)
WF_RIDE_BODY_NEW = bytes.fromhex(
    "25f721f525f7f3f5274b01221a70062081f791f53d1ddce700bf00bf00bf00bf00bf00bf00bf"
)
WF_RIDE_LIT_NEW = bytes.fromhex("e0d5b861")  # VA 0x61B8D5E0 (g_hr_broadcast_running)

# LVGL indev interaction responsiveness defaults (VA 0x60A0A49C)
UI_INDEV_PARAMS_OFF = 0x44A49C
UI_INDEV_PARAMS_EXPECT = bytes.fromhex("0a0a033290016400")
UI_INDEV_PARAMS_NEW = bytes.fromhex("060703282c015000")

# LVGL indev polling period: 16ms (62.5Hz) -> 8ms (125Hz) to avoid beat-frequency
# lag against the 60Hz (16ms) display refresh timer (VA 0x60A0A45A: movs r1, #0x10)
UI_INDEV_POLL_OFF = 0x44A45A
UI_INDEV_POLL_EXPECT = bytes.fromhex("1021")
UI_INDEV_POLL_NEW = bytes.fromhex("0821")

# FreeType glyph cache (VA 0x60A5B332): lv_freetype_init(faces=8, sizes=16, bytes=64KB)
# -> sizes=32, bytes=255KB (4x glyph cache, eliminates repeated CJK rasterization spikes)
FT_CACHE_OFF = 0x49B332
FT_CACHE_EXPECT = bytes.fromhex("40221021")  # movs r2, #0x40; movs r1, #0x10
FT_CACHE_NEW = bytes.fromhex("ff222021")     # movs r2, #0xff; movs r1, #0x20

# Optional: disable per-frame opacity recomputation during TileView swipe
# VA 0x60B24920 (tileview_page_change_opa): prologue -> bx lr; nop
TILEVIEW_OPA_OFF = 0x564920
TILEVIEW_OPA_EXPECT = bytes.fromhex("b0b584b0")
TILEVIEW_OPA_NEW = bytes.fromhex("704700bf")

# Keep QuickApps when connected to official iOS Mi Fitness (phone_type == 2)
IOS_QA_STATE_OFF = 0x48ABB0  # VA 0x60A4ABB0 (system_state_change_cb)
IOS_QA_STATE_EXPECT = bytes.fromhex("2ed1")
IOS_QA_STATE_NEW = bytes.fromhex("2ee0")     # b 0x60a4ac10

IOS_QA_REG_OFF = 0x48AC9C    # VA 0x60A4AC9C (quickapp_register_app)
IOS_QA_REG_EXPECT = bytes.fromhex("1fd1")
IOS_QA_REG_NEW = bytes.fromhex("1fe0")       # b 0x60a4acde

IOS_QA_BOOT_OFF = 0x48AFE0   # VA 0x60A4AFE0 (register_based_on_phone)
IOS_QA_BOOT_EXPECT = bytes.fromhex("18d1")
IOS_QA_BOOT_NEW = bytes.fromhex("18e0")      # b 0x60a4b014

# Prevent QuickApp JS timers from being stopped in background / screen-off
# VA 0x60D6AD18 (AIOTJS::__timer_run bound to stopTimer/resumeTimer only)
QAPP_STOP_TIMER_OFF = 0x7AAD18
QAPP_STOP_TIMER_EXPECT = bytes.fromhex("2de9f04385b0")
QAPP_STOP_TIMER_NEW = bytes.fromhex("012001217047")  # movs r0, #1; movs r1, #1; bx lr (JS_TRUE)

# Disable Xiaomi telemetry daemon (`onetrack &`) inside embedded NSHInitVol /etc/init.d/rcS
# File payload lies >4 MB past the 512-byte ROMFS superblock checksum region (zero checksum impact)
RCS_ONETRACK_OFF = 0x112EFAA  # VA 0x616EEFAA
RCS_ONETRACK_EXPECT = b"onetrack &\nif [ -d /data/running ]"
RCS_ONETRACK_NEW = b"#onetrack "

# Disable background power_log daemon in embedded rcS (VA 0x616EEF9E)
RCS_POWER_LOG_OFF = 0x112EF9E
RCS_POWER_LOG_EXPECT = b"power_log &"
RCS_POWER_LOG_NEW = b"#power_log "

# Disable eSIM RIL trace logging in embedded rcS (VA 0x616EEB61)
RCS_RIL_TRACE_OFF = 0x112EB61
RCS_RIL_TRACE_EXPECT = b"set OFONO_RIL_TRACE 1"
RCS_RIL_TRACE_NEW = b"set OFONO_RIL_TRACE 0"

# Disable offline_log (`log_service`) in embedded NSHInitVol /etc/init.d/rc.sysinit (VA 0x616EE5E3)
RCS_OFFLINE_LOG_OFF = 0x112E5E3
RCS_OFFLINE_LOG_EXPECT = b"offline_log start &"
RCS_OFFLINE_LOG_NEW = b"#offline_log start "

# Silence dvfs_cpufreq_notifier per-transition syslog() call (`bl 0x60606568` at VA 0x60F6374A)
DVFS_LOG_BL_OFF = 0x9A374A
DVFS_LOG_BL_EXPECT = bytes.fromhex("a2f60ddf")
DVFS_LOG_BL_NEW = bytes.fromhex("00bf00bf")  # nop; nop

# Telemetry & analytics stub patches:
# - RET0_STUB: movs r0, #0; bx lr (for void / int==0 OK / NULL-safe ptr returns)
# - RET1_STUB: movs r0, #1; bx lr (for bool-returning start/stop helpers so callers take the clean path)
RET0_STUB = bytes.fromhex("00207047")
RET1_STUB = bytes.fromhex("01207047")
TELEMETRY_STUBS = [
    (0x3C4A98, bytes.fromhex("f0b583b0"), RET0_STUB, "event_track_active_start"),
    (0x3C4B34, bytes.fromhex("2de9f04f"), RET0_STUB, "event_track_active_stop"),
    (0x3C4CEC, bytes.fromhex("f0b583b0"), RET1_STUB, "event_track_app_event_start"),
    (0x3C4D88, bytes.fromhex("2de9f04f"), RET1_STUB, "event_track_app_event_stop"),
    (0x3C4F88, bytes.fromhex("f0b583b0"), RET0_STUB, "event_track_app_event_abort"),
    (0x3C5198, bytes.fromhex("2de9f84f"), RET0_STUB, "event_track_scroll_show_create"),
    (0x3C52A8, bytes.fromhex("002836d0"), RET0_STUB, "event_track_scroll_show_destroy"),
    (0x8F7050, bytes.fromhex("f8b50620"), RET0_STUB, "log_uploader_log_upload"),
    (0x8F70CC, bytes.fromhex("b0b50546"), RET0_STUB, "log_uploader_init"),
]

# Optional: disable eSIM/modem service startup in embedded rcS (boots lightweight `miniap &`)
RCS_MODEM_OFF = 0x112EAD6  # VA 0x616EEAD6
RCS_MODEM_EXPECT = b'set run_modemservice `getprop persist.autorun.modemservice`'
RCS_MODEM_NEW = b'set run_modemservice 0 #                                   '

# Persistent native boot hook in embedded rcS tail (replaces 159B tail, disables onetrack,
# preserves healthd/chargerd/charger_manage/power_log/rm -r /data/running/miwear_algo_service)
RCS_BOOT_HOOK_OFF = 0x112EF78  # VA 0x616EEF78
RCS_BOOT_HOOK_EXPECT = (
    b"healthd &\n"
    b"chargerd &\n"
    b"charger_manage &\n"
    b"power_log &\n"
    b"onetrack &\n"
    b"if [ -d /data/running ]; then\n"
    b"rm -r /data/running\n"
    b"fi\n"
    b"miwear_algo_service &\n"
    b'echo "rc init stop..."\n'
)
RCS_BOOT_HOOK_NEW = (
    b"healthd &\n"
    b"chargerd &\n"
    b"charger_manage &\n"
    b"power_log &\n"
    b"rm -r /data/running\n"
    b"miwear_algo_service &\n"
    b"sh /data/quickapp/files/com.dbg.o65m/boot.sh &\n"
    b"#                  \n"
)
assert len(RCS_BOOT_HOOK_NEW) == len(RCS_BOOT_HOOK_EXPECT)

RCS_UI_BOOST_ONLY_NEW = (
    b"healthd &\n"
    b"chargerd &\n"
    b"charger_manage &\n"
    b"power_log &\n"
    b"rm -r /data/running\n"
    b"miwear_algo_service &\n"
    b"sh /quickapp/u.sh &\n"
    b"#" + b" " * 45 + b"\n"
)
assert len(RCS_UI_BOOST_ONLY_NEW) == len(RCS_BOOT_HOOK_EXPECT)

RCS_UI_BOOST_AND_BOOT_HOOK_NEW = (
    b"healthd &\n"
    b"chargerd &\n"
    b"charger_manage &\n"
    b"power_log &\n"
    b"rm -r /data/running\n"
    b"miwear_algo_service &\n"
    b"sh /quickapp/u.sh &\n"
    b"sh /data/quickapp/files/com.dbg.o65m/boot.sh &\n"
)
assert len(RCS_UI_BOOST_AND_BOOT_HOOK_NEW) == len(RCS_BOOT_HOOK_EXPECT)

# 16. Opt-in Canopus support: clear MPU Region 1 XN + ARMv8.1-M PXN in xr_mpu_init @ 0x60f5e2d4.
# Region 1 (0x61a5f8c0..0x63d73fff) backs NuttX kmm_memalign (0x63xxxxxx) where `insmod` loads
# ET_REL modules. Patching xr_mpu_init covers both cold boot (0x61a91fdc) and deep-sleep wakeup
# (0x60ffa00c), removing the need for `pmconfig stay normal`.
CANOPUS_MPU_R1_RBAR_OFF = 0x60F5E30C - BASE_ADDR      # file 0x99e30c
CANOPUS_MPU_R1_RBAR_EXPECT = b"\x43\xf0\x03\x03"      # orr.w r3, r3, #3 (AP=01 RW, XN=1 -> 0x61a5f8c3)
CANOPUS_MPU_R1_RBAR_NEW = b"\x43\xf0\x02\x03"         # orr.w r3, r3, #2 (AP=01 RW, XN=0 -> 0x61a5f8c2)

CANOPUS_MPU_R1_RLAR_OFF = 0x60F5E430 - BASE_ADDR      # file 0x99e430 (literal pool for r5 = RLAR)
CANOPUS_MPU_R1_RLAR_EXPECT = b"\xf9\x3f\xd7\x63"      # 0x63d73ff9 (LIMIT=0x63d73fe0, PXN=1, Attr=4, EN=1)
CANOPUS_MPU_R1_RLAR_NEW = b"\xe9\x3f\xd7\x63"         # 0x63d73fe9 (LIMIT=0x63d73fe0, PXN=0, Attr=4, EN=1)

# 17. Opt-in GNSS fixes (--fix-gnss-altitude for vela_ap.bin, --fix-gnss-epo for vela_sensor.bin):
# 17a) vela_ap.bin sensor_gps_topic_cb @ VA 0x60D69AE0:
#      Static cache [0x61a7c884] (init -10010.0f) is never reset on unsubscribeGPS, locking QuickApp
#      altitude to the first GPS fix + unbounded barometer drift until reboot. NOP `bpl #0x60d69bb6`
#      so every valid GPS callback reports live GPS altitude [r5, #0x18] and refreshes [0x61a7c884].
GNSS_ALT_LOCK_OFF = 0x60D69AE0 - BASE_ADDR            # file 0x7a9ae0
GNSS_ALT_LOCK_EXPECT = bytes.fromhex("69d595ed060a")  # bpl #0x60d69bb6; vldr s0, [r5, #0x18]
GNSS_ALT_LOCK_NEW = bytes.fromhex("00bf")             # nop

# 17a-bis) Relax isnormal() (< FLT_MIN) checks on altitude, speed, haccuracy, and vaccuracy
#          in sensor_gps_topic_cb so QuickApps receive valid fixes when GST is absent (hacc/vacc=0.0f),
#          when stationary (speed=0.0f), or at sea level (altitude=0.0f). Keeps latitude/longitude
#          < FLT_MIN checks and all six NaN/Inf (bhi) checks intact.
GNSS_ALT_ZERO_OFF = 0x60D699E2 - BASE_ADDR            # file 0x7a99e2
GNSS_ALT_ZERO_EXPECT = bytes.fromhex("c0f2c480")      # blt.w #0x60d69b6e
GNSS_ALT_ZERO_NEW = bytes.fromhex("00bf00bf")         # nop; nop

GNSS_SPD_ZERO_OFF = 0x60D69A56 - BASE_ADDR            # file 0x7a9a56
GNSS_SPD_ZERO_EXPECT = bytes.fromhex("c0f28a80")      # blt.w #0x60d69b6e
GNSS_SPD_ZERO_NEW = bytes.fromhex("00bf00bf")         # nop; nop

GNSS_HACC_ZERO_OFF = 0x60D69A78 - BASE_ADDR           # file 0x7a9a78
GNSS_HACC_ZERO_EXPECT = bytes.fromhex("79db")         # blt #0x60d69b6e
GNSS_HACC_ZERO_NEW = bytes.fromhex("00bf")            # nop

GNSS_VACC_ZERO_OFF = 0x60D69A94 - BASE_ADDR           # file 0x7a9a94
GNSS_VACC_ZERO_EXPECT = bytes.fromhex("6bdb")         # blt #0x60d69b6e
GNSS_VACC_ZERO_NEW = bytes.fromhex("00bf")            # nop

# 17b) vela_sensor.bin gnss_epo_6h_aiding @ VA 0x0001D402 & 0x0001D422:
#      - 0x0001D402: when segment_index > 11, fallback reopens the exact same /data/user/gps/elpo_G&R.arh
#        and runs the identical check. Short-circuit `bhi #0x1d44a` -> `bhi #0x1d4a2` (fclose + invalid epo).
#      - 0x0001D422: on GPS (r6==0) lseek failure, branches to 0x1d3c0 without closing r4 (FD leak).
#        Redirect `movs r3, #0xdf; b #0x1d3c0` -> `b #0x1d440` (reuse fclose(r4) + b #0x1d3c0).
GNSS_EPO_FALLBACK_OFF = 0x0001D402 - SENSOR_BASE_ADDR      # file 0x13402
GNSS_EPO_FALLBACK_EXPECT = bytes.fromhex("22d84ff47c63")   # bhi #0x1d44a; mov.w r3, #0xfc0
GNSS_EPO_FALLBACK_NEW = bytes.fromhex("4ed8")              # bhi #0x1d4a2

GNSS_EPO_FDLEAK_OFF = 0x0001D422 - SENSOR_BASE_ADDR        # file 0x13422
GNSS_EPO_FDLEAK_EXPECT = bytes.fromhex("df23cce7")         # movs r3, #0xdf; b #0x1d3c0
GNSS_EPO_FDLEAK_NEW = bytes.fromhex("0de0")                # b #0x1d440

# 18. Fix WAMR (`iwasm`) multi-instance conflict with `/etc/ofonod.aot` on NuttX FLAT build:
#     In NuttX FLAT build all `iwasm` tasks share one global WAMR runtime (BSS).
#     Stock `iwasm_main` unconditionally calls `wasm_runtime_full_init` wrapper (0x607d1898) on
#     startup (overwriting global `g_module_inst_list` @ 0x61b7e91c and live mutexes) and
#     `wasm_runtime_destroy` (0x607e2750) on exit (zeroing `mem_alloc_type` @ 0x61b7e8f4 and
#     freeing `g_native_symbols_list` @ 0x61b7e900). Any short-lived `iwasm` (e.g. cpc_boot_init.wasm)
#     exiting breaks `/etc/ofonod.aot` permanently (eSIM/mobile network/calls/airplane-mode control).
#     Fix:
#       a) `wasm_runtime_destroy` @ 0x607e2750 -> `bx lr` (no-op; ofonod.aot runs for full uptime).
#       b) Reuse 0x607e2754..0x607e276b as an idempotent init trampoline for `0x607d1898`:
#          if `*(uint8_t *)0x61b7e8f4 != 0`, return 1 immediately; else run original prologue & init.
WAMR_INIT_WRAP_OFF = 0x607D1898 - BASE_ADDR                # file 0x211898
WAMR_INIT_WRAP_EXPECT = bytes.fromhex("80b500af")          # push {r7, lr}; add r7, sp, #0
WAMR_INIT_WRAP_NEW = bytes.fromhex("10f05cbf")             # b.w #0x607e2754

WAMR_DESTROY_OFF = 0x607E2750 - BASE_ADDR                  # file 0x222750
WAMR_DESTROY_EXPECT = bytes.fromhex(
    "80b5094b00af1868e5f720fb0748eef7a5f901f021ffeef7a9fcfef7"
)
WAMR_DESTROY_NEW = bytes.fromhex(
    "704700bf"              # 0x607e2750: bx lr; nop
    "044b1b7813b101207047"  # 0x607e2754: ldr r3,[pc,#16]; ldrb r3,[r3]; cbz r3,#+4; movs r0,#1; bx lr
    "00bf"                  # 0x607e275e: nop
    "80b500af"              # 0x607e2760: push {r7, lr}; add r7, sp, #0
    "eff79ab8"              # 0x607e2764: b.w #0x607d189c
    "f4e8b761"              # 0x607e2768: .word 0x61b7e8f4 (&mem_alloc_type)
)


def patch_bytes(
    buf: bytearray,
    off: int,
    expected: bytes,
    repl: bytes,
    label: str,
    base_addr: int = BASE_ADDR,
) -> str:
    actual = bytes(buf[off : off + len(expected)])
    if actual != expected:
        raise ValueError(
            f"[{label}] Byte mismatch at 0x{off:x} (VA 0x{base_addr + off:08x}): "
            f"expected {expected.hex(' ')}, got {actual.hex(' ')}"
        )
    buf[off : off + len(repl)] = repl
    return (
        f"  - {label}: off=0x{off:x} (VA 0x{base_addr + off:08x}) "
        f"{expected[:len(repl)].hex(' ')} -> {repl.hex(' ')}"
    )


def apply_patches(ap_bytes: bytes, args: argparse.Namespace) -> Tuple[bytearray, List[str]]:
    if len(ap_bytes) != EXPECTED_AP_SIZE:
        raise ValueError(
            f"Unexpected vela_ap.bin size: {len(ap_bytes)} (expected {EXPECTED_AP_SIZE})"
        )
    sha = hashlib.sha256(ap_bytes).hexdigest()
    if sha != EXPECTED_AP_SHA256:
        raise ValueError(
            f"Unexpected vela_ap.bin SHA-256:\n  got:      {sha}\n  expected: {EXPECTED_AP_SHA256}"
        )

    buf = bytearray(ap_bytes)
    notes: List[str] = []

    if args.quickapp_limit:
        notes.append(
            patch_bytes(
                buf,
                QA_LIMIT_OFF,
                QA_LIMIT_EXPECT,
                QA_LIMIT_NEW,
                "QuickApp install limit (20 -> 256)",
            )
        )

    if args.watchface_limit:
        notes.append(
            patch_bytes(
                buf,
                WF_LIMIT_OFF,
                WF_LIMIT_EXPECT,
                WF_LIMIT_NEW,
                "Market watchface install limit (20 -> 256)",
            )
        )

    if args.space_limit:
        notes.append(
            patch_bytes(
                buf,
                QA_SPACE_OFF,
                SPACE_EXPECT,
                SPACE_NEW,
                "QuickApp free-space reserve (350 MB -> 32 MB)",
            )
        )
        notes.append(
            patch_bytes(
                buf,
                WF_SPACE_OFF,
                SPACE_EXPECT,
                SPACE_NEW,
                "Watchface free-space reserve (350 MB -> 32 MB)",
            )
        )

    # IMPORTANT: Apply hr-broadcast-top BEFORE hr-broadcast-direct
    hr_entry_off = MENU_TABLE_OFF + 6 * MENU_ENTRY_SIZE
    if args.hr_broadcast_top:
        e0_off = MENU_TABLE_OFF
        e6_off = MENU_TABLE_OFF + 6 * MENU_ENTRY_SIZE
        e0 = bytes(buf[e0_off : e0_off + MENU_ENTRY_SIZE])
        e6 = bytes(buf[e6_off : e6_off + MENU_ENTRY_SIZE])
        if e0 != MENU_ENTRY_0_EXPECT:
            raise ValueError(
                f"[hr-broadcast-top] Entry[0] mismatch at 0x{e0_off:x}: {e0.hex()}"
            )
        if e6 != MENU_ENTRY_6_EXPECT:
            raise ValueError(
                f"[hr-broadcast-top] Entry[6] mismatch at 0x{e6_off:x}: {e6.hex()}"
            )
        # Rotate [0..6] -> [6, 0, 1, 2, 3, 4, 5]
        span_end = e6_off + MENU_ENTRY_SIZE
        shifted = bytes(buf[e0_off:e6_off])
        buf[e0_off : e0_off + MENU_ENTRY_SIZE] = e6
        buf[e0_off + MENU_ENTRY_SIZE : span_end] = shifted
        hr_entry_off = e0_off
        notes.append(
            f"  - Settings menu reorder (hr_broadcast moved from [6] -> [0]): "
            f"off=0x{e0_off:x}..0x{span_end:x} (196 bytes rotated)"
        )

    if args.hr_broadcast_direct:
        actual_entry = bytes(buf[hr_entry_off : hr_entry_off + MENU_ENTRY_SIZE])
        if actual_entry != MENU_ENTRY_6_EXPECT:
            raise ValueError(
                f"[hr-broadcast-direct] HR entry mismatch at 0x{hr_entry_off:x}: {actual_entry.hex()}"
            )
        subid_off = hr_entry_off + 0x0C
        notes.append(
            patch_bytes(
                buf,
                subid_off,
                bytes.fromhex("37000000"),
                bytes.fromhex("38000000"),
                "HR broadcast skip confirm popup (0x00160037 -> 0x00160038)",
            )
        )

    if args.ppg_via_humidity:
        notes.append(
            patch_bytes(
                buf,
                PPG_TABLE_SLOT_OFF,
                PPG_TABLE_SLOT_ORIG,
                PPG_TABLE_SLOT_NEW,
                "jse_sensor Humidity slot -> ORB_ID(sensor_ppgd)",
            )
        )
        lit = bytes(buf[HUMI_CB_LIT_OFF : HUMI_CB_LIT_OFF + len(HUMI_CB_LIT_EXPECT)])
        if lit != HUMI_CB_LIT_EXPECT:
            raise ValueError(
                f"[ppg-via-humidity] JS_UNDEFINED literal mismatch at 0x{HUMI_CB_LIT_OFF:x}: {lit.hex()}"
            )
        notes.append(
            patch_bytes(
                buf,
                HUMI_CB_OFF,
                HUMI_CB_ORIG,
                HUMI_CB_NEW,
                "sensor_humi_cb -> 24B FIFO batch loop uint32_t ppg[0] passthrough",
            )
        )
        notes.append(
            patch_bytes(
                buf,
                PPG_DEFAULT_INTERVAL_OFF,
                PPG_DEFAULT_INTERVAL_EXPECT,
                PPG_DEFAULT_INTERVAL_NEW,
                "jse_sensor subscribeHumidity -> force 40ms (25Hz, batch=0) interval",
            )
        )
        notes.append(
            patch_bytes(
                buf,
                PPG_FIRST_SUB_BR_OFF,
                PPG_FIRST_SUB_BR_EXPECT,
                PPG_FIRST_SUB_BR_NEW,
                "jse_sensor 1st subscribe missing-interval -> route via 40ms PPG check",
            )
        )

    if args.qapp_bg_keepalive:
        notes.append(
            patch_bytes(
                buf,
                QAPP_BG_TIMEOUT_OFF,
                QAPP_BG_TIMEOUT_EXPECT,
                QAPP_BG_TIMEOUT_NEW,
                "proxyquickapp music_timeout_cb -> bx lr (disable 60s background kill)",
            )
        )

    if args.hr_broadcast_bg:
        notes.append(
            patch_bytes(
                buf,
                HR_BG_KEYHOOK_OFF,
                HR_BG_KEYHOOK_EXPECT,
                HR_BG_KEYHOOK_NEW,
                "hook_on_keyevent -> unblock crown/home key during HR broadcast",
            )
        )
        notes.append(
            patch_bytes(
                buf,
                HR_BG_DESTROY_OFF,
                HR_BG_DESTROY_EXPECT,
                HR_BG_DESTROY_NEW,
                "hr_boardcasting on_destroy -> keep BLE HRS alive in BG + embed hr_broadcast_stop()",
            )
        )
        notes.append(
            patch_bytes(
                buf,
                HR_BG_QUIT_BNE_OFF,
                HR_BG_QUIT_BNE_EXPECT,
                HR_BG_QUIT_BNE_NEW,
                "hr_quit.settings callback -> adjust non-click branch target",
            )
        )
        notes.append(
            patch_bytes(
                buf,
                HR_BG_QUIT_TAIL_OFF,
                HR_BG_QUIT_TAIL_EXPECT,
                HR_BG_QUIT_TAIL_NEW,
                "hr_quit.settings Quit button -> call hr_broadcast_stop() before exit",
            )
        )

    if args.wf_compass_ride_hr:
        notes.append(
            patch_bytes(
                buf,
                WF_CLICK_CMP_OFF,
                WF_CLICK_CMP_EXPECT,
                WF_CLICK_CMP_NEW,
                "Watchface image_click_cb cmp app_id 0x42 -> 0x18 (Compass widget)",
            )
        )
        notes.append(
            patch_bytes(
                buf,
                WF_RIDE_BODY_OFF,
                WF_RIDE_BODY_EXPECT,
                WF_RIDE_BODY_NEW,
                "Watchface Compass tap -> start HR broadcast (0x180D) + launch Outdoor Cycling (sport_id=6)",
            )
        )
        notes.append(
            patch_bytes(
                buf,
                WF_CLICK_LIT_OFF,
                WF_CLICK_LIT_EXPECT,
                WF_RIDE_LIT_NEW,
                "Watchface image_click_cb literal -> 0x61B8D5E0 (g_hr_broadcast_running)",
            )
        )
    elif args.wf_compass_hr_broadcast:
        notes.append(
            patch_bytes(
                buf,
                WF_CLICK_CMP_OFF,
                WF_CLICK_CMP_EXPECT,
                WF_CLICK_CMP_NEW,
                "Watchface image_click_cb cmp app_id 0x42 -> 0x18 (Compass widget)",
            )
        )
        notes.append(
            patch_bytes(
                buf,
                WF_CLICK_BODY_OFF,
                WF_CLICK_BODY_EXPECT,
                WF_CLICK_BODY_NEW,
                "Watchface image_click_cb -> open_page(msg) with msg+4",
            )
        )
        notes.append(
            patch_bytes(
                buf,
                WF_CLICK_LIT_OFF,
                WF_CLICK_LIT_EXPECT,
                WF_CLICK_LIT_NEW,
                "Watchface image_click_cb literal -> 0x00160038 (hr.boardcast)",
            )
        )

    if args.ui_snappy:
        notes.append(
            patch_bytes(
                buf,
                UI_INDEV_PARAMS_OFF,
                UI_INDEV_PARAMS_EXPECT,
                UI_INDEV_PARAMS_NEW,
                "LVGL indev responsiveness (scroll 6px/throw 7/gesture 40px/longpress 300ms)",
            )
        )

    if args.ui_poll_8ms:
        notes.append(
            patch_bytes(
                buf,
                UI_INDEV_POLL_OFF,
                UI_INDEV_POLL_EXPECT,
                UI_INDEV_POLL_NEW,
                "LVGL indev poll period 16ms -> 8ms (125Hz touch sampling)",
            )
        )

    if args.ft_cache_255k:
        notes.append(
            patch_bytes(
                buf,
                FT_CACHE_OFF,
                FT_CACHE_EXPECT,
                FT_CACHE_NEW,
                "FreeType glyph cache 64KB/16 sizes -> 255KB/32 sizes",
            )
        )

    if args.disable_tileview_opa:
        notes.append(
            patch_bytes(
                buf,
                TILEVIEW_OPA_OFF,
                TILEVIEW_OPA_EXPECT,
                TILEVIEW_OPA_NEW,
                "Disable tileview_page_change_opa per-frame alpha redraw on swipe",
            )
        )

    if args.ios_quickapp_keep:
        notes.append(
            patch_bytes(
                buf,
                IOS_QA_STATE_OFF,
                IOS_QA_STATE_EXPECT,
                IOS_QA_STATE_NEW,
                "proxyquickapp system_state_change_cb -> keep QuickApps on iOS",
            )
        )
        notes.append(
            patch_bytes(
                buf,
                IOS_QA_REG_OFF,
                IOS_QA_REG_EXPECT,
                IOS_QA_REG_NEW,
                "proxyquickapp quickapp_register_app -> keep QuickApps on iOS",
            )
        )
        notes.append(
            patch_bytes(
                buf,
                IOS_QA_BOOT_OFF,
                IOS_QA_BOOT_EXPECT,
                IOS_QA_BOOT_NEW,
                "proxyquickapp register_based_on_phone -> keep QuickApps on iOS",
            )
        )

    if args.qapp_bg_timers:
        notes.append(
            patch_bytes(
                buf,
                QAPP_STOP_TIMER_OFF,
                QAPP_STOP_TIMER_EXPECT,
                QAPP_STOP_TIMER_NEW,
                "AIOTJS::__timer_run (stopTimer/resumeTimer) -> return JS_TRUE (keep timers alive in BG)",
            )
        )

    if len(buf) != EXPECTED_AP_SIZE:
        raise AssertionError("Patched vela_ap.bin size changed unexpectedly")

    if args.enable_ui_boost and args.enable_boot_hook:
        notes.append(
            patch_bytes(
                buf,
                RCS_BOOT_HOOK_OFF,
                RCS_BOOT_HOOK_EXPECT,
                RCS_UI_BOOST_AND_BOOT_HOOK_NEW,
                "Install rcS UI-boost (/quickapp/u.sh) + boot hook (/data/.../boot.sh) & disable onetrack",
            )
        )
    elif args.enable_ui_boost:
        notes.append(
            patch_bytes(
                buf,
                RCS_BOOT_HOOK_OFF,
                RCS_BOOT_HOOK_EXPECT,
                RCS_UI_BOOST_ONLY_NEW,
                "Install rcS UI-boost (/quickapp/u.sh) & disable onetrack",
            )
        )
    elif args.enable_boot_hook:
        notes.append(
            patch_bytes(
                buf,
                RCS_BOOT_HOOK_OFF,
                RCS_BOOT_HOOK_EXPECT,
                RCS_BOOT_HOOK_NEW,
                "Install rcS boot hook (disables onetrack + runs /data/quickapp/files/com.dbg.o65m/boot.sh)",
            )
        )
    elif args.disable_onetrack:
        notes.append(
            patch_bytes(
                buf,
                RCS_ONETRACK_OFF,
                RCS_ONETRACK_EXPECT,
                RCS_ONETRACK_NEW,
                "Disable onetrack telemetry daemon in rcS (`onetrack &` -> `#onetrack `)",
            )
        )

    # IMPORTANT: Apply RCS_POWER_LOG_OFF AFTER RCS_BOOT_HOOK_OFF because the boot-hook
    # replacement blocks preserve `power_log &` at offset 0x112EF9E.
    if args.disable_power_log:
        notes.append(
            patch_bytes(
                buf,
                RCS_POWER_LOG_OFF,
                RCS_POWER_LOG_EXPECT,
                RCS_POWER_LOG_NEW,
                "Disable power_log daemon in rcS (`power_log &` -> `#power_log `)",
            )
        )
    if args.disable_telemetry:
        for off, expect, stub, label in TELEMETRY_STUBS:
            ret_val = 1 if stub == RET1_STUB else 0
            notes.append(
                patch_bytes(
                    buf,
                    off,
                    expect,
                    stub,
                    f"Disable telemetry {label} -> return {ret_val}",
                )
            )

    if args.disable_ril_trace:
        notes.append(
            patch_bytes(
                buf,
                RCS_RIL_TRACE_OFF,
                RCS_RIL_TRACE_EXPECT,
                RCS_RIL_TRACE_NEW,
                "Disable OFONO_RIL_TRACE in rcS (`1` -> `0`)",
            )
        )

    if args.disable_offline_log:
        notes.append(
            patch_bytes(
                buf,
                RCS_OFFLINE_LOG_OFF,
                RCS_OFFLINE_LOG_EXPECT,
                RCS_OFFLINE_LOG_NEW,
                "Disable offline_log / log_service in rc.sysinit (`offline_log start &` -> `#offline_log start `)",
            )
        )

    if args.silence_dvfs_log:
        notes.append(
            patch_bytes(
                buf,
                DVFS_LOG_BL_OFF,
                DVFS_LOG_BL_EXPECT,
                DVFS_LOG_BL_NEW,
                "Silence dvfs_cpufreq_notifier syslog() call (nop; nop at VA 0x60F6374A)",
            )
        )

    if args.enable_canopus:
        notes.append(
            patch_bytes(
                buf,
                CANOPUS_MPU_R1_RBAR_OFF,
                CANOPUS_MPU_R1_RBAR_EXPECT,
                CANOPUS_MPU_R1_RBAR_NEW,
                "xr_mpu_init Region 1 RBAR -> clear XN (0x61a5f8c3 -> 0x61a5f8c2)",
            )
        )
        notes.append(
            patch_bytes(
                buf,
                CANOPUS_MPU_R1_RLAR_OFF,
                CANOPUS_MPU_R1_RLAR_EXPECT,
                CANOPUS_MPU_R1_RLAR_NEW,
                "xr_mpu_init Region 1 RLAR -> clear PXN (0x63d73ff9 -> 0x63d73fe9)",
            )
        )

    if args.disable_modem:
        notes.append(
            patch_bytes(
                buf,
                RCS_MODEM_OFF,
                RCS_MODEM_EXPECT,
                RCS_MODEM_NEW,
                "Disable eSIM/modem service in rcS (force run_modemservice=0 -> miniap)",
            )
        )

    if getattr(args, "fix_gnss_altitude", False):
        notes.append(
            patch_bytes(
                buf,
                GNSS_ALT_ZERO_OFF,
                GNSS_ALT_ZERO_EXPECT,
                GNSS_ALT_ZERO_NEW,
                "sensor_gps_topic_cb: allow 0.0f altitude (nop blt.w #0x60d69b6e)",
            )
        )
        notes.append(
            patch_bytes(
                buf,
                GNSS_SPD_ZERO_OFF,
                GNSS_SPD_ZERO_EXPECT,
                GNSS_SPD_ZERO_NEW,
                "sensor_gps_topic_cb: allow 0.0f speed (nop blt.w #0x60d69b6e)",
            )
        )
        notes.append(
            patch_bytes(
                buf,
                GNSS_HACC_ZERO_OFF,
                GNSS_HACC_ZERO_EXPECT,
                GNSS_HACC_ZERO_NEW,
                "sensor_gps_topic_cb: allow 0.0f haccuracy when GST absent (nop blt #0x60d69b6e)",
            )
        )
        notes.append(
            patch_bytes(
                buf,
                GNSS_VACC_ZERO_OFF,
                GNSS_VACC_ZERO_EXPECT,
                GNSS_VACC_ZERO_NEW,
                "sensor_gps_topic_cb: allow 0.0f vaccuracy when GST absent (nop blt #0x60d69b6e)",
            )
        )
        notes.append(
            patch_bytes(
                buf,
                GNSS_ALT_LOCK_OFF,
                GNSS_ALT_LOCK_EXPECT,
                GNSS_ALT_LOCK_NEW,
                "sensor_gps_topic_cb: nop bpl #0x60d69bb6 so live GPS altitude refreshes [0x61a7c884]",
            )
        )

    if getattr(args, "fix_wamr_multi_instance", False):
        notes.append(
            patch_bytes(
                buf,
                WAMR_INIT_WRAP_OFF,
                WAMR_INIT_WRAP_EXPECT,
                WAMR_INIT_WRAP_NEW,
                "iwasm init wrapper @ 0x607d1898 -> b.w idempotent guard trampoline @ 0x607e2754",
            )
        )
        notes.append(
            patch_bytes(
                buf,
                WAMR_DESTROY_OFF,
                WAMR_DESTROY_EXPECT,
                WAMR_DESTROY_NEW,
                "wasm_runtime_destroy @ 0x607e2750 -> bx lr + WAMR init guard (protects /etc/ofonod.aot)",
            )
        )

    return buf, notes


def apply_sensor_patches(sensor_bytes: bytes, args: argparse.Namespace) -> Tuple[bytearray, List[str]]:
    if len(sensor_bytes) != EXPECTED_SENSOR_SIZE:
        raise ValueError(
            f"Unexpected vela_sensor.bin size: {len(sensor_bytes)} (expected {EXPECTED_SENSOR_SIZE})"
        )
    sha = hashlib.sha256(sensor_bytes).hexdigest()
    if sha != EXPECTED_SENSOR_SHA256:
        raise ValueError(
            f"Unexpected vela_sensor.bin SHA256: {sha} (expected {EXPECTED_SENSOR_SHA256})"
        )

    buf = bytearray(sensor_bytes)
    notes: List[str] = []

    if getattr(args, "fix_gnss_epo", False):
        notes.append(
            patch_bytes(
                buf,
                GNSS_EPO_FALLBACK_OFF,
                GNSS_EPO_FALLBACK_EXPECT,
                GNSS_EPO_FALLBACK_NEW,
                "gnss_epo_6h_aiding: skip redundant reopen of elpo_G&R.arh (bhi #0x1d44a -> bhi #0x1d4a2)",
                base_addr=SENSOR_BASE_ADDR,
            )
        )
        notes.append(
            patch_bytes(
                buf,
                GNSS_EPO_FDLEAK_OFF,
                GNSS_EPO_FDLEAK_EXPECT,
                GNSS_EPO_FDLEAK_NEW,
                "gnss_epo_6h_aiding: close r4 on GPS lseek failure (b #0x1d440 -> fclose + error return)",
                base_addr=SENSOR_BASE_ADDR,
            )
        )

    return buf, notes


def verify_output_zip(
    orig_zip: str,
    out_zip: str,
    expected_diffs: List[str] | None = None,
) -> None:
    targets = set(expected_diffs or ["vela_ap.bin"])
    with zipfile.ZipFile(orig_zip, "r") as za, zipfile.ZipFile(out_zip, "r") as zb:
        infos_a = {i.filename: i for i in za.infolist()}
        infos_b = {i.filename: i for i in zb.infolist()}
        if set(infos_a.keys()) != set(infos_b.keys()):
            raise AssertionError("Output zip entry set differs from input zip")
        diffs = []
        for name, ia in infos_a.items():
            ib = infos_b[name]
            if name in targets:
                if ib.file_size != ia.file_size:
                    raise AssertionError(
                        f"{name} size changed: {ia.file_size} -> {ib.file_size}"
                    )
                if ib.CRC == ia.CRC:
                    raise AssertionError(f"{name} CRC did not change (no patches applied?)")
                diffs.append(name)
            else:
                if ib.file_size != ia.file_size or ib.CRC != ia.CRC:
                    raise AssertionError(
                        f"Non-target file modified: {name} "
                        f"(size {ia.file_size}->{ib.file_size}, crc {ia.CRC:08x}->{ib.CRC:08x})"
                    )
        if set(diffs) != targets:
            raise AssertionError(f"Unexpected diff list: {diffs} (expected {sorted(targets)})")


def parse_args(argv: List[str]) -> argparse.Namespace:
    p = argparse.ArgumentParser(
        description="Safe constant/table patcher for REDMI Watch 5 eSIM (o65m) FW 3.110.078"
    )
    p.add_argument("input_zip", help="Path to stock 3.110.078.zip")
    p.add_argument("-o", "--output", help="Path to output patched OTA .zip")
    p.add_argument(
        "--dry-run",
        action="store_true",
        help="Verify checksums/bytes and print planned patches without writing output",
    )
    p.add_argument("--quickapp-limit", action="store_true", help="QuickApp cap 20 -> 256")
    p.add_argument("--watchface-limit", action="store_true", help="Watchface cap 20 -> 256")
    p.add_argument(
        "--space-limit",
        action="store_true",
        help="Lower free-space check from 350 MB to 32 MB (QuickApp & Watchface)",
    )
    p.add_argument(
        "--hr-broadcast-top",
        action="store_true",
        help="Move Heart Rate Broadcast to top of Settings menu",
    )
    p.add_argument(
        "--hr-broadcast-direct",
        action="store_true",
        help="Skip confirm dialog when opening Heart Rate Broadcast",
    )
    p.add_argument(
        "--ppg-via-humidity",
        action="store_true",
        help="Map unused subscribeHumidity() to raw sensor_ppgd stream",
    )
    p.add_argument(
        "--qapp-bg-keepalive",
        action="store_true",
        help="Prevent 60s background QuickApp kill in proxyquickapp music_timeout_cb",
    )
    p.add_argument(
        "--wf-compass-hr-broadcast",
        action="store_true",
        help="Redirect Watchface Compass widget tap (0x18) to Heart Rate Broadcast (0x00160038)",
    )
    p.add_argument(
        "--hr-broadcast-bg",
        action="store_true",
        help="Keep BLE HR broadcast running in background after leaving page/entering sport; stop via Quit button in Settings -> HR Broadcast",
    )
    p.add_argument(
        "--wf-compass-ride-hr",
        action="store_true",
        help="Redirect Watchface Compass widget tap (0x18) to start BLE HR broadcast + launch Outdoor Cycling (sport_id=6)",
    )
    p.add_argument(
        "--ui-snappy",
        action="store_true",
        help="Tune LVGL responsiveness (scroll 6px/throw 7/gesture 40px/longpress 300ms)",
    )
    p.add_argument(
        "--ui-poll-8ms",
        action="store_true",
        help="Experimental: lower LVGL indev touch poll period from 16ms to 8ms (125Hz)",
    )
    p.add_argument(
        "--ft-cache-255k",
        action="store_true",
        help="Experimental: raise FreeType glyph cache from 64KB/16 sizes to 255KB/32 sizes",
    )
    p.add_argument(
        "--disable-tileview-opa",
        action="store_true",
        help="Disable per-frame alpha fading in tileview_page_change_opa during swipe for smoother scrolling",
    )
    p.add_argument(
        "--ios-quickapp-keep",
        action="store_true",
        help="Do not hide/ignore QuickApps when connected to iOS Mi Fitness (phone_type == 2)",
    )
    p.add_argument(
        "--qapp-bg-timers",
        action="store_true",
        help="Keep QuickApp JS timers running in background/screen-off (nop stopTimer/resumeTimer)",
    )
    p.add_argument(
        "--disable-onetrack",
        action="store_true",
        help="Comment out `onetrack &` telemetry daemon in embedded rcS",
    )
    p.add_argument(
        "--disable-telemetry",
        action="store_true",
        help="Stub event_track_* & log_uploader_* telemetry functions (preserves power_log)",
    )
    p.add_argument(
        "--disable-power-log",
        action="store_true",
        help="Opt-in: disable power_log daemon in rcS (stops /data/log/power/tdp*.log)",
    )
    p.add_argument(
        "--disable-ril-trace",
        action="store_true",
        help="Set OFONO_RIL_TRACE=0 in rcS",
    )
    p.add_argument(
        "--disable-offline-log",
        action="store_true",
        help="Comment out `offline_log start &` in embedded rc.sysinit to eliminate log_service fsync() and 5MB gzip spikes",
    )
    p.add_argument(
        "--silence-dvfs-log",
        action="store_true",
        help="NOP dvfs_cpufreq_notifier syslog() call at VA 0x60F6374A to stop per-DVFS-switch kmsg spam",
    )
    p.add_argument(
        "--disable-modem",
        action="store_true",
        help="Opt-in: force run_modemservice=0 in rcS to disable eSIM/ofono/xril for lower standby power",
    )
    p.add_argument(
        "--enable-boot-hook",
        action="store_true",
        help="Opt-in: install rcS tail hook to run /data/quickapp/files/com.dbg.o65m/boot.sh & (supersedes --disable-onetrack)",
    )
    p.add_argument(
        "--enable-ui-boost",
        action="store_true",
        help="Install rcS tail hook to run /quickapp/u.sh & (dynamic 333.3MHz UI boost; included in --all)",
    )
    p.add_argument(
        "--enable-canopus",
        action="store_true",
        help="Opt-in: clear MPU Region 1 XN+PXN in xr_mpu_init so Canopus insmod modules survive deep sleep without pmconfig stay normal",
    )
    p.add_argument(
        "--fix-gnss-altitude",
        action="store_true",
        help="Opt-in: fix QuickApp GPS altitude lock/barometer drift in vela_ap.bin sensor_gps_topic_cb",
    )
    p.add_argument(
        "--fix-gnss-epo",
        action="store_true",
        help="Opt-in: fix gnss_epo_6h_aiding dead fallback and GPS lseek FD leak in vela_sensor.bin",
    )
    p.add_argument(
        "--fix-wamr-multi-instance",
        action="store_true",
        help="Make WAMR (iwasm) init idempotent and destroy a no-op so secondary iwasm tasks never break /etc/ofonod.aot (included in --all)",
    )
    p.add_argument(
        "--all",
        action="store_true",
        help="Enable all standard patches (limits, HR broadcast, PPG, BG keepalive, iOS QuickApps, BG timers, watchface shortcut, UI snappy, UI boost)",
    )
    p.add_argument(
        "--all-with-space",
        action="store_true",
        help="Enable --all plus --space-limit",
    )
    p.add_argument(
        "--no-hr-broadcast",
        action="store_true",
        help="Disable all personalized Heart Rate Broadcast patches (overrides --all)",
    )
    args = p.parse_args(argv)

    if args.all_with_space:
        args.all = True
        args.space_limit = True
    if args.all:
        args.quickapp_limit = True
        args.watchface_limit = True
        args.hr_broadcast_top = True
        args.hr_broadcast_direct = True
        args.ppg_via_humidity = True
        args.qapp_bg_keepalive = True
        args.hr_broadcast_bg = True
        args.wf_compass_ride_hr = True
        args.ui_snappy = True
        args.ios_quickapp_keep = True
        args.qapp_bg_timers = True
        args.disable_onetrack = True
        args.enable_ui_boost = True
        args.fix_wamr_multi_instance = True

    if args.no_hr_broadcast:
        args.hr_broadcast_top = False
        args.hr_broadcast_direct = False
        args.hr_broadcast_bg = False
        args.wf_compass_ride_hr = False
        args.wf_compass_hr_broadcast = False

    if not any(
        [
            args.quickapp_limit,
            args.watchface_limit,
            args.space_limit,
            args.hr_broadcast_top,
            args.hr_broadcast_direct,
            args.ppg_via_humidity,
            args.qapp_bg_keepalive,
            args.wf_compass_hr_broadcast,
            args.hr_broadcast_bg,
            args.wf_compass_ride_hr,
            args.ui_snappy,
            args.ui_poll_8ms,
            args.ft_cache_255k,
            args.disable_tileview_opa,
            args.ios_quickapp_keep,
            args.qapp_bg_timers,
            args.disable_onetrack,
            args.disable_telemetry,
            args.disable_power_log,
            args.disable_ril_trace,
            args.disable_offline_log,
            args.silence_dvfs_log,
            args.disable_modem,
            args.enable_boot_hook,
            args.enable_ui_boost,
            args.enable_canopus,
            args.fix_gnss_altitude,
            args.fix_gnss_epo,
            args.fix_wamr_multi_instance,
        ]
    ):
        p.error("No patch options selected (specify --all or individual flags)")

    if not args.dry_run and not args.output:
        p.error("-o/--output is required unless --dry-run is specified")

    if args.output and os.path.abspath(args.input_zip) == os.path.abspath(args.output):
        p.error("Refusing to overwrite input zip in place; choose a different -o path")

    return args


def main() -> int:
    args = parse_args(sys.argv[1:])
    if not os.path.isfile(args.input_zip):
        print(f"ERROR: Input file not found: {args.input_zip}", file=sys.stderr)
        return 1

    need_ap = any(
        [
            args.quickapp_limit,
            args.watchface_limit,
            args.space_limit,
            args.hr_broadcast_top,
            args.hr_broadcast_direct,
            args.ppg_via_humidity,
            args.qapp_bg_keepalive,
            args.wf_compass_hr_broadcast,
            args.hr_broadcast_bg,
            args.wf_compass_ride_hr,
            args.ui_snappy,
            args.ui_poll_8ms,
            args.ft_cache_255k,
            args.disable_tileview_opa,
            args.ios_quickapp_keep,
            args.qapp_bg_timers,
            args.disable_onetrack,
            args.disable_telemetry,
            args.disable_power_log,
            args.disable_ril_trace,
            args.disable_offline_log,
            args.silence_dvfs_log,
            args.disable_modem,
            args.enable_boot_hook,
            args.enable_ui_boost,
            args.enable_canopus,
            args.fix_gnss_altitude,
            args.fix_wamr_multi_instance,
        ]
    )
    need_sensor = bool(args.fix_gnss_epo)

    patched_files = {}
    notes: List[str] = []

    with zipfile.ZipFile(args.input_zip, "r") as zin:
        names = set(zin.namelist())
        total_entries = len(names)
        if need_ap:
            if "vela_ap.bin" not in names:
                print("ERROR: vela_ap.bin not found in zip", file=sys.stderr)
                return 1
            ap_bytes = zin.read("vela_ap.bin")
        if need_sensor:
            if "vela_sensor.bin" not in names:
                print("ERROR: vela_sensor.bin not found in zip", file=sys.stderr)
                return 1
            sensor_bytes = zin.read("vela_sensor.bin")

    print(f"Input:  {args.input_zip}")
    if need_ap:
        patched_ap, ap_notes = apply_patches(ap_bytes, args)
        patched_files["vela_ap.bin"] = bytes(patched_ap)
        notes.extend(ap_notes)
        print(f"Stock vela_ap.bin:       {len(ap_bytes)} B, sha256={EXPECTED_AP_SHA256} (VERIFIED)")
    if need_sensor:
        patched_sensor, sensor_notes = apply_sensor_patches(sensor_bytes, args)
        patched_files["vela_sensor.bin"] = bytes(patched_sensor)
        notes.extend(sensor_notes)
        print(
            f"Stock vela_sensor.bin:   {len(sensor_bytes)} B, "
            f"sha256={EXPECTED_SENSOR_SHA256} (VERIFIED)"
        )

    print("Applied patches:")
    for n in notes:
        print(n)
    for fname, data in patched_files.items():
        print(f"Patched {fname:16s} {len(data)} B, sha256={hashlib.sha256(data).hexdigest()}")

    if args.dry_run:
        print("Dry-run complete. No output written.")
        return 0

    out_dir = os.path.dirname(os.path.abspath(args.output))
    if out_dir:
        os.makedirs(out_dir, exist_ok=True)
    tmp_out = args.output + ".tmp"
    try:
        with zipfile.ZipFile(args.input_zip, "r") as zin, zipfile.ZipFile(
            tmp_out, "w", compression=zipfile.ZIP_DEFLATED
        ) as zout:
            for info in zin.infolist():
                if info.filename in patched_files:
                    zout.writestr(info.filename, patched_files[info.filename])
                else:
                    zout.writestr(info.filename, zin.read(info.filename))
        os.replace(tmp_out, args.output)
    finally:
        if os.path.exists(tmp_out):
            os.remove(tmp_out)

    expected_diffs = list(patched_files.keys())
    verify_output_zip(args.input_zip, args.output, expected_diffs=expected_diffs)
    untouched = total_entries - len(expected_diffs)
    print(
        f"Output: {args.output} (verified: ONLY {', '.join(expected_diffs)} changed, "
        f"{untouched} other files byte-identical)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
