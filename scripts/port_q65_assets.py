#!/usr/bin/env python3
"""
port_q65_assets.py — Extract and port native 432x514 HyperOS 4 (`4.100.125`)
assets from Redmi Watch 7 (`miwear.watch.q65`) to REDMI Watch 5 eSIM (`o65m`, FW 3.110.078).

Why lossless LZ4 -> RLE/Raw transcoding is required:
  `q65` (BES SoC, HyperOS 4.100.125) stores LVGL v9 `cf=10` (I8 palette) images
  with `LV_IMAGE_COMPRESS_LZ4` (`method=2`), whereas `o65m` (`vela_ap.bin`) is
  compiled without LZ4 (`"LZ4 decompress is not enabled"`) and expects either
  `LV_IMAGE_COMPRESS_RLE` (`method=1`, `flags=0x0008`) or uncompressed (`flags=0x0000`).
  This tool decodes `q65`'s LZ4 block stream in pure Python to the exact 256-color
  BGRA palette + I8 pixel index buffer, deduplicates icons whose decompressed pixels
  are identical to stock `o65m`, and losslessly re-encodes updated icons into `o65m`'s
  native RLE or raw format (zero re-quantization, zero scaling distortion).

Supported operations:
  --patch-egmi           Patch exact-dimension + aspect-safe cross-dimension +
                         renamed/cross-frame HyperOS 4 visuals across ALL shared
                         native apps in `o65m` `vela_app.bin` EGMI `.res` containers.
  --patch-whatsapp       Patch 100 exact-dimension updated `whatsapp/*.bin` icons in
                         `o65m` `vela_system.bin`.
  --patch-drain          Port the 154-frame HyperOS 4 water-ejection animation into
                         `drain/start1..249.bin` inside `o65m` `vela_system.bin`.
  --patch-misc           Update `ssl/curl/ca-certificates.crt`, `zoneinfo/*`, and
                         `run_course/*` in `o65m` `vela_misc.bin` while preserving
                         `o65m` `spec/spec_config.json` and all system/grasslte audio.
  --extract-watchfaces   Extract the 9 native 432x514 HyperOS 4 square watchfaces
                         (`5aa53412` magic) + 6 AOD watchfaces.
  --extract-rpks         Extract the 6 updated QuickApp `.rpk` packages.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import struct
import sys
import urllib.request
import zipfile
from pathlib import Path
from typing import Dict, List, Optional, Set, Tuple

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from egmi_res_tool import (  # noqa: E402
    LV_COLOR_FORMAT_I8,
    LV_IMAGE_COMPRESS_RLE,
    LV_IMAGE_FLAGS_COMPRESSED,
    LVGL_V9_MAGIC,
    O65M_STOCK_APP_MAX_SIZE,
    bkdr1313,
    build_egmi_res,
    decode_lvgl_v9_i8_any,
    encode_lvgl_v9_i8,
    lv_rle_compress,
    lv_rle_decompress,
    parse_egmi_res,
    reorder_romfs_for_delta,
)
from patch_quickapp_romfs import (  # noqa: E402
    DATA_ALIGN,
    IMAGE_PAD_ALIGN,
    STOCK_QUICKAPP_MAX_SIZE,
    RomfsDir,
    RomfsFile,
    build_romfs,
    load_rpk_info,
    parse_romfs,
    read_rpk_manifest,
    verify_quickapp_romfs,
)
from port_hyperos4_assets import (  # noqa: E402
    O65M_STOCK_MISC_MAX_SIZE,
    O65M_STOCK_SYSTEM_MAX_SIZE,
    load_bin_from_dir_or_zip,
)

DEFAULT_Q65_FW_URL = (
    "https://iot-ota-cdn.io.mi.com/miio_fw/"
    "46539e469851a7cd1a1c099f5e15679a_upd_miwear.watch.q65.bin"
    "?GalaxyAccessKeyId=5721718224520&Expires=1813203758350"
    "&Signature=6D9mTDnTdvw6YCkkVlCE2+kJRQo="
)
HTTP_UA = (
    "Mozilla/5.0 (compatible; Google-Agent; "
    "+https://developers.google.com/crawling/docs/crawlers-fetchers/google-agent)"
)

LV_IMAGE_COMPRESS_LZ4 = 2
LV_COLOR_FORMAT_RGB888 = 15
LV_COLOR_FORMAT_ARGB8888 = 16
LV_COLOR_FORMAT_XRGB8888 = 17
LV_COLOR_FORMAT_RGB565 = 18
LV_COLOR_FORMAT_RGB565A8 = 20

Q65_WATCHFACE_MAGIC = bytes.fromhex("5aa53412")
Q65_WATCHFACE_NATIVE_SIZE = (432, 514)
Q65_WATCHFACE_DEFAULT_MAX_SIZE = 2 * 1024 * 1024
Q65_WATCHFACE_DEFAULT_TOTAL_MAX_SIZE = 16 * 1024 * 1024

Q65_RPK_KEYWORDS: Dict[str, Tuple[str, ...]] = {
    "wechat_rtos": ("wechat", "weixin", "wx"),
    "smarthome": ("smarthome", "mijia", "mihome"),
    "baidumap": ("baidumap", "baidu.map", "bdmap"),
    "netease": ("netease", "cloudmusic"),
    "ximalaya": ("ximalaya", "xmly"),
    "baicizhan": ("baicizhan", "bcz"),
}

# Module name mapping from o65m `<mod>.res` to q65 `app|health|system/<q_mod>/`
Q65_MOD_ALIASES: Dict[str, str] = {
    "oxygen": "spo2",
    "pressure": "stress",
    "charge": "charging",
    "sport_record": "sports",
    "sport_reminder": "sports",
    "sport_warmup": "sports",
    "sport_widgets": "sports",
}

# Cross-resolution launcher icon overlays from Redmi Watch 7 (q65, 112x112) -> o65m (96x96 / 144x144):
# (target_res_name, target_entry_name, q65_resource_path)
Q65_SCALED_LAUNCHER_ICONS: Tuple[Tuple[str, str, str], ...] = (
    # com.xiaomi.miwear.activities (活力指标): launcher grid uses vitality_scale.bin (96x96)
    ("launcher.res", "vitality_scale.bin", "health/activities/launcher.bin"),
    ("activities.res", "launcher.bin", "health/activities/launcher.bin"),
    # com.xiaomi.miwear.vitality (元气值): launcher grid uses vitality.bin (96x96)
    ("launcher.res", "vitality.bin", "health/vitality/vitality_app.bin"),
    ("vitality.res", "vitality_app.bin", "health/vitality/vitality_app.bin"),
)

# Verified incompatible same-basename pairs to skip during automatic cross-dimension scaling
# (basename collisions or fundamentally different UI widget roles/aspect ratios).
DIFF_DIM_SKIP: Set[Tuple[str, str]] = {
    ("common.res", "shadow_top.bin"),
    ("common.res", "shadow_btm.bin"),
    ("control_center.res", "charge_white.bin"),
    ("fusion_center.res", "flash.bin"),
    ("nfccard.res", "retry.bin"),
    ("settings.res", "confirm.bin"),
    ("sports.res", "runlevel_initiate.bin"),
    ("sports.res", "runlevel_essence.bin"),
    ("sports.res", "runlevel_enthusiasts.bin"),
    ("sports.res", "runlevel_novice.bin"),
    ("sports.res", "runlevel_beginner.bin"),
    ("sports.res", "go_ready.bin"),
    ("sports.res", "go_not_ready.bin"),
    ("weather.res", "uv.bin"),
    ("worldclock.res", "add_btn.bin"),
    # Visually verified cross-dimension UI role / state / 9-slice / alpha mismatches:
    ("common.res", "instruction.bin"),       # q65 144x140 has huge transparent padding (shrinks to tiny dot at 48x48)
    ("control_center.res", "add.bin"),       # o65 48x48 green '+' badge vs q65 128x128 dark grey tile
    ("recorder.res", "main.bin"),            # o65 48x48 bare white dot inside LVGL button vs q65 110x110 baked red circle
    ("recorder.res", "mark.bin"),            # o65 48x48 bare white flag vs q65 94x94 baked grey circle
    ("settings.res", "battery.bin"),         # o65 32x30 lightning indicator vs q65 64x64 green app icon
    ("womenhealth.res", "left_icon.bin"),    # o65 80x80 transparent chevron vs q65 48x48 opaque black box
    ("womenhealth.res", "right_icon.bin"),   # o65 80x80 transparent chevron vs q65 48x48 opaque black box
    ("womenhealth.res", "bar11.bin"),        # o65 16x32 vs q65 16x42 (letterboxes 25% narrower than bar1..10)
    ("womenhealth.res", "bar12.bin"),
    ("womenhealth.res", "bar13.bin"),
    ("womenhealth.res", "bar14.bin"),
    ("watchface.res", "rect_edit_box.bin"),  # 9-slice edit frame (288x139 vs 424x187) blurs/letterboxes thin border
    ("sport_record.res", "dashed_line.bin"), # 368x4 vs 304x4 divider (letterboxing leaves 32px blank gaps on both sides)
    ("sport_reminder.res", "target_flag.bin"), # o65 64x64 yellow celebration flag vs q65 32x34 tiny grey status icon
    ("activities.res", "calories.bin"),      # o65 48x44 bright active icon vs q65 32x32 dim inactive icon
    ("activities.res", "intensity.bin"),
    ("activities.res", "step.bin"),
    # Handled by dedicated full-sequence phase mapper (15 -> 22 frames)
    ("heartrate.res", "hr_L_anim_1.bin"),
    ("heartrate.res", "hr_L_anim_2.bin"),
    ("heartrate.res", "hr_L_anim_3.bin"),
    ("heartrate.res", "hr_L_anim_4.bin"),
    ("heartrate.res", "hr_L_anim_5.bin"),
    ("heartrate.res", "hr_L_anim_6.bin"),
    ("heartrate.res", "hr_L_anim_7.bin"),
    ("heartrate.res", "hr_L_anim_8.bin"),
    ("heartrate.res", "hr_L_anim_9.bin"),
    ("heartrate.res", "hr_L_anim_10.bin"),
    ("heartrate.res", "hr_L_anim_11.bin"),
    ("heartrate.res", "hr_L_anim_12.bin"),
    ("heartrate.res", "hr_L_anim_13.bin"),
    ("heartrate.res", "hr_L_anim_14.bin"),
    ("heartrate.res", "hr_L_anim_15.bin"),
}

# Cross-dimension icons whose q65 source has much tighter transparent padding than stock o65m
# (e.g. media.res play/pause/prev/next are 96x96 with ~50% fill on o65m vs 74x74 with ~70% fill on q65).
# Instead of upscaling the entire q65 canvas (which inflates visible glyphs ~1.45x), match the visible
# non-transparent glyph bounding box to stock o65m's exact visual dimensions while preserving q65 art.
DIFF_DIM_GLYPH_MATCH = {
    ("media.res", "media_resume.bin"),
    ("media.res", "media_pause.bin"),
    ("media.res", "media_select_last.bin"),
    ("media.res", "media_select_next.bin"),
    ("media.res", "minus.bin"),
    ("media.res", "plus.bin"),
}

for _i in range(1, 11):
    # voice.res `1..10.bin` (80x80) collides by basename with q65 `aivs/listener/1..10.bin` (432x128)
    DIFF_DIM_SKIP.add(("voice.res", f"{_i}.bin"))

# Verified safe high-scale square/near-square icons & full-frame animations allowed above default 2.2x scale
DIFF_DIM_ALLOW: Set[Tuple[str, str]] = {
    ("notifications.res", "otaupdata.bin"),
    ("notifications.res", "phone.bin"),
    ("system.res", "battery_1.bin"),
    ("system.res", "battery_2.bin"),
    ("system.res", "battery_5.bin"),
    ("system.res", "battery_10.bin"),
}
for _i in range(0, 17):
    DIFF_DIM_ALLOW.add(("remote_camera.res", f"camera_{_i}.bin"))

# Verified content crop boxes for q65 full-screen (432x514) animations whose o65m slots
# sit at fixed y=110 above fixed labels (e.g. drain y=320, find_phone y=110). Cropping out
# q65's empty black canvas margins avoids letterboxing and makes animations 1.2x-1.6x larger.
Q65_DRAIN_CROP_BOX: Tuple[int, int, int, int] = (56, 86, 424, 405)  # 368x319 (matches 240x208 AR)
Q65_ANIM_CROP_BOXES: Dict[Tuple[str, str], Tuple[int, int, int, int]] = {}
for _i in range(1, 18):
    Q65_ANIM_CROP_BOXES[("find_phone.res", f"find_{_i}.bin")] = (0, 41, 432, 473)  # centered 432x432
for _i in range(0, 17):
    Q65_ANIM_CROP_BOXES[("remote_camera.res", f"camera_{_i}.bin")] = (0, 41, 432, 473)  # centered 432x432

# Explicit renamed asset mappings across native apps where o65m and q65 use different filenames:
# (o65m_res_name, o65m_entry_name, q65_resource_path)
Q65_RENAMED_APP_ASSETS: Tuple[Tuple[str, str, str], ...] = (
    # --- Control Center (13 renamed HyperOS 4 tiles & status bar icons) ---
    # Note: o65m `bright_{close,open}_OS2.bin` is Keep-Screen-On (持续亮屏, glowing watch),
    # which q65 does not ship; `raise_close.bin` is Raise-to-Wake (抬腕亮屏, wrist icon).
    ("control_center.res", "raise_close.bin", "app/control_center/icon/raise_bright_close.bin"),
    ("control_center.res", "disturb_close.bin", "app/control_center/icon/not_disturb_close.bin"),
    ("control_center.res", "disturb_open.bin", "app/control_center/icon/not_disturb_open.bin"),
    ("control_center.res", "drain_all_OS2.bin", "app/control_center/icon/drain_close.bin"),
    ("control_center.res", "drain_over.bin", "app/control_center/icon/drain_end.bin"),
    ("control_center.res", "findphone_all.bin", "app/control_center/icon/find_phone_close.bin"),
    ("control_center.res", "flashlight_all.bin", "app/control_center/icon/flashlight.bin"),
    ("control_center.res", "setting_all.bin", "app/control_center/icon/settings.bin"),
    ("control_center.res", "battery_all.bin", "app/control_center/icon/battery_close.bin"),
    ("control_center.res", "interconnect_close.bin", "app/control_center/icon/fusion.bin"),
    ("control_center.res", "phone_conn.bin", "app/control_center/bar/connect.bin"),
    ("control_center.res", "phone_disconn.bin", "app/control_center/bar/disconnect.bin"),
    ("control_center.res", "air_mode_conn.bin", "app/control_center/bar/air.bin"),
    # --- Pressure / Stress (19 renamed icons + reminders) ---
    ("pressure.res", "emoji_relax_20.bin", "health/stress/icon/stress_relax_32.bin"),
    ("pressure.res", "emoji_relax_32.bin", "health/stress/icon/stress_relax_32.bin"),
    ("pressure.res", "emoji_relax_48.bin", "health/stress/icon/stress_relax_48.bin"),
    ("pressure.res", "emoji_relax_96.bin", "health/stress/icon/stress_relax_48.bin"),
    ("pressure.res", "emoji_mild_20.bin", "health/stress/icon/stress_mild_32.bin"),
    ("pressure.res", "emoji_mild_32.bin", "health/stress/icon/stress_mild_32.bin"),
    ("pressure.res", "emoji_mild_48.bin", "health/stress/icon/stress_mild_48.bin"),
    ("pressure.res", "emoji_mild_96.bin", "health/stress/icon/stress_mild_48.bin"),
    ("pressure.res", "emoji_moderate_20.bin", "health/stress/icon/stress_mid_32.bin"),
    ("pressure.res", "emoji_moderate_32.bin", "health/stress/icon/stress_mid_32.bin"),
    ("pressure.res", "emoji_moderate_48.bin", "health/stress/icon/stress_mid_48.bin"),
    ("pressure.res", "emoji_moderate_96.bin", "health/stress/icon/stress_mid_48.bin"),
    ("pressure.res", "emoji_severe_20.bin", "health/stress/icon/stress_severe_32.bin"),
    ("pressure.res", "emoji_severe_32.bin", "health/stress/icon/stress_severe_32.bin"),
    ("pressure.res", "emoji_severe_48.bin", "health/stress/icon/stress_severe_48.bin"),
    ("pressure.res", "emoji_severe_96.bin", "health/stress/icon/stress_severe_80.bin"),
    ("pressure.res", "pressure_remind_icon.bin", "health/stress/icon/stress_severe_80.bin"),
    ("pressure.res", "pressure_remind_bigicon.bin", "health/stress/icon/stress_severe_192.bin"),
    ("pressure.res", "pressure_nodata.bin", "health/stress/icon/fail_warning.bin"),
    # --- Activities (sedentary reminder illustration) ---
    ("activities.res", "icon/reminder_sit.bin", "health/activities/sedentary.bin"),
    # --- Find Phone (3 renamed status icons) ---
    ("find_phone.res", "bt_disconnected.bin", "app/find_phone/bt_discon.bin"),
    ("find_phone.res", "phone.bin", "app/find_phone/phone0.bin"),
    ("find_phone.res", "result.bin", "app/find_phone/fail.bin"),
    # --- Remote Camera (countdown digits) ---
    ("remote_camera.res", "icon/cdn1.bin", "app/remote_camera/icon/cd1.bin"),
    ("remote_camera.res", "icon/cdn2.bin", "app/remote_camera/icon/cd2.bin"),
    ("remote_camera.res", "icon/cdn3.bin", "app/remote_camera/icon/cd3.bin"),
    ("remote_camera.res", "icon/cdn4.bin", "app/remote_camera/icon/cd4.bin"),
    ("remote_camera.res", "icon/cdn5.bin", "app/remote_camera/icon/cd5.bin"),
    # --- Weather: 25 full-screen 432x514 HyperOS 4 backgrounds are composited in
    # Q65_WEATHER_BG_COMPOSITES (sky gradient + transparent bg_clouds overlay) so
    # single-layer o65m weather rendering does not show a pure-black sky. ---
    # --- Weather: 38 widget weather icons (wf1 64x50 & wf2 32x32 <- i_*.bin 48x48) ---
    ("weather.res", "widget/wf1_clear.bin", "app/weather/widget/icon/i_clear.bin"),
    ("weather.res", "widget/wf1_fog.bin", "app/weather/widget/icon/i_fog.bin"),
    ("weather.res", "widget/wf1_hail.bin", "app/weather/widget/icon/i_hail.bin"),
    ("weather.res", "widget/wf1_haze.bin", "app/weather/widget/icon/i_haze.bin"),
    ("weather.res", "widget/wf1_hrain.bin", "app/weather/widget/icon/i_hrain.bin"),
    ("weather.res", "widget/wf1_hsnow.bin", "app/weather/widget/icon/i_hsnow.bin"),
    ("weather.res", "widget/wf1_mrain.bin", "app/weather/widget/icon/i_rain.bin"),
    ("weather.res", "widget/wf1_msnow.bin", "app/weather/widget/icon/i_snow.bin"),
    ("weather.res", "widget/wf1_native.bin", "app/weather/widget/icon/i_native.bin"),
    ("weather.res", "widget/wf1_nclear.bin", "app/weather/widget/icon/i_nclear.bin"),
    ("weather.res", "widget/wf1_nfog.bin", "app/weather/widget/icon/i_nfog.bin"),
    ("weather.res", "widget/wf1_npcloudy.bin", "app/weather/widget/icon/i_ncloudy.bin"),
    ("weather.res", "widget/wf1_pcloudy.bin", "app/weather/widget/icon/i_cloudy.bin"),
    ("weather.res", "widget/wf1_rainsnow.bin", "app/weather/widget/icon/i_rainsnow.bin"),
    ("weather.res", "widget/wf1_sand.bin", "app/weather/widget/icon/i_sand.bin"),
    ("weather.res", "widget/wf1_srain.bin", "app/weather/widget/icon/i_srain.bin"),
    ("weather.res", "widget/wf1_ssnow.bin", "app/weather/widget/icon/i_ssnow.bin"),
    ("weather.res", "widget/wf1_storm.bin", "app/weather/widget/icon/i_storm.bin"),
    ("weather.res", "widget/wf1_thunder.bin", "app/weather/widget/icon/i_thunder.bin"),
    ("weather.res", "widget/wf2_clear.bin", "app/weather/widget/icon/i_clear.bin"),
    ("weather.res", "widget/wf2_fog.bin", "app/weather/widget/icon/i_fog.bin"),
    ("weather.res", "widget/wf2_hail.bin", "app/weather/widget/icon/i_hail.bin"),
    ("weather.res", "widget/wf2_haze.bin", "app/weather/widget/icon/i_haze.bin"),
    ("weather.res", "widget/wf2_hrain.bin", "app/weather/widget/icon/i_hrain.bin"),
    ("weather.res", "widget/wf2_hsnow.bin", "app/weather/widget/icon/i_hsnow.bin"),
    ("weather.res", "widget/wf2_mrain.bin", "app/weather/widget/icon/i_rain.bin"),
    ("weather.res", "widget/wf2_msnow.bin", "app/weather/widget/icon/i_snow.bin"),
    ("weather.res", "widget/wf2_native.bin", "app/weather/widget/icon/i_native.bin"),
    ("weather.res", "widget/wf2_nclear.bin", "app/weather/widget/icon/i_nclear.bin"),
    ("weather.res", "widget/wf2_nfog.bin", "app/weather/widget/icon/i_nfog.bin"),
    ("weather.res", "widget/wf2_npcloudy.bin", "app/weather/widget/icon/i_ncloudy.bin"),
    ("weather.res", "widget/wf2_pcloudy.bin", "app/weather/widget/icon/i_cloudy.bin"),
    ("weather.res", "widget/wf2_rainsnow.bin", "app/weather/widget/icon/i_rainsnow.bin"),
    ("weather.res", "widget/wf2_sand.bin", "app/weather/widget/icon/i_sand.bin"),
    ("weather.res", "widget/wf2_srain.bin", "app/weather/widget/icon/i_srain.bin"),
    ("weather.res", "widget/wf2_ssnow.bin", "app/weather/widget/icon/i_ssnow.bin"),
    ("weather.res", "widget/wf2_storm.bin", "app/weather/widget/icon/i_storm.bin"),
    ("weather.res", "widget/wf2_thunder.bin", "app/weather/widget/icon/i_thunder.bin"),
)

# Weather full-screen 432x514 backgrounds:
# HyperOS 4 (q65) splits weather backgrounds into an opaque sky gradient
# (`app/weather/main/b_*.bin`) plus a transparent cloud/atmosphere overlay
# (`app/weather/main/bg_clouds/*.bin`, where alpha=255 is 0%). o65m's stock
# weather app renders a single opaque `b_*.bin` over a black LVGL screen, so we
# pre-composite (sky + cloud) into a 100% opaque 432x514 LVGL v9 I8 asset.
# Tuple: (o65m_entry_name, q65_sky_path, q65_cloud_path)
Q65_WEATHER_BG_COMPOSITES: Tuple[Tuple[str, str, str], ...] = (
    ("b_clear_d.bin", "app/weather/main/b_clear_cld9.bin", "app/weather/main/bg_clouds/sunny_noon.bin"),
    ("b_clear_a.bin", "app/weather/main/b_clear_cld12.bin", "app/weather/main/bg_clouds/sunny_dusk.bin"),
    ("b_clear_m.bin", "app/weather/main/b_clear_cld5.bin", "app/weather/main/bg_clouds/sunny_pm.bin"),
    ("b_cloudy_d.bin", "app/weather/main/b_clear_cld9.bin", "app/weather/main/bg_clouds/cloudy.bin"),
    ("b_cloudy_a.bin", "app/weather/main/b_clear_cld12.bin", "app/weather/main/bg_clouds/cloudy.bin"),
    ("b_cloudy_m.bin", "app/weather/main/b_clear_cld5.bin", "app/weather/main/bg_clouds/cloudy.bin"),
    ("b_cloudy_n.bin", "app/weather/main/b_clear_cld1.bin", "app/weather/main/bg_clouds/sunny_cloud_night.bin"),
    ("b_fog_d.bin", "app/weather/main/b_fog1.bin", "app/weather/main/bg_clouds/haze.bin"),
    ("b_fog_n.bin", "app/weather/main/b_fog2.bin", "app/weather/main/bg_clouds/haze.bin"),
    ("b_hazen_d.bin", "app/weather/main/b_haze1.bin", "app/weather/main/bg_clouds/haze.bin"),
    ("b_hazen_n.bin", "app/weather/main/b_haze2.bin", "app/weather/main/bg_clouds/haze.bin"),
    ("b_hrain_d.bin", "app/weather/main/b_rain1.bin", "app/weather/main/bg_clouds/rain_heavy.bin"),
    ("b_mrain_d.bin", "app/weather/main/b_rain1.bin", "app/weather/main/bg_clouds/rain_mid.bin"),
    ("b_srain_d.bin", "app/weather/main/b_rain1.bin", "app/weather/main/bg_clouds/rain_light.bin"),
    ("b_hsnow_d.bin", "app/weather/main/b_snow1.bin", "app/weather/main/bg_clouds/snow_heavy.bin"),
    ("b_msnow_d.bin", "app/weather/main/b_snow1.bin", "app/weather/main/bg_clouds/snow_mid.bin"),
    ("b_ssnow_d.bin", "app/weather/main/b_snow1.bin", "app/weather/main/bg_clouds/snow_light.bin"),
    ("b_native_d.bin", "app/weather/main/b_native1.bin", "app/weather/main/bg_clouds/cloudy.bin"),
    ("b_native_n.bin", "app/weather/main/b_native2.bin", "app/weather/main/bg_clouds/sunny_cloud_night.bin"),
    ("b_sand_d.bin", "app/weather/main/b_storm1.bin", "app/weather/main/bg_clouds/sand.bin"),
    ("b_sand_n.bin", "app/weather/main/b_storm2.bin", "app/weather/main/bg_clouds/dust.bin"),
    ("b_storm_d.bin", "app/weather/main/b_storm1.bin", "app/weather/main/bg_clouds/storm.bin"),
    ("b_storm_n.bin", "app/weather/main/b_storm2.bin", "app/weather/main/bg_clouds/storm.bin"),
    ("b_thunder_d.bin", "app/weather/main/b_rain1.bin", "app/weather/main/bg_clouds/storm.bin"),
    ("b_thunder_n.bin", "app/weather/main/b_rain2.bin", "app/weather/main/bg_clouds/storm.bin"),
)


# ---------------------------------------------------------------------------
# Pure-Python LZ4 block decoder & LVGL v9 lossless transcoder
# ---------------------------------------------------------------------------

def lz4_block_decompress(src: bytes, expected_len: int) -> bytes:
    """Decompress a raw LZ4 block (LVGL v9 `LV_IMAGE_COMPRESS_LZ4`, method=2).

    Strictly validates bounds, extended lengths, match offsets, and expected size
    to reject truncated or corrupt streams.
    """
    if expected_len < 0:
        raise ValueError(f"Invalid expected LZ4 length: {expected_len}")
    if expected_len == 0 and not src:
        return b""
    out = bytearray()
    i = 0
    n = len(src)
    while i < n:
        token = src[i]
        i += 1
        lit_len = token >> 4
        if lit_len == 15:
            while True:
                if i >= n:
                    raise ValueError("Truncated LZ4 extended literal length")
                b = src[i]
                i += 1
                lit_len += b
                if b != 255:
                    break
        if i + lit_len > n:
            raise ValueError(f"Truncated LZ4 literal run: need {lit_len} B, have {n - i} B")
        if len(out) + lit_len > expected_len:
            raise ValueError(
                f"LZ4 literal run exceeds expected length ({len(out) + lit_len} > {expected_len})"
            )
        out.extend(src[i : i + lit_len])
        i += lit_len
        if i >= n:
            break
        if i + 2 > n:
            raise ValueError("Truncated LZ4 match offset")
        offset = src[i] | (src[i + 1] << 8)
        i += 2
        if offset == 0 or offset > len(out):
            raise ValueError(f"Invalid LZ4 offset {offset} at out_len={len(out)}")
        match_len = (token & 0x0F) + 4
        if (token & 0x0F) == 15:
            while True:
                if i >= n:
                    raise ValueError("Truncated LZ4 extended match length")
                b = src[i]
                i += 1
                match_len += b
                if b != 255:
                    break
        if len(out) + match_len > expected_len:
            raise ValueError(
                f"LZ4 match exceeds expected length ({len(out) + match_len} > {expected_len})"
            )
        start = len(out) - offset
        for k in range(match_len):
            out.append(out[start + k])
    if len(out) != expected_len:
        raise ValueError(f"LZ4 decompressed length {len(out)} != expected {expected_len}")
    return bytes(out)


def lv_rle_decompress_blocks(data: bytes, blk_size: int = 1) -> bytes:
    """Decode an LVGL v9 RLE stream with arbitrary `blk_size` and strict bounds checks."""
    if blk_size <= 0:
        raise ValueError(f"Invalid RLE block size: {blk_size}")
    if blk_size == 1:
        out = bytearray()
        i = 0
        n = len(data)
        while i < n:
            ctrl = data[i]
            i += 1
            if ctrl & 0x80:
                cnt = ctrl & 0x7F
                if cnt == 0 or i + cnt > n:
                    raise ValueError(f"Corrupt RLE literal run: cnt={cnt}, rem={n - i}")
                out.extend(data[i : i + cnt])
                i += cnt
            else:
                cnt = ctrl
                if cnt == 0 or i + 1 > n:
                    raise ValueError(f"Corrupt RLE repeat run: cnt={cnt}, rem={n - i}")
                out.extend(data[i : i + 1] * cnt)
                i += 1
        return bytes(out)

    out = bytearray()
    i = 0
    n = len(data)
    while i < n:
        ctrl = data[i]
        i += 1
        if ctrl & 0x80:
            cnt = ctrl & 0x7F
            need = cnt * blk_size
            if cnt == 0 or i + need > n:
                raise ValueError(f"Corrupt RLE literal run: cnt={cnt}, blk={blk_size}, rem={n - i}")
            out.extend(data[i : i + need])
            i += need
        else:
            cnt = ctrl
            if cnt == 0 or i + blk_size > n:
                raise ValueError(f"Corrupt RLE repeat run: cnt={cnt}, blk={blk_size}, rem={n - i}")
            out.extend(data[i : i + blk_size] * cnt)
            i += blk_size
    return bytes(out)


def lv_rle_compress_blocks(raw: bytes, blk_size: int = 1) -> bytes:
    """Pure-Python LVGL v9 RLE encoder supporting byte or multi-byte pixel blocks."""
    if blk_size <= 0:
        raise ValueError(f"Invalid RLE block size: {blk_size}")
    if blk_size == 1:
        return lv_rle_compress(raw)
    if len(raw) % blk_size != 0:
        raise ValueError(f"RLE input length {len(raw)} is not divisible by blk_size={blk_size}")

    n_blk = len(raw) // blk_size
    out = bytearray()
    i = 0
    while i < n_blk:
        cur_off = i * blk_size
        cur = raw[cur_off : cur_off + blk_size]
        run = 1
        while i + run < n_blk and run < 127:
            nxt_off = (i + run) * blk_size
            if raw[nxt_off : nxt_off + blk_size] != cur:
                break
            run += 1
        if run >= 2:
            out.append(run)
            out.extend(cur)
            i += run
        else:
            lit_start = i
            lit_len = 0
            while i < n_blk and lit_len < 127:
                if i + 1 < n_blk:
                    a_off = i * blk_size
                    b_off = a_off + blk_size
                    if raw[a_off : a_off + blk_size] == raw[b_off : b_off + blk_size]:
                        break
                i += 1
                lit_len += 1
            out.append(0x80 | lit_len)
            out.extend(raw[lit_start * blk_size : (lit_start + lit_len) * blk_size])
    return bytes(out)


def lvgl_v9_rle_blk_size(cf: int) -> int:
    """Return the LVGL v9 RLE block size in bytes for supported color formats."""
    if cf == LV_COLOR_FORMAT_I8:
        return 1
    if cf == LV_COLOR_FORMAT_RGB565:
        return 2
    if cf == LV_COLOR_FORMAT_RGB888:
        return 3
    if cf in (LV_COLOR_FORMAT_ARGB8888, LV_COLOR_FORMAT_XRGB8888):
        return 4
    if cf == LV_COLOR_FORMAT_RGB565A8:
        return 1
    return 1


def lvgl_v9_raw_body_len(cf: int, w: int, h: int, stride: int) -> Optional[int]:
    """Return the expected raw uncompressed body length for known LVGL v9 color formats."""
    if w <= 0 or h <= 0 or stride <= 0:
        return None
    if cf == LV_COLOR_FORMAT_I8:
        return 1024 + stride * h
    if cf == LV_COLOR_FORMAT_RGB565:
        return stride * h
    if cf == LV_COLOR_FORMAT_RGB888:
        return stride * h
    if cf in (LV_COLOR_FORMAT_ARGB8888, LV_COLOR_FORMAT_XRGB8888):
        return stride * h
    if cf == LV_COLOR_FORMAT_RGB565A8:
        return stride * h + w * h
    return None


def transcode_lvgl_v9_lz4_to_rle(
    data: bytes,
    *,
    verify_roundtrip: bool = True,
) -> bytes:
    """Transcode an LVGL v9 compressed image from LZ4 (`method=2`) to RLE (`method=1`).

    Preserves the exact 12-byte LVGL v9 header (`magic`, `cf`, `flags`, `w`, `h`,
    `stride`, `reserved_2`) and upper bits of `method_word`. Supports I8, RGB565,
    RGB565A8, RGB888, ARGB8888, and XRGB8888. Returns `data` unchanged if it is
    already uncompressed (`flags=0`) or already RLE (`method=1`).
    """
    if len(data) < 12:
        raise ValueError("Data too short for LVGL v9 header")
    magic, cf, flags, w, h, stride, reserved = struct.unpack_from("<BBHHHHH", data, 0)
    if magic != LVGL_V9_MAGIC:
        raise ValueError(f"Invalid LVGL v9 magic: 0x{magic:02x} (expected 0x{LVGL_V9_MAGIC:02x})")
    if flags == 0:
        return data
    if (flags & LV_IMAGE_FLAGS_COMPRESSED) == 0:
        raise ValueError(f"Unsupported LVGL v9 flags: 0x{flags:04x}")
    if len(data) < 24:
        raise ValueError("Data too short for LVGL v9 compressed header")

    method_word, comp_sz, decomp_sz = struct.unpack_from("<III", data, 12)
    if 24 + comp_sz > len(data):
        raise ValueError(
            f"Truncated LVGL v9 compressed payload: need {24 + comp_sz} B, have {len(data)} B"
        )
    method = method_word & 0xF
    if method == LV_IMAGE_COMPRESS_RLE:
        return data
    if method != LV_IMAGE_COMPRESS_LZ4:
        raise ValueError(f"Unsupported LVGL v9 compression method: {method}")

    raw_body = lz4_block_decompress(data[24 : 24 + comp_sz], decomp_sz)
    expected_min = lvgl_v9_raw_body_len(cf, w, h, stride)
    if expected_min is not None and len(raw_body) < expected_min:
        raise ValueError(
            f"Decompressed LVGL v9 body too short for cf={cf} {w}x{h} stride={stride}: "
            f"{len(raw_body)} < {expected_min}"
        )

    blk_size = lvgl_v9_rle_blk_size(cf)
    if len(raw_body) % blk_size != 0:
        blk_size = 1
    comp_rle = lv_rle_compress_blocks(raw_body, blk_size=blk_size)

    if verify_roundtrip:
        re_decoded = lv_rle_decompress_blocks(comp_rle, blk_size=blk_size)
        if re_decoded != raw_body:
            raise ValueError(
                f"LVGL v9 LZ4->RLE round-trip mismatch for cf={cf} {w}x{h} "
                f"(orig={len(raw_body)} B, decoded={len(re_decoded)} B)"
            )

    new_method_word = (method_word & ~0xF) | LV_IMAGE_COMPRESS_RLE
    hdr = struct.pack("<BBHHHHH", magic, cf, flags, w, h, stride, reserved)
    comp_hdr = struct.pack("<III", new_method_word, len(comp_rle), decomp_sz)
    return hdr + comp_hdr + comp_rle


def transcode_egmi_lz4_to_rle(res_data: bytes) -> Tuple[bytes, Dict[str, int]]:
    """Transcode all LZ4 (`method=2`) LVGL v9 entries inside an EGMI `.res` container to RLE."""
    app_hash, entries = parse_egmi_res(res_data)
    stats = {"total": len(entries), "transcoded": 0, "already_rle": 0, "uncompressed": 0, "other": 0}
    new_entries: Dict[int, bytes] = {}
    for img_hash, payload in entries.items():
        if len(payload) >= 12 and payload[0] == LVGL_V9_MAGIC:
            _, _, flags, _, _, _, _ = struct.unpack_from("<BBHHHHH", payload, 0)
            if flags == 0:
                stats["uncompressed"] += 1
                new_entries[img_hash] = payload
            elif (flags & LV_IMAGE_FLAGS_COMPRESSED) and len(payload) >= 24:
                method = struct.unpack_from("<I", payload, 12)[0] & 0xF
                if method == LV_IMAGE_COMPRESS_LZ4:
                    new_entries[img_hash] = transcode_lvgl_v9_lz4_to_rle(payload, verify_roundtrip=True)
                    stats["transcoded"] += 1
                elif method == LV_IMAGE_COMPRESS_RLE:
                    stats["already_rle"] += 1
                    new_entries[img_hash] = payload
                else:
                    stats["other"] += 1
                    new_entries[img_hash] = payload
            else:
                stats["other"] += 1
                new_entries[img_hash] = payload
        else:
            stats["other"] += 1
            new_entries[img_hash] = payload
    return build_egmi_res(app_hash, new_entries), stats


def decode_lvgl_v9_i8_body(data: bytes) -> Optional[Tuple[int, int, int, int, bytes]]:
    """Decode LVGL v9 cf=10 (raw / RLE / LZ4) -> (w, h, stride, flags, raw_i8_body).

    Returns None if `data` is not a supported LVGL v9 I8 image.
    `raw_i8_body` is exactly `1024 + stride * h` bytes (256-entry BGRA palette + indices).
    """
    if len(data) < 12:
        return None
    magic, cf, flags, w, h, stride, _ = struct.unpack_from("<BBHHHHH", data, 0)
    if magic != LVGL_V9_MAGIC or cf != LV_COLOR_FORMAT_I8:
        return None
    raw_len = 1024 + stride * h
    if flags == 0:
        if len(data) < 12 + raw_len:
            return None
        body = data[12 : 12 + raw_len]
    elif flags == LV_IMAGE_FLAGS_COMPRESSED:
        if len(data) < 24:
            return None
        method_word, comp_sz, decomp_sz = struct.unpack_from("<III", data, 12)
        if 24 + comp_sz > len(data):
            return None
        method = method_word & 0xF
        if method == LV_IMAGE_COMPRESS_RLE:
            body = lv_rle_decompress(data[24 : 24 + comp_sz], blk_size=1)
        elif method == LV_IMAGE_COMPRESS_LZ4:
            body = lz4_block_decompress(data[24 : 24 + comp_sz], decomp_sz)
        else:
            return None
        if len(body) < raw_len:
            return None
        body = body[:raw_len]
    else:
        return None
    return w, h, stride, flags, body


def encode_lvgl_v9_i8_body_native(
    w: int, h: int, stride: int, raw_body: bytes, compress_rle: bool
) -> bytes:
    """Losslessly re-encode an I8 palette+indices buffer into o65m-native RLE or raw format."""
    if not compress_rle:
        hdr = struct.pack("<BBHHHHH", LVGL_V9_MAGIC, LV_COLOR_FORMAT_I8, 0, w, h, stride, 0)
        return hdr + raw_body
    raw_with_sentinel = raw_body + b"\x00"
    comp = lv_rle_compress(raw_with_sentinel)
    hdr = struct.pack(
        "<BBHHHHH",
        LVGL_V9_MAGIC,
        LV_COLOR_FORMAT_I8,
        LV_IMAGE_FLAGS_COMPRESSED,
        w,
        h,
        stride,
        0,
    )
    comp_hdr = struct.pack("<III", LV_IMAGE_COMPRESS_RLE, len(comp), len(raw_with_sentinel))
    return hdr + comp_hdr + comp


def decode_lvgl_v9_i8_to_pil(data: bytes):
    """Decode LVGL v9 cf=10 (raw / RLE / LZ4) -> PIL RGBA Image (or None)."""
    from PIL import Image

    dec = decode_lvgl_v9_i8_body(data)
    if dec is None:
        return None
    w, h, stride, _, body = dec
    pal = body[:1024]
    idx = body[1024:]
    rgba = bytearray(w * h * 4)
    p = 0
    for y in range(h):
        row = idx[y * stride : y * stride + w]
        for b in row:
            off = b * 4
            rgba[p] = pal[off + 2]
            rgba[p + 1] = pal[off + 1]
            rgba[p + 2] = pal[off]
            rgba[p + 3] = pal[off + 3]
            p += 4
    return Image.frombytes("RGBA", (w, h), bytes(rgba))


def fit_pil_to_size(
    image,
    target_size: Tuple[int, int],
    bg_rgba: Optional[Tuple[int, int, int, int]] = None,
):
    """Resize/contain a PIL RGBA image to `target_size` without stretching distorted aspect ratios."""
    from PIL import Image

    tw, th = target_size
    sw, sh = image.size
    if (sw, sh) == (tw, th):
        return image
    ar_src = sw / sh
    ar_dst = tw / th
    if max(ar_src / ar_dst, ar_dst / ar_src) <= 1.06:
        return image.resize((tw, th), Image.Resampling.LANCZOS)
    fitted = image.copy()
    fitted.thumbnail((tw, th), Image.Resampling.LANCZOS)
    if bg_rgba is None:
        corner = image.getpixel((0, 0))
        bg_rgba = corner if corner[3] == 255 else (0, 0, 0, 0)
    canvas = Image.new("RGBA", (tw, th), bg_rgba)
    canvas.alpha_composite(fitted, ((tw - fitted.width) // 2, (th - fitted.height) // 2))
    return canvas


def phase_frame_index(slot: int, target_count: int, src_count: int, src_base: int = 0) -> int:
    """Map 1-based `slot` in [1..target_count] onto `src_count` frames starting at `src_base`."""
    if not 1 <= slot <= target_count:
        raise ValueError(f"Invalid animation slot {slot} for target_count={target_count}")
    idx = ((slot - 1) * src_count + (target_count // 2)) // target_count
    if idx >= src_count:
        idx = src_count - 1
    return src_base + idx


def transcode_q65_to_o65m_entry(
    q_pay: bytes,
    o_pay: bytes,
    *,
    bg_rgba: Optional[Tuple[int, int, int, int]] = None,
    crop_box: Optional[Tuple[int, int, int, int]] = None,
) -> Optional[bytes]:
    """Transcode a q65 LVGL v9 I8 image to match `o_pay`'s exact dimensions and compression flag."""
    o_dec = decode_lvgl_v9_i8_body(o_pay)
    if o_dec is None:
        return None
    ow, oh, ost, ofl, obody = o_dec
    q_dec = decode_lvgl_v9_i8_body(q_pay)
    if q_dec is None:
        return None
    qw, qh, qst, _, qbody = q_dec
    compress = ofl == LV_IMAGE_FLAGS_COMPRESSED

    if (ow, oh) == (qw, qh):
        if ost == qst and obody == qbody:
            return None
        new_pay = encode_lvgl_v9_i8_body_native(qw, qh, qst, qbody, compress_rle=compress)
    else:
        q_img = decode_lvgl_v9_i8_to_pil(q_pay)
        if q_img is None:
            return None
        if crop_box is not None:
            q_img = q_img.crop(crop_box)
        fitted = fit_pil_to_size(q_img, (ow, oh), bg_rgba=bg_rgba)
        new_pay = encode_lvgl_v9_i8(fitted, compress=compress)

    rw, rh, _, rflags = decode_lvgl_v9_i8_any(new_pay)
    if (rw, rh) != (ow, oh) or rflags != (LV_IMAGE_FLAGS_COMPRESSED if compress else 0):
        raise ValueError(f"Round-trip verification failed: expected {(ow, oh, compress)}, got {(rw, rh, rflags)}")
    return new_pay


def transcode_q65_match_o65m_glyph_box(
    q_pay: bytes,
    o_pay: bytes,
) -> Optional[bytes]:
    """Port a q65 icon onto o65m's canvas while matching stock o65m's exact visible glyph bounds.

    Fixes oversized media player controls (`media_resume/pause/select_last/select_next`, `plus/minus`)
    where q65's tighter canvas padding would otherwise upscale the visible icon by ~1.45x.
    """
    from PIL import Image

    o_dec = decode_lvgl_v9_i8_body(o_pay)
    if o_dec is None:
        return None
    ow, oh, _, ofl, _ = o_dec
    compress = ofl == LV_IMAGE_FLAGS_COMPRESSED

    o_img = decode_lvgl_v9_i8_to_pil(o_pay)
    q_img = decode_lvgl_v9_i8_to_pil(q_pay)
    if o_img is None or q_img is None:
        return None

    o_box = o_img.getbbox()
    q_box = q_img.getbbox()
    if o_box is None or q_box is None:
        return transcode_q65_to_o65m_entry(q_pay, o_pay)

    o_vis_w = max(1, o_box[2] - o_box[0])
    o_vis_h = max(1, o_box[3] - o_box[1])
    q_crop = q_img.crop(q_box)
    q_vis_w, q_vis_h = q_crop.size

    scale = min(o_vis_w / q_vis_w, o_vis_h / q_vis_h)
    new_w = max(1, min(ow, int(round(q_vis_w * scale))))
    new_h = max(1, min(oh, int(round(q_vis_h * scale))))
    resized = q_crop.resize((new_w, new_h), Image.Resampling.LANCZOS)

    o_cx = (o_box[0] + o_box[2]) / 2.0
    o_cy = (o_box[1] + o_box[3]) / 2.0
    dx = max(0, min(ow - new_w, int(round(o_cx - new_w / 2.0))))
    dy = max(0, min(oh - new_h, int(round(o_cy - new_h / 2.0))))

    canvas = Image.new("RGBA", (ow, oh), (0, 0, 0, 0))
    canvas.paste(resized, (dx, dy), resized)
    new_pay = encode_lvgl_v9_i8(canvas, compress=compress)

    rw, rh, _, rflags = decode_lvgl_v9_i8_any(new_pay)
    if (rw, rh) != (ow, oh) or rflags != (LV_IMAGE_FLAGS_COMPRESSED if compress else 0):
        raise ValueError(f"Glyph-matched round-trip failed: expected {(ow, oh, compress)}, got {(rw, rh, rflags)}")
    return new_pay


def _weather_cloud_profile(entry_name: str) -> Tuple[float, float]:
    """Return (alpha_scale, blur_radius) tuned for softer clouds and clear-vs-cloudy contrast."""
    if entry_name.startswith("b_clear_"):
        return (0.65, 1.6)
    if entry_name.startswith("b_cloudy_") or entry_name.startswith("b_native_"):
        return (1.18, 1.8)
    return (1.0, 1.4)


def composite_weather_bg_to_o65m_entry(
    q_sky_pay: bytes,
    q_cloud_pay: bytes,
    o_pay: bytes,
    cloud_alpha_scale: float = 1.0,
    cloud_blur_radius: float = 0.0,
) -> Optional[bytes]:
    """Flatten q65 sky gradient + transparent bg_clouds overlay into an opaque o65m I8 asset."""
    from PIL import Image, ImageFilter

    o_dec = decode_lvgl_v9_i8_body(o_pay)
    if o_dec is None:
        return None
    ow, oh, _, ofl, _ = o_dec
    compress = ofl == LV_IMAGE_FLAGS_COMPRESSED

    sky_img = decode_lvgl_v9_i8_to_pil(q_sky_pay)
    cloud_img = decode_lvgl_v9_i8_to_pil(q_cloud_pay)
    if sky_img is None or cloud_img is None:
        return None

    sky_img = sky_img.convert("RGBA")
    cloud_img = cloud_img.convert("RGBA")

    # q65 sky backgrounds have ~4.2% transparent rounded display corners; extend each row's
    # center sky color horizontally so o65m receives a 100% opaque full-bleed background.
    sw, sh = sky_img.size
    sky_px = sky_img.load()
    mid_x = sw // 2
    for y in range(sh):
        mr, mg, mb, ma = sky_px[mid_x, y]
        if ma < 255:
            # Fallback to nearest opaque pixel in center column if ever needed
            for dy in range(1, sh):
                if y + dy < sh and sky_px[mid_x, y + dy][3] == 255:
                    mr, mg, mb, _ = sky_px[mid_x, y + dy]
                    break
                if y - dy >= 0 and sky_px[mid_x, y - dy][3] == 255:
                    mr, mg, mb, _ = sky_px[mid_x, y - dy]
                    break
        for x in range(sw):
            r, g, b, a = sky_px[x, y]
            if a == 255:
                continue
            if a == 0:
                sky_px[x, y] = (mr, mg, mb, 255)
            else:
                # Blend anti-aliased corner edge over the row's sky color
                inv = 255 - a
                sky_px[x, y] = (
                    (r * a + mr * inv) // 255,
                    (g * a + mg * inv) // 255,
                    (b * a + mb * inv) // 255,
                    255,
                )

    if cloud_img.size != (sw, sh):
        cloud_img = cloud_img.resize((sw, sh), Image.Resampling.LANCZOS)

    if cloud_blur_radius > 0.0 or cloud_alpha_scale != 1.0:
        cr, cg, cb, ca = cloud_img.split()
        if cloud_blur_radius > 0.0:
            ca = ca.filter(ImageFilter.GaussianBlur(radius=cloud_blur_radius))
        if cloud_alpha_scale != 1.0:
            ca = ca.point(lambda a: min(255, max(0, int(round(a * cloud_alpha_scale)))))
        cloud_img = Image.merge("RGBA", (cr, cg, cb, ca))

    composited = Image.alpha_composite(sky_img, cloud_img).convert("RGB").convert("RGBA")
    if composited.size != (ow, oh):
        composited = fit_pil_to_size(composited, (ow, oh))

    # Quantize in RGB using MEDIANCUT + Floyd-Steinberg dithering to eliminate
    # visible sky-gradient banding, and force palette alpha=255 for opaque sky pixels.
    rgb_img = composited.convert("RGB")
    pal_img = rgb_img.quantize(colors=256, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    q = rgb_img.quantize(colors=256, palette=pal_img, dither=Image.Dither.FLOYDSTEINBERG)
    raw_pal = q.getpalette() or []
    pal_bgra = bytearray(1024)
    n_colors = min(256, len(raw_pal) // 3)
    for i in range(n_colors):
        r, g, b = raw_pal[i * 3 : i * 3 + 3]
        pal_bgra[i * 4 + 0] = b
        pal_bgra[i * 4 + 1] = g
        pal_bgra[i * 4 + 2] = r
        pal_bgra[i * 4 + 3] = 255
    raw_body = bytes(pal_bgra) + q.tobytes()
    new_pay = encode_lvgl_v9_i8_body_native(ow, oh, ow, raw_body, compress_rle=compress)
    rw, rh, _, rflags = decode_lvgl_v9_i8_any(new_pay)
    if (rw, rh) != (ow, oh) or rflags != (LV_IMAGE_FLAGS_COMPRESSED if compress else 0):
        raise ValueError(
            f"Weather bg round-trip verification failed: expected {(ow, oh, compress)}, got {(rw, rh, rflags)}"
        )
    return new_pay


def port_weather_os4_backgrounds(
    q_files: Dict[str, bytes],
    w_entries: Dict[int, bytes],
) -> Dict[int, bytes]:
    """Composite HyperOS 4 sky gradients + cloud overlays for o65m `weather.res`."""
    staged: Dict[int, bytes] = {}
    for entry_name, sky_path, cloud_path in Q65_WEATHER_BG_COMPOSITES:
        target_hash = bkdr1313(entry_name)
        if target_hash not in w_entries:
            continue
        q_sky = q_files.get(sky_path)
        q_cloud = q_files.get(cloud_path)
        if q_sky is None or q_cloud is None:
            continue
        alpha_scale, blur_radius = _weather_cloud_profile(entry_name)
        new_pay = composite_weather_bg_to_o65m_entry(
            q_sky,
            q_cloud,
            w_entries[target_hash],
            cloud_alpha_scale=alpha_scale,
            cloud_blur_radius=blur_radius,
        )
        if new_pay is not None:
            staged[target_hash] = new_pay
    return staged


# ---------------------------------------------------------------------------
# Download & ROMFS helpers
# ---------------------------------------------------------------------------

def fetch_q65_firmware(url: str, dest: Path) -> None:
    """Download Redmi Watch 7 (`q65`) firmware ZIP atomically and verify `vela_resource.bin`."""
    print(f"[Q65] Downloading Redmi Watch 7 firmware from {url}")
    dest.parent.mkdir(parents=True, exist_ok=True)
    tmp = dest.with_suffix(dest.suffix + ".part")
    req = urllib.request.Request(url, headers={"User-Agent": HTTP_UA})
    written = 0
    with urllib.request.urlopen(req, timeout=300) as resp, tmp.open("wb") as out:
        while True:
            chunk = resp.read(1024 * 1024)
            if not chunk:
                break
            out.write(chunk)
            written += len(chunk)
    with zipfile.ZipFile(tmp, "r") as zf:
        if "vela_resource.bin" not in zf.namelist():
            raise RuntimeError("Downloaded q65 archive missing vela_resource.bin")
    tmp.replace(dest)
    print(f"[Q65] Saved verified {dest} ({written:,} B)")


def walk_romfs_files(d: RomfsDir, prefix: str = "") -> Dict[str, bytes]:
    out: Dict[str, bytes] = {}
    for node in d.entries:
        p = f"{prefix}/{node.name}" if prefix else node.name
        if isinstance(node, RomfsDir):
            out.update(walk_romfs_files(node, p))
        else:
            out[p] = node.data
    return out


def set_romfs_nested_file(root: RomfsDir, rel_path: str, data: bytes) -> bool:
    """Replace an existing file at nested `rel_path` inside `root`, preserving executable bit."""
    parts = rel_path.split("/")
    cur = root
    for seg in parts[:-1]:
        nxt = cur.get_dir(seg)
        if nxt is None:
            return False
        cur = nxt
    existing = cur.get_file(parts[-1])
    if existing is None:
        return False
    cur.set_file(parts[-1], data, executable=existing.executable)
    return True


def load_q65_resource_files(q65_source: Path) -> Dict[str, bytes]:
    raw = load_bin_from_dir_or_zip(q65_source, "vela_resource.bin")
    _, root, stats = parse_romfs(raw, verify_checksums=False)
    files = walk_romfs_files(root)
    print(f"[Q65] Loaded vela_resource.bin ({len(raw):,} B, {stats['files']:,} files)")
    return files


def build_q65_module_hash_map(q_files: Dict[str, bytes]) -> Dict[str, Dict[int, Tuple[str, bytes]]]:
    """Index q65 `app|health|system/<mod>/**/*.bin` by BKDR-1313(relpath) and BKDR-1313(basename)."""
    q_mod_map: Dict[str, Dict[int, Tuple[str, bytes]]] = {}
    for path, data in q_files.items():
        parts = path.split("/")
        if len(parts) >= 3 and parts[0] in ("app", "health", "system"):
            fname = parts[-1]
            if not fname.endswith(".bin"):
                continue
            mod = parts[1]
            rel = "/".join(parts[2:])
            m = q_mod_map.setdefault(mod, {})
            m[bkdr1313(rel)] = (path, data)
            m.setdefault(bkdr1313(fname), (path, data))
        elif len(parts) == 2 and parts[0] == "system" and parts[1].endswith(".bin"):
            q_mod_map.setdefault("system", {})[bkdr1313(parts[1])] = (path, data)
    return q_mod_map


# ---------------------------------------------------------------------------
# Operations
# ---------------------------------------------------------------------------

def spo2_frame_index(slot: int) -> int:
    """Map the 26 one-based o65m animation slots onto one 50-frame q65 loop."""
    if not 1 <= slot <= 26:
        raise ValueError("Invalid oxygen animation slot")
    return phase_frame_index(slot, 26, 50, src_base=0)


def transcode_q65_native_lossless(q_pay: bytes, compress_rle: bool) -> Optional[bytes]:
    """Losslessly transcode a q65 LVGL v9 I8 image (LZ4 -> RLE/raw) at its native dimensions.

    Strips any trailing row stride padding (e.g. q65 280x280 stride=288 -> stride=280)
    without scaling or re-quantizing, eliminating resize moire and FASTOCTREE color banding.
    """
    q_dec = decode_lvgl_v9_i8_body(q_pay)
    if q_dec is None:
        return None
    qw, qh, qst, _, qbody = q_dec
    if qst == qw:
        compact_body = qbody
    else:
        pal = qbody[:1024]
        rows = b"".join(qbody[1024 + y * qst : 1024 + y * qst + qw] for y in range(qh))
        compact_body = pal + rows
    new_pay = encode_lvgl_v9_i8_body_native(qw, qh, qw, compact_body, compress_rle=compress_rle)
    rw, rh, _, rflags = decode_lvgl_v9_i8_any(new_pay)
    expected_flags = LV_IMAGE_FLAGS_COMPRESSED if compress_rle else 0
    if (rw, rh) != (qw, qh) or rflags != expected_flags:
        raise ValueError(
            f"Native lossless round-trip failed: expected {(qw, qh, expected_flags)}, got {(rw, rh, rflags)}"
        )
    return new_pay


def port_spo2_assets(q_files: Dict[str, bytes], entries: Dict[int, bytes]) -> Dict[int, bytes]:
    """Stage the whole visual set or leave the stock oxygen page untouched.

    Verified from stock o65m vela_ap.bin (0x609cdb00..0x609cdb70): the SpO2 measuring
    animation uses `miwear_frame_anim` aligned with `LV_ALIGN_TOP_MID (0, 56)` and no
    hardcoded `lv_obj_set_size(240, 240)`; the status label aligns dynamically below it.
    Keeping q65's native 432x200 wave losslessly (LZ4 -> RLE) fills the full 432px screen
    width at full height without downscaling or re-quantization artifacts.
    """
    from PIL import Image

    staged: Dict[int, bytes] = {}
    icon_mapping = [
        ("oxygen_remind_icon.bin", (80, 80), "icon/spo2_icon_80.bin", (72, 72)),
        ("oxygen_remind_bigicon.bin", (160, 160), "icon/spo2_icon_192.bin", (200, 200)),
    ]
    for name, size, path, expected in icon_mapping:
        key = bkdr1313(name)
        src = q_files.get("health/spo2/" + path)
        if src is None or key not in entries:
            return {}
        target = decode_lvgl_v9_i8_body(entries[key])
        image = decode_lvgl_v9_i8_to_pil(src)
        if not target or target[:2] != size or image is None or image.size != expected:
            return {}
        image = image.resize(size, Image.Resampling.LANCZOS)
        flags = target[3]
        payload = encode_lvgl_v9_i8(image, compress=flags == LV_IMAGE_FLAGS_COMPRESSED)
        w, h, _, new_flags = decode_lvgl_v9_i8_any(payload)
        if (w, h) != size or new_flags != flags:
            raise ValueError(f"Invalid o65m oxygen icon after conversion: {name}")
        staged[key] = payload

    for slot in range(1, 27):
        name = f"measure{slot}.bin"
        key = bkdr1313(name)
        src = q_files.get(f"health/spo2/measure/oxygan_measure{spo2_frame_index(slot)}.bin")
        if src is None or key not in entries:
            return {}
        target = decode_lvgl_v9_i8_body(entries[key])
        src_dec = decode_lvgl_v9_i8_body(src)
        if not target or target[:2] != (240, 240) or not src_dec or src_dec[:2] != (432, 200):
            return {}
        payload = transcode_q65_native_lossless(src, compress_rle=(target[3] == LV_IMAGE_FLAGS_COMPRESSED))
        if payload is None:
            return {}
        staged[key] = payload
    return staged


def port_heartrate_anim(q_files: Dict[str, bytes], entries: Dict[int, bytes]) -> Dict[int, bytes]:
    """Port 15-frame q65 HyperOS 4 heart-rate animation (native 368x240 lossless) into o65m's 22 slots.

    Verified from stock o65m vela_ap.bin (0x609a63ee..0x609a6424): aligned `LV_ALIGN_TOP_MID (0, 50)`
    with auto-sizing, same 240px height as stock, zero vertical overlap and zero re-quantization.
    """
    staged: Dict[int, bytes] = {}
    for slot in range(1, 23):
        key = bkdr1313(f"hr_L_anim_{slot}.bin")
        src_idx = phase_frame_index(slot, 22, 15, src_base=1)
        src = q_files.get(f"health/heartrate/icon/hr_L_anim_{src_idx}.bin")
        if src is None or key not in entries:
            return {}
        target = decode_lvgl_v9_i8_body(entries[key])
        if target is None:
            return {}
        payload = transcode_q65_native_lossless(src, compress_rle=(target[3] == LV_IMAGE_FLAGS_COMPRESSED))
        if payload is None:
            return {}
        staged[key] = payload
    return staged


def port_pressure_anim(q_files: Dict[str, bytes], entries: Dict[int, bytes]) -> Dict[int, bytes]:
    """Port 25-frame q65 HyperOS 4 stress orb animation (native 280x280 lossless) into o65m's 30 slots.

    Verified from stock o65m vela_ap.bin (0x609d2d80..0x609d2e16): aligned `LV_ALIGN_TOP_MID (0, 56)`
    with auto-sizing and dynamic `LV_ALIGN_OUT_BOTTOM_MID` text below. Native 280x280 lossless
    LZ4 -> RLE (stride 288 -> 280) eliminates 6/7 downscale moire and FASTOCTREE gradient banding.
    """
    staged: Dict[int, bytes] = {}
    for slot in range(1, 31):
        key = bkdr1313(f"measure{slot}.bin")
        src_idx = phase_frame_index(slot, 30, 25, src_base=1)
        src = q_files.get(f"health/stress/nodata/measure_star{src_idx}.bin")
        if src is None or key not in entries:
            return {}
        target = decode_lvgl_v9_i8_body(entries[key])
        if target is None:
            return {}
        payload = transcode_q65_native_lossless(src, compress_rle=(target[3] == LV_IMAGE_FLAGS_COMPRESSED))
        if payload is None:
            return {}
        staged[key] = payload
    return staged



def load_grasslte_control_center_air_assets(grasslte_source: Path) -> Dict[str, bytes]:
    """Load Xiaomi Watch 5 eSIM (`grasslte`) HyperOS 4 Airplane Mode assets from `vela_app.bin`."""
    raw = load_bin_from_dir_or_zip(grasslte_source, "vela_app.bin")
    _, root, _ = parse_romfs(raw, verify_checksums=False)
    files = walk_romfs_files(root)
    out: Dict[str, bytes] = {}
    for rel in ("control_center/icon/air_mode_open.bin", "control_center/bar/air.bin"):
        if rel in files:
            out[rel] = files[rel]
    return out


def _extract_blue_glyph_mask(src_img, target_size: Tuple[int, int] = (128, 128)):
    """Extract an anti-aliased L-mode glyph coverage mask from a HyperOS 4 blue-on-white icon."""
    from PIL import Image

    w, h = src_img.size
    cx, cy = w / 2.0, h / 2.0
    max_r = min(w, h) * 0.38
    max_r2 = max_r * max_r
    bg_r, bg_g, bg_b, _ = src_img.getpixel((int(round(cx)), max(1, int(round(h * 0.14)))))
    px = src_img.load()

    best_delta = 0.0
    for y in range(h):
        dy2 = (y - cy) ** 2
        if dy2 > max_r2:
            continue
        for x in range(w):
            if (x - cx) ** 2 + dy2 > max_r2:
                continue
            r, g, b, a = px[x, y]
            if a < 128:
                continue
            delta = (bg_r - r) * 0.6 + (bg_g - g) * 0.4
            if b > r + 15 and delta > best_delta:
                best_delta = delta

    if best_delta < 20.0:
        return None

    mask = Image.new("L", (w, h), 0)
    mpx = mask.load()
    for y in range(h):
        dy2 = (y - cy) ** 2
        if dy2 > max_r2:
            continue
        for x in range(w):
            if (x - cx) ** 2 + dy2 > max_r2:
                continue
            r, g, b, a = px[x, y]
            if a < 128:
                continue
            delta = (bg_r - r) * 0.6 + (bg_g - g) * 0.4
            t = max(0.0, min(1.0, delta / best_delta))
            if t > 0.02:
                mpx[x, y] = int(round(t * 255.0))

    if (w, h) != target_size:
        mask = mask.resize(target_size, Image.Resampling.LANCZOS)
    return mask


def port_control_center_os4_tiles(
    q_files: Dict[str, bytes],
    entries: Dict[int, bytes],
    grasslte_air: Optional[Dict[str, bytes]] = None,
) -> Dict[int, bytes]:
    """Restyle o65m-exclusive Control Center tiles to match HyperOS 4 frosted-glass & ice-white aesthetics.

    Covers Keep-Screen-On (`bright_{close,open}_OS2.bin`), eSIM Cellular
    (`mobile_network_{close,open,forbid}.bin`), and Airplane Mode (`air_mode_{close,open,forbid}.bin`),
    sampling exact circle alpha, frosted-glass background, ice-white open circle, and accent blue
    directly from q65's `raise_bright_{close,open}.bin`. When `grasslte_air` is supplied, Airplane Mode
    uses Xiaomi Watch 5 eSIM (`grasslte`) HyperOS 4's sleek swept-back jet glyph (for both the 128x128
    Control Center toggle and the 48x48 `air_mode_conn.bin` status-bar icon).
    """
    from PIL import Image

    q_close_raw = q_files.get("app/control_center/icon/raise_bright_close.bin")
    q_open_raw = q_files.get("app/control_center/icon/raise_bright_open.bin")
    if q_close_raw is None or q_open_raw is None:
        return {}
    q_close_ref = decode_lvgl_v9_i8_to_pil(q_close_raw)
    q_open_ref = decode_lvgl_v9_i8_to_pil(q_open_raw)
    if q_close_ref is None or q_open_ref is None or q_close_ref.size != (128, 128) or q_open_ref.size != (128, 128):
        return {}

    close_bg_r, close_bg_g, close_bg_b, close_bg_a = q_close_ref.getpixel((64, 15))
    open_bg_r, open_bg_g, open_bg_b, _ = q_open_ref.getpixel((64, 15))
    accent_r, accent_g, accent_b, _ = max(
        (q_open_ref.getpixel((x, y)) for y in range(30, 98) for x in range(30, 98)),
        key=lambda c: c[2] - c[0],
    )
    qopx = q_open_ref.load()

    def _compose_pixel(qa: int, t: float, mode: str) -> Tuple[int, int, int, int]:
        if mode == "close":
            ca = int(round((close_bg_a * (1.0 - t) + 255.0 * t) * (qa / 255.0)))
            cr = int(round(close_bg_r * (1.0 - t) + 255.0 * t))
            cg = int(round(close_bg_g * (1.0 - t) + 255.0 * t))
            cb = int(round(close_bg_b * (1.0 - t) + 255.0 * t))
            return (cr, cg, cb, ca)
        if mode == "forbid":
            ca = int(round((close_bg_a * (1.0 - t) + 115.0 * t) * (qa / 255.0)))
            return (255, 255, 255, ca)
        # "open"
        nr = int(round(open_bg_r * (1.0 - t) + accent_r * t))
        ng = int(round(open_bg_g * (1.0 - t) + accent_g * t))
        nb = int(round(open_bg_b * (1.0 - t) + accent_b * t))
        return (nr, ng, nb, qa)

    def restyle(src_img, mode: str):
        w, h = src_img.size
        bg_r, bg_g, bg_b, bg_a = src_img.getpixel((64, 15))
        l_bg = (bg_r + bg_g + bg_b) / 3.0
        use_alpha_glyph = bg_a < 200
        out = Image.new("RGBA", (w, h), (0, 0, 0, 0))
        opx = src_img.load()
        npx = out.load()
        for y in range(h):
            for x in range(w):
                qa = qopx[x, y][3]
                if qa == 0:
                    continue
                r, g, b, a = opx[x, y]
                if use_alpha_glyph:
                    t = max(0.0, min(1.0, (a - bg_a) / max(1.0, 255.0 - bg_a)))
                else:
                    l_cur = (r + g + b) / 3.0
                    t = max(0.0, min(1.0, (l_cur - l_bg) / max(1.0, 255.0 - l_bg)))
                npx[x, y] = _compose_pixel(qa, t, mode)
        return out

    def restyle_from_mask(mask_img, mode: str):
        w, h = mask_img.size
        out = Image.new("RGBA", (w, h), (0, 0, 0, 0))
        mpx = mask_img.load()
        npx = out.load()
        for y in range(h):
            for x in range(w):
                qa = qopx[x, y][3]
                if qa == 0:
                    continue
                npx[x, y] = _compose_pixel(qa, mpx[x, y] / 255.0, mode)
        return out

    grasslte_air_mask = None
    if grasslte_air:
        g_open_raw = grasslte_air.get("control_center/icon/air_mode_open.bin")
        if g_open_raw is not None:
            g_open_img = decode_lvgl_v9_i8_to_pil(g_open_raw)
            if g_open_img is not None:
                grasslte_air_mask = _extract_blue_glyph_mask(g_open_img, (128, 128))

    # (target_entry, glyph_source_entry, mode)
    specs = (
        ("bright_close_OS2.bin", "bright_close_OS2.bin", "close"),
        ("bright_open_OS2.bin", "bright_close_OS2.bin", "open"),
        ("mobile_network_close.bin", "mobile_network_close.bin", "close"),
        ("mobile_network_open.bin", "mobile_network_close.bin", "open"),
        ("mobile_network_forbid.bin", "mobile_network_close.bin", "forbid"),
        ("air_mode_close.bin", "air_mode_close.bin", "close"),
        ("air_mode_open.bin", "air_mode_close.bin", "open"),
        ("air_mode_forbid.bin", "air_mode_close.bin", "forbid"),
    )
    staged: Dict[int, bytes] = {}
    src_cache: Dict[str, object] = {}
    for target_name, glyph_src_name, mode in specs:
        t_hash = bkdr1313(target_name)
        s_hash = bkdr1313(glyph_src_name)
        if t_hash not in entries:
            continue
        t_dec = decode_lvgl_v9_i8_body(entries[t_hash])
        if t_dec is None or t_dec[:2] != (128, 128):
            continue
        if glyph_src_name == "air_mode_close.bin" and grasslte_air_mask is not None:
            styled = restyle_from_mask(grasslte_air_mask, mode)
        else:
            if s_hash not in entries:
                continue
            if glyph_src_name not in src_cache:
                src_img = decode_lvgl_v9_i8_to_pil(entries[s_hash])
                if src_img is None or src_img.size != (128, 128):
                    continue
                src_cache[glyph_src_name] = src_img
            styled = restyle(src_cache[glyph_src_name], mode)
        compress = t_dec[3] == LV_IMAGE_FLAGS_COMPRESSED
        payload = encode_lvgl_v9_i8(styled, compress=compress)
        rw, rh, _, rflags = decode_lvgl_v9_i8_any(payload)
        if (rw, rh) != (128, 128) or rflags != (LV_IMAGE_FLAGS_COMPRESSED if compress else 0):
            raise ValueError(f"Invalid restyled Control Center tile {target_name}")
        staged[t_hash] = payload

    # Upgrade top status-bar airplane icon (`air_mode_conn.bin`) to grasslte's swept-back jet as well
    if grasslte_air and "control_center/bar/air.bin" in grasslte_air:
        conn_hash = bkdr1313("air_mode_conn.bin")
        if conn_hash in entries:
            conn_pay = transcode_q65_to_o65m_entry(
                grasslte_air["control_center/bar/air.bin"],
                entries[conn_hash],
            )
            if conn_pay is not None:
                staged[conn_hash] = conn_pay

    return staged


def patch_egmi(
    q_files: Dict[str, bytes],
    o65m_source: Path,
    out_path: Path,
    grasslte_air: Optional[Dict[str, bytes]] = None,
) -> Dict[str, object]:
    """Patch exact-dimension, aspect-safe cross-dimension, and renamed/animation HyperOS 4 assets in `vela_app.bin`."""
    q_mod_map = build_q65_module_hash_map(q_files)
    o_raw = load_bin_from_dir_or_zip(o65m_source, "vela_app.bin")
    vol_name, o_root, _ = parse_romfs(o_raw, verify_checksums=True)

    replaced_total = 0
    diff_dim_total = 0
    renamed_total = 0
    anim_total = 0
    skipped_same_pixels = 0
    payload_delta = 0
    per_module: Dict[str, int] = {}

    # 1) Automatic exact-dimension + aspect-safe cross-dimension pass across all mapped `.res` packs
    for node in sorted(o_root.entries, key=lambda n: n.name):
        if isinstance(node, RomfsDir) or not node.name.endswith(".res"):
            continue
        mod = node.name[:-4]
        q_entries = q_mod_map.get(Q65_MOD_ALIASES.get(mod, mod))
        if not q_entries:
            continue
        app_hash, entries = parse_egmi_res(node.data)
        mod_replaced = 0
        for img_hash, o_pay in list(entries.items()):
            if img_hash not in q_entries:
                continue
            q_path, q_pay = q_entries[img_hash]
            q_base = Path(q_path).name
            o_dec = decode_lvgl_v9_i8_body(o_pay)
            q_dec = decode_lvgl_v9_i8_body(q_pay)
            if o_dec is None or q_dec is None:
                continue
            ow, oh, ost, ofl, obody = o_dec
            qw, qh, qst, _, qbody = q_dec
            if (ow, oh) == (qw, qh):
                if ost == qst and obody == qbody:
                    skipped_same_pixels += 1
                    continue
                new_pay = encode_lvgl_v9_i8_body_native(
                    qw, qh, qst, qbody, compress_rle=(ofl == LV_IMAGE_FLAGS_COMPRESSED)
                )
                rw, rh, _, rflags = decode_lvgl_v9_i8_any(new_pay)
                assert (rw, rh) == (ow, oh)
                assert rflags == (LV_IMAGE_FLAGS_COMPRESSED if ofl == LV_IMAGE_FLAGS_COMPRESSED else 0)
                payload_delta += len(new_pay) - len(o_pay)
                entries[img_hash] = new_pay
                mod_replaced += 1
                replaced_total += 1
            else:
                # Preserve launcher.res and launcher.bin for grasslte + Q65_SCALED_LAUNCHER_ICONS
                if mod == "launcher" or q_base == "launcher.bin":
                    continue
                if (node.name, q_base) in DIFF_DIM_SKIP:
                    continue
                ar_o = ow / oh
                ar_q = qw / qh
                ar_diff = max(ar_o / ar_q, ar_q / ar_o)
                scale_max = max(ow / qw, qw / ow, oh / qh, qh / oh)
                if (node.name, q_base) not in DIFF_DIM_ALLOW and (ar_diff > 1.35 or scale_max > 2.2):
                    continue
                if (node.name, q_base) in DIFF_DIM_GLYPH_MATCH:
                    new_pay = transcode_q65_match_o65m_glyph_box(q_pay, o_pay)
                else:
                    crop_box = Q65_ANIM_CROP_BOXES.get((node.name, q_base))
                    new_pay = transcode_q65_to_o65m_entry(q_pay, o_pay, crop_box=crop_box)
                if new_pay is None:
                    continue
                payload_delta += len(new_pay) - len(o_pay)
                entries[img_hash] = new_pay
                mod_replaced += 1
                diff_dim_total += 1
        if mod_replaced:
            o_root.set_file(node.name, build_egmi_res(app_hash, entries), executable=node.executable)
            per_module[node.name] = per_module.get(node.name, 0) + mod_replaced

    # 2) Dedicated cross-frame animation porting (SpO2 50->26, HeartRate 15->22, Stress 25->30)
    spo2_count = 0
    for res_name, fn in (
        ("oxygen.res", port_spo2_assets),
        ("heartrate.res", port_heartrate_anim),
        ("pressure.res", port_pressure_anim),
    ):
        rf = o_root.get_file(res_name)
        if rf is None:
            continue
        app_hash, entries = parse_egmi_res(rf.data)
        staged = fn(q_files, entries)
        if staged:
            payload_delta += sum(len(v) - len(entries[k]) for k, v in staged.items())
            entries.update(staged)
            o_root.set_file(rf.name, build_egmi_res(app_hash, entries), executable=rf.executable)
            per_module[rf.name] = per_module.get(rf.name, 0) + len(staged)
            if res_name == "oxygen.res":
                spo2_count = len(staged)
            else:
                anim_total += len(staged)
        else:
            print(f"[Q65-EGMI] WARNING: {res_name} animation port returned 0 staged entries")

    # 3) Explicit renamed assets across Control Center, Pressure, Weather, Activities, Find Phone, Remote Camera
    renamed_by_res: Dict[str, List[Tuple[str, str]]] = {}
    for res_name, entry_name, q65_path in Q65_RENAMED_APP_ASSETS:
        renamed_by_res.setdefault(res_name, []).append((entry_name, q65_path))

    for res_name, items in sorted(renamed_by_res.items()):
        rf = o_root.get_file(res_name)
        if rf is None:
            continue
        app_hash, entries = parse_egmi_res(rf.data)
        mod_added = 0
        for entry_name, q65_path in items:
            q_raw = q_files.get(q65_path)
            target_hash = bkdr1313(entry_name)
            if q_raw is None or target_hash not in entries:
                continue
            new_pay = transcode_q65_to_o65m_entry(q_raw, entries[target_hash])
            if new_pay is None:
                continue
            payload_delta += len(new_pay) - len(entries[target_hash])
            entries[target_hash] = new_pay
            mod_added += 1
        if mod_added:
            o_root.set_file(res_name, build_egmi_res(app_hash, entries), executable=rf.executable)
            per_module[res_name] = per_module.get(res_name, 0) + mod_added
            renamed_total += mod_added

    # 3b) Restyle o65m-exclusive Control Center tiles (Keep-Screen-On, eSIM Cellular, Airplane Mode)
    #     and apply Liquid Glass styling across all 26 128x128 circular Control Center buttons.
    cc_rf = o_root.get_file("control_center.res")
    if cc_rf is not None:
        from liquid_glass_control_center import restyle_control_center_liquid_glass

        cc_app_hash, cc_entries = parse_egmi_res(cc_rf.data)
        cc_changed = False
        cc_staged = port_control_center_os4_tiles(q_files, cc_entries, grasslte_air=grasslte_air)
        if cc_staged:
            payload_delta += sum(len(v) - len(cc_entries[k]) for k, v in cc_staged.items())
            cc_entries.update(cc_staged)
            per_module[cc_rf.name] = per_module.get(cc_rf.name, 0) + len(cc_staged)
            renamed_total += len(cc_staged)
            cc_changed = True
        cc_glass = restyle_control_center_liquid_glass(cc_entries)
        if cc_glass:
            payload_delta += sum(len(v) - len(cc_entries[k]) for k, v in cc_glass.items())
            cc_entries.update(cc_glass)
            per_module[cc_rf.name] = per_module.get(cc_rf.name, 0) + len(cc_glass)
            cc_changed = True
        if cc_changed:
            o_root.set_file(cc_rf.name, build_egmi_res(cc_app_hash, cc_entries), executable=cc_rf.executable)

    # 3b-2) Clear opaque black outer stencil on common.res/battery_around.bin for Control Center blur
    common_rf = o_root.get_file("common.res")
    if common_rf is not None:
        from liquid_glass_control_center import restyle_common_battery_mask

        cm_app_hash, cm_entries = parse_egmi_res(common_rf.data)
        bat_staged = restyle_common_battery_mask(cm_entries)
        if bat_staged:
            payload_delta += sum(len(v) - len(cm_entries[k]) for k, v in bat_staged.items())
            cm_entries.update(bat_staged)
            o_root.set_file(common_rf.name, build_egmi_res(cm_app_hash, cm_entries), executable=common_rf.executable)
            per_module[common_rf.name] = per_module.get(common_rf.name, 0) + len(bat_staged)

    # 3c) Composite HyperOS 4 weather sky gradients + cloud overlays for o65m single-layer weather.res
    w_rf = o_root.get_file("weather.res")
    if w_rf is not None:
        w_app_hash, w_entries = parse_egmi_res(w_rf.data)
        w_staged = port_weather_os4_backgrounds(q_files, w_entries)
        if w_staged:
            payload_delta += sum(len(v) - len(w_entries[k]) for k, v in w_staged.items())
            w_entries.update(w_staged)
            o_root.set_file(w_rf.name, build_egmi_res(w_app_hash, w_entries), executable=w_rf.executable)
            per_module[w_rf.name] = per_module.get(w_rf.name, 0) + len(w_staged)
            renamed_total += len(w_staged)

    # 4) Cross-resolution Redmi Watch 7 (q65) HyperOS 4 launcher icons (activities + vitality)
    from PIL import Image

    scaled_replaced = 0
    for res_name, entry_name, q65_path in Q65_SCALED_LAUNCHER_ICONS:
        q_raw = q_files.get(q65_path)
        rf = o_root.get_file(res_name)
        if q_raw is None or rf is None:
            continue
        q_img = decode_lvgl_v9_i8_to_pil(q_raw)
        if q_img is None:
            continue
        app_hash, entries = parse_egmi_res(rf.data)
        target_hash = bkdr1313(entry_name)
        if target_hash not in entries:
            continue
        o_dec = decode_lvgl_v9_i8_body(entries[target_hash])
        if o_dec is None:
            continue
        ow, oh, _, ofl, _ = o_dec
        resized = q_img.resize((ow, oh), Image.Resampling.LANCZOS)
        new_pay = encode_lvgl_v9_i8(resized, compress=(ofl == LV_IMAGE_FLAGS_COMPRESSED))
        rw, rh, _, rflags = decode_lvgl_v9_i8_any(new_pay)
        assert (rw, rh) == (ow, oh)
        assert rflags == (LV_IMAGE_FLAGS_COMPRESSED if ofl == LV_IMAGE_FLAGS_COMPRESSED else 0)
        payload_delta += len(new_pay) - len(entries[target_hash])
        entries[target_hash] = new_pay
        o_root.set_file(res_name, build_egmi_res(app_hash, entries), executable=rf.executable)
        scaled_replaced += 1
        per_module[res_name] = per_module.get(res_name, 0) + 1

    reorder_romfs_for_delta(o_root)
    rebuilt = build_romfs(vol_name, o_root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)
    if len(rebuilt) > O65M_STOCK_APP_MAX_SIZE:
        raise ValueError(
            f"Rebuilt vela_app.bin ({len(rebuilt):,} B) exceeds stock ceiling "
            f"({O65M_STOCK_APP_MAX_SIZE:,} B)"
        )
    v_vol, _, v_stats = parse_romfs(rebuilt, verify_checksums=True)
    if v_stats["unaligned_files"] != 0:
        raise ValueError(f"Rebuilt vela_app.bin has {v_stats['unaligned_files']} unaligned files")

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(rebuilt)
    sha = hashlib.sha256(rebuilt).hexdigest()[:12]
    print(
        f"[Q65-EGMI] Built {out_path} ({len(rebuilt):,} B / ceiling {O65M_STOCK_APP_MAX_SIZE:,} B, "
        f"delta={len(rebuilt) - len(o_raw):+,} B, vol={v_vol!r}, replaced={replaced_total} exact + "
        f"{diff_dim_total} scaled + {spo2_count} oxygen + {anim_total} health_anim + "
        f"{renamed_total} renamed + {scaled_replaced} launcher across {len(per_module)} .res, "
        f"skipped_identical={skipped_same_pixels}, sha256={sha})"
    )
    return {
        "out": str(out_path),
        "size": len(rebuilt),
        "delta": len(rebuilt) - len(o_raw),
        "replaced": replaced_total,
        "diff_dim_replaced": diff_dim_total,
        "renamed_replaced": renamed_total,
        "anim_replaced": anim_total,
        "scaled_replaced": scaled_replaced,
        "spo2_replaced": spo2_count,
        "skipped_identical": skipped_same_pixels,
        "modules": per_module,
    }


def patch_whatsapp(
    q_files: Dict[str, bytes],
    o65m_source: Path,
    out_path: Path,
) -> Dict[str, object]:
    """Patch exact-dimension updated `whatsapp/*.bin` icons inside o65m `vela_system.bin`."""
    o_raw = load_bin_from_dir_or_zip(o65m_source, "vela_system.bin")
    vol_name, o_root, _ = parse_romfs(o_raw, verify_checksums=True)
    o_files = walk_romfs_files(o_root)

    replaced = 0
    skipped = 0
    for rel_path, o_pay in sorted(o_files.items()):
        if not rel_path.startswith("whatsapp/") or not rel_path.endswith(".bin"):
            continue
        q_path = "system/" + rel_path
        if q_path not in q_files:
            continue
        o_dec = decode_lvgl_v9_i8_body(o_pay)
        q_dec = decode_lvgl_v9_i8_body(q_files[q_path])
        if o_dec is None or q_dec is None:
            continue
        ow, oh, ost, ofl, obody = o_dec
        qw, qh, qst, _, qbody = q_dec
        if (ow, oh) != (qw, qh):
            continue
        if ost == qst and obody == qbody:
            skipped += 1
            continue
        new_pay = encode_lvgl_v9_i8_body_native(
            qw, qh, qst, qbody, compress_rle=(ofl == LV_IMAGE_FLAGS_COMPRESSED)
        )
        rw, rh, _, _ = decode_lvgl_v9_i8_any(new_pay)
        assert (rw, rh) == (ow, oh)
        if set_romfs_nested_file(o_root, rel_path, new_pay):
            replaced += 1

    rebuilt = build_romfs(vol_name, o_root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)
    if len(rebuilt) > O65M_STOCK_SYSTEM_MAX_SIZE:
        raise ValueError(
            f"Rebuilt vela_system.bin ({len(rebuilt):,} B) exceeds stock ceiling "
            f"({O65M_STOCK_SYSTEM_MAX_SIZE:,} B)"
        )
    v_vol, _, v_stats = parse_romfs(rebuilt, verify_checksums=True)
    if v_stats["unaligned_files"] != 0:
        raise ValueError(f"Rebuilt vela_system.bin has {v_stats['unaligned_files']} unaligned files")

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(rebuilt)
    sha = hashlib.sha256(rebuilt).hexdigest()[:12]
    print(
        f"[Q65-WA] Built {out_path} ({len(rebuilt):,} B / ceiling {O65M_STOCK_SYSTEM_MAX_SIZE:,} B, "
        f"delta={len(rebuilt) - len(o_raw):+,} B, vol={v_vol!r}, replaced={replaced} icons, "
        f"skipped_identical={skipped}, sha256={sha})"
    )
    return {
        "out": str(out_path),
        "size": len(rebuilt),
        "delta": len(rebuilt) - len(o_raw),
        "replaced": replaced,
    }


def patch_drain(
    q_files: Dict[str, bytes],
    o65m_source: Path,
    out_path: Path,
) -> Dict[str, object]:
    """Port 154-frame HyperOS 4 water-ejection animation into `drain/start1..249.bin` in `vela_system.bin`."""
    o_raw = load_bin_from_dir_or_zip(o65m_source, "vela_system.bin")
    vol_name, o_root, _ = parse_romfs(o_raw, verify_checksums=True)
    o_files = walk_romfs_files(o_root)

    drain_slots = sorted(
        (int(p[len("drain/start") : -len(".bin")]), p)
        for p in o_files
        if p.startswith("drain/start") and p.endswith(".bin") and p[len("drain/start") : -len(".bin")].isdigit()
    )
    if not drain_slots:
        raise ValueError("No drain/start*.bin frames found in o65m vela_system.bin")

    src_count = 154
    target_count = len(drain_slots)
    encoded_cache: Dict[int, bytes] = {}
    replaced = 0

    for idx_pos, (_, rel_path) in enumerate(drain_slots, start=1):
        src_idx = phase_frame_index(idx_pos, target_count, src_count, src_base=1)
        if src_idx not in encoded_cache:
            q_pay = q_files.get(f"system/drain/drain_{src_idx}.bin")
            if q_pay is None:
                raise ValueError(f"Missing q65 drain frame system/drain/drain_{src_idx}.bin")
            new_pay = transcode_q65_to_o65m_entry(
                q_pay, o_files[rel_path], bg_rgba=(0, 0, 0, 255), crop_box=Q65_DRAIN_CROP_BOX
            )
            if new_pay is None:
                raise ValueError(f"Failed to transcode q65 drain frame {src_idx}")
            encoded_cache[src_idx] = new_pay
        if set_romfs_nested_file(o_root, rel_path, encoded_cache[src_idx]):
            replaced += 1

    rebuilt = build_romfs(vol_name, o_root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)
    if len(rebuilt) > O65M_STOCK_SYSTEM_MAX_SIZE:
        raise ValueError(
            f"Rebuilt vela_system.bin ({len(rebuilt):,} B) exceeds stock ceiling "
            f"({O65M_STOCK_SYSTEM_MAX_SIZE:,} B)"
        )
    v_vol, _, v_stats = parse_romfs(rebuilt, verify_checksums=True)
    if v_stats["unaligned_files"] != 0:
        raise ValueError(f"Rebuilt vela_system.bin has {v_stats['unaligned_files']} unaligned files")

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(rebuilt)
    sha = hashlib.sha256(rebuilt).hexdigest()[:12]
    print(
        f"[Q65-DRAIN] Built {out_path} ({len(rebuilt):,} B / ceiling {O65M_STOCK_SYSTEM_MAX_SIZE:,} B, "
        f"delta={len(rebuilt) - len(o_raw):+,} B, vol={v_vol!r}, replaced={replaced} frames "
        f"(from {len(encoded_cache)} unique q65 frames), sha256={sha})"
    )
    return {
        "out": str(out_path),
        "size": len(rebuilt),
        "delta": len(rebuilt) - len(o_raw),
        "replaced": replaced,
    }


def patch_misc(
    q_files: Dict[str, bytes],
    o65m_source: Path,
    out_path: Path,
) -> Dict[str, object]:
    """Update `ssl/curl/ca-certificates.crt`, `zoneinfo/*`, and `run_course/*` in `vela_misc.bin`.

    Strictly preserves `o65m` `spec/spec_config.json`, `sport/*`, and all audio files.
    """
    o_raw = load_bin_from_dir_or_zip(o65m_source, "vela_misc.bin")
    vol_name, o_root, _ = parse_romfs(o_raw, verify_checksums=True)
    o_files = walk_romfs_files(o_root)

    counts = {"ca_certs": 0, "zoneinfo": 0, "run_course": 0}
    for rel_path, o_data in sorted(o_files.items()):
        q_path = "misc/" + rel_path
        if q_path not in q_files:
            continue
        q_data = q_files[q_path]
        if q_data == o_data:
            continue
        if rel_path == "ssl/curl/ca-certificates.crt":
            if set_romfs_nested_file(o_root, rel_path, q_data):
                counts["ca_certs"] += 1
        elif rel_path.startswith("zoneinfo/"):
            if set_romfs_nested_file(o_root, rel_path, q_data):
                counts["zoneinfo"] += 1
        elif rel_path.startswith("run_course/"):
            if set_romfs_nested_file(o_root, rel_path, q_data):
                counts["run_course"] += 1

    rebuilt = build_romfs(vol_name, o_root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)
    if len(rebuilt) > O65M_STOCK_MISC_MAX_SIZE:
        raise ValueError(
            f"Rebuilt vela_misc.bin ({len(rebuilt):,} B) exceeds stock ceiling "
            f"({O65M_STOCK_MISC_MAX_SIZE:,} B)"
        )
    v_vol, _, v_stats = parse_romfs(rebuilt, verify_checksums=True)
    if v_stats["unaligned_files"] != 0:
        raise ValueError(f"Rebuilt vela_misc.bin has {v_stats['unaligned_files']} unaligned files")

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(rebuilt)
    sha = hashlib.sha256(rebuilt).hexdigest()[:12]
    print(
        f"[Q65-MISC] Built {out_path} ({len(rebuilt):,} B / ceiling {O65M_STOCK_MISC_MAX_SIZE:,} B, "
        f"delta={len(rebuilt) - len(o_raw):+,} B, vol={v_vol!r}, "
        f"ca_certs={counts['ca_certs']}, zoneinfo={counts['zoneinfo']}, "
        f"run_course={counts['run_course']}, sha256={sha})"
    )
    return {
        "out": str(out_path),
        "size": len(rebuilt),
        "delta": len(rebuilt) - len(o_raw),
        "counts": counts,
    }


def extract_watchfaces(q_files: Dict[str, bytes], out_dir: Path) -> List[Dict[str, object]]:
    """Extract all 9 native 432x514 square watchfaces + 6 AOD watchfaces."""
    out_dir.mkdir(parents=True, exist_ok=True)
    manifest: List[Dict[str, object]] = []
    for path in sorted(q_files):
        if not (path.startswith("watchface/") and path.endswith("/resource.bin")):
            continue
        data = q_files[path]
        if len(data) < 4 or data[:4] != bytes.fromhex("5aa53412"):
            continue
        parts = path.split("/")
        if len(parts) == 3:
            wf_id = parts[1]
            kind = "main"
            dest = out_dir / f"{wf_id}.bin"
        elif len(parts) == 4 and parts[1] == "aod":
            wf_id = parts[2]
            kind = "aod"
            (out_dir / "aod").mkdir(parents=True, exist_ok=True)
            dest = out_dir / "aod" / f"{wf_id}.bin"
        else:
            continue
        dest.write_bytes(data)
        manifest.append(
            {
                "id": wf_id,
                "kind": kind,
                "file": str(dest.relative_to(out_dir)),
                "size": len(data),
                "sha256": hashlib.sha256(data).hexdigest(),
                "magic": data[:4].hex(),
            }
        )
    (out_dir / "watchface_manifest.json").write_text(
        json.dumps({"source": "miwear.watch.q65 (4.100.125)", "watchfaces": manifest}, indent=2) + "\n",
        encoding="utf-8",
    )
    main_cnt = sum(1 for m in manifest if m["kind"] == "main")
    aod_cnt = sum(1 for m in manifest if m["kind"] == "aod")
    print(f"[Q65-WF] Extracted {main_cnt} main + {aod_cnt} AOD watchfaces -> {out_dir}")
    return manifest


def extract_rpks(q_files: Dict[str, bytes], out_dir: Path) -> List[Dict[str, object]]:
    """Extract all QuickApp `.rpk` packages from q65 `quickapp/*.rpk`."""
    out_dir.mkdir(parents=True, exist_ok=True)
    manifest: List[Dict[str, object]] = []
    for path in sorted(q_files):
        if not (path.startswith("quickapp/") and path.endswith(".rpk")):
            continue
        data = q_files[path]
        fname = Path(path).name
        dest = out_dir / fname
        dest.write_bytes(data)
        pkg_meta: Dict[str, object] = {}
        try:
            with zipfile.ZipFile(dest, "r") as zf:
                if "manifest.json" in zf.namelist():
                    m = json.loads(zf.read("manifest.json").decode("utf-8", "replace"))
                    pkg_meta = {
                        "package": m.get("package"),
                        "name": m.get("name"),
                        "versionName": m.get("versionName"),
                        "versionCode": m.get("versionCode"),
                    }
        except zipfile.BadZipFile:
            pass
        manifest.append(
            {
                "file": fname,
                "size": len(data),
                "sha256": hashlib.sha256(data).hexdigest(),
                **pkg_meta,
            }
        )
    (out_dir / "rpk_manifest.json").write_text(
        json.dumps({"source": "miwear.watch.q65 (4.100.125)", "rpks": manifest}, indent=2) + "\n",
        encoding="utf-8",
    )
    print(f"[Q65-RPK] Extracted {len(manifest)} QuickApp .rpk packages -> {out_dir}")
    return manifest


def transcode_watchface_blob_lz4_to_rle(blob: bytes) -> Tuple[bytes, Dict[str, int]]:
    """Scan a `5aa53412` watchface container for embedded LVGL v9 LZ4 images.

    Transcodes embedded LZ4 (`method=2`) images to RLE (`method=1`) with round-trip
    pixel-exact verification. For fixed-offset binary containers, an image is replaced
    in-place only when the encoded RLE payload fits within the original LZ4 slot
    (zero-padded to preserve all downstream offsets); larger RLE encodings are still
    verified via round-trip decode and counted under `oversized_rle`.
    """
    out = bytearray(blob)
    stats = {
        "lz4_found": 0,
        "transcoded_in_place": 0,
        "verified_only": 0,
        "oversized_rle": 0,
        "rle_size_delta": 0,
    }
    supported_cfs = {
        LV_COLOR_FORMAT_I8,
        LV_COLOR_FORMAT_RGB888,
        LV_COLOR_FORMAT_ARGB8888,
        LV_COLOR_FORMAT_XRGB8888,
        LV_COLOR_FORMAT_RGB565,
        LV_COLOR_FORMAT_RGB565A8,
    }
    n = len(blob)
    pos = 0
    while pos + 24 <= n:
        idx = blob.find(bytes([LVGL_V9_MAGIC]), pos)
        if idx < 0 or idx + 24 > n:
            break
        _, cf, flags, w, h, stride, _ = struct.unpack_from("<BBHHHHH", blob, idx)
        if (
            cf not in supported_cfs
            or flags != LV_IMAGE_FLAGS_COMPRESSED
            or w == 0
            or h == 0
            or w > 1024
            or h > 1024
            or stride < w
            or stride > 4096
        ):
            pos = idx + 1
            continue
        method_word, comp_sz, decomp_sz = struct.unpack_from("<III", blob, idx + 12)
        if (method_word & 0xF) != LV_IMAGE_COMPRESS_LZ4 or comp_sz == 0 or idx + 24 + comp_sz > n:
            pos = idx + 1
            continue
        expected_min = lvgl_v9_raw_body_len(cf, w, h, stride)
        if expected_min is None or decomp_sz < expected_min or decomp_sz > expected_min + 4096:
            pos = idx + 1
            continue
        slot_len = 24 + comp_sz
        candidate = blob[idx : idx + slot_len]
        try:
            rle_payload = transcode_lvgl_v9_lz4_to_rle(candidate, verify_roundtrip=True)
        except ValueError:
            pos = idx + 1
            continue
        stats["lz4_found"] += 1
        stats["rle_size_delta"] += len(rle_payload) - slot_len
        if len(rle_payload) <= slot_len:
            out[idx : idx + len(rle_payload)] = rle_payload
            if len(rle_payload) < slot_len:
                out[idx + len(rle_payload) : idx + slot_len] = b"\x00" * (slot_len - len(rle_payload))
            stats["transcoded_in_place"] += 1
        else:
            stats["oversized_rle"] += 1
            stats["verified_only"] += 1
        pos = idx + slot_len
    return bytes(out), stats


def port_watchfaces(
    q_files: Dict[str, bytes],
    out_dir: Path,
    *,
    max_watchface_size: int = Q65_WATCHFACE_DEFAULT_MAX_SIZE,
    max_total_size: int = Q65_WATCHFACE_DEFAULT_TOTAL_MAX_SIZE,
) -> Dict[str, object]:
    """Discover q65 native 432x514 main + AOD watchfaces, transcode LZ4->RLE, and check budgets."""
    out_dir.mkdir(parents=True, exist_ok=True)
    items: List[Dict[str, object]] = []
    total_bytes = 0
    total_transcoded = 0
    total_oversized_rle = 0
    over_budget: List[str] = []

    for path in sorted(q_files):
        if not path.startswith("watchface/"):
            continue
        data = q_files[path]
        parts = path.split("/")
        if path.endswith("/resource.bin") and len(parts) == 3:
            wf_id = parts[1]
            kind = "main"
            dest = out_dir / f"{wf_id}.bin"
        elif path.endswith("/resource.bin") and len(parts) == 4 and parts[1] == "aod":
            wf_id = parts[2]
            kind = "aod"
            (out_dir / "aod").mkdir(parents=True, exist_ok=True)
            dest = out_dir / "aod" / f"{wf_id}.bin"
        elif path.endswith(".res"):
            wf_id = Path(path).stem
            kind = "aod" if len(parts) >= 3 and parts[1] == "aod" else "res"
            sub = out_dir / "aod" if kind == "aod" else out_dir
            sub.mkdir(parents=True, exist_ok=True)
            dest = sub / Path(path).name
        else:
            continue

        if data[:4] == b"EGMI":
            out_data, wf_stats = transcode_egmi_lz4_to_rle(data)
            total_transcoded += wf_stats["transcoded"]
            fmt = "egmi"
        elif data[:4] == Q65_WATCHFACE_MAGIC:
            out_data, wf_stats = transcode_watchface_blob_lz4_to_rle(data)
            total_transcoded += wf_stats["transcoded_in_place"]
            total_oversized_rle += wf_stats["oversized_rle"]
            fmt = "5aa53412"
        elif data[:1] == bytes([LVGL_V9_MAGIC]):
            out_data = transcode_lvgl_v9_lz4_to_rle(data, verify_roundtrip=True)
            transcoded = 1 if out_data != data else 0
            wf_stats = {"transcoded": transcoded}
            total_transcoded += transcoded
            fmt = "lvgl_v9"
        else:
            continue

        dest.write_bytes(out_data)
        total_bytes += len(out_data)
        within_budget = len(out_data) <= max_watchface_size
        if not within_budget:
            over_budget.append(str(dest.relative_to(out_dir)))
        items.append(
            {
                "id": wf_id,
                "kind": kind,
                "format": fmt,
                "file": str(dest.relative_to(out_dir)),
                "src_size": len(data),
                "out_size": len(out_data),
                "within_budget": within_budget,
                "sha256": hashlib.sha256(out_data).hexdigest(),
                "stats": wf_stats,
            }
        )

    total_within_budget = total_bytes <= max_total_size
    report = {
        "source": "miwear.watch.q65 (4.100.125)",
        "native_size": list(Q65_WATCHFACE_NATIVE_SIZE),
        "max_watchface_size": max_watchface_size,
        "max_total_size": max_total_size,
        "total_bytes": total_bytes,
        "total_within_budget": total_within_budget,
        "over_budget": over_budget,
        "total_transcoded": total_transcoded,
        "total_oversized_rle": total_oversized_rle,
        "watchfaces": items,
    }
    (out_dir / "watchface_port_manifest.json").write_text(
        json.dumps(report, indent=2) + "\n",
        encoding="utf-8",
    )
    print(
        f"[Q65-WF-PORT] Processed {len(items)} watchfaces "
        f"({total_bytes:,} B / budget {max_total_size:,} B, "
        f"transcoded={total_transcoded}, oversized_rle={total_oversized_rle}, "
        f"over_budget={len(over_budget)}) -> {out_dir}"
    )
    return report


def _classify_q65_rpk_family(pkg_id: str, fname: str) -> Optional[str]:
    hay = f"{pkg_id} {fname}".lower()
    for family, keywords in Q65_RPK_KEYWORDS.items():
        if any(kw in hay for kw in keywords):
            return family
    return None


def port_q65_rpks(
    q_files: Dict[str, bytes],
    o65m_source: Path,
    out_path: Path,
    *,
    max_size: int = STOCK_QUICKAPP_MAX_SIZE,
) -> Dict[str, object]:
    """Port updated q65 QuickApp `.rpk` packages into o65m `vela_quickapp.bin`.

    Targets the 6 updated q65 families (WeChat RTOS, SmartHome, BaiduMap, NetEase,
    Ximalaya, Baicizhan) plus any exact package match already listed in `rpk_info.json`.
    Strictly enforces `len(rebuilt) <= max_size` (default: 9,304,064 B).
    """
    o_raw = load_bin_from_dir_or_zip(o65m_source, "vela_quickapp.bin")
    vol_name, root, _ = parse_romfs(o_raw, verify_checksums=True)
    info = load_rpk_info(root)
    app_list = info.get("appList")
    if not isinstance(app_list, list):
        raise ValueError("rpk_info.json missing 'appList' array")

    existing_by_pkg: Dict[str, Dict[str, object]] = {}
    for entry in app_list:
        if isinstance(entry, dict) and entry.get("package"):
            existing_by_pkg[str(entry["package"])] = entry

    updated: List[Dict[str, object]] = []
    skipped_unmatched: List[str] = []

    for path in sorted(q_files):
        if not (path.startswith("quickapp/") and path.endswith(".rpk")):
            continue
        rpk_bytes = q_files[path]
        fname = Path(path).name
        try:
            manifest = read_rpk_manifest(rpk_bytes, fname)
        except Exception:
            skipped_unmatched.append(fname)
            continue
        pkg_id = str(manifest.get("package") or "")
        if not pkg_id:
            skipped_unmatched.append(fname)
            continue

        family = _classify_q65_rpk_family(pkg_id, fname)
        target_entry = existing_by_pkg.get(pkg_id)
        if target_entry is None and family is None:
            skipped_unmatched.append(fname)
            continue

        if target_entry is not None:
            dest_name = str(target_entry.get("fileName") or target_entry.get("file") or fname)
            old_file = root.get_file(dest_name)
            old_size = len(old_file.data) if old_file is not None else 0
            root.set_file(dest_name, rpk_bytes, executable=(old_file.executable if old_file else False))
            target_entry["fileName"] = dest_name
            target_entry["size"] = len(rpk_bytes)
            if "versionName" in manifest:
                target_entry["versionName"] = manifest["versionName"]
            if "versionCode" in manifest:
                target_entry["versionCode"] = manifest["versionCode"]
            if "md5" in target_entry:
                target_entry["md5"] = hashlib.md5(rpk_bytes).hexdigest()
            action = "updated"
        else:
            dest_name = fname
            old_size = 0
            root.set_file(dest_name, rpk_bytes, executable=False)
            new_entry: Dict[str, object] = {
                "package": pkg_id,
                "fileName": dest_name,
                "size": len(rpk_bytes),
            }
            if "name" in manifest:
                new_entry["name"] = manifest["name"]
            if "versionName" in manifest:
                new_entry["versionName"] = manifest["versionName"]
            if "versionCode" in manifest:
                new_entry["versionCode"] = manifest["versionCode"]
            app_list.append(new_entry)
            existing_by_pkg[pkg_id] = new_entry
            action = "added"

        updated.append(
            {
                "package": pkg_id,
                "family": family or "exact_match",
                "file": dest_name,
                "action": action,
                "old_size": old_size,
                "new_size": len(rpk_bytes),
                "versionName": manifest.get("versionName"),
                "versionCode": manifest.get("versionCode"),
            }
        )

    info_bytes = (json.dumps(info, indent=2, ensure_ascii=False) + "\n").encode("utf-8")
    root.set_file("rpk_info.json", info_bytes, executable=True)

    rebuilt = build_romfs(vol_name, root, data_align=DATA_ALIGN, pad_align=IMAGE_PAD_ALIGN)
    if len(rebuilt) > max_size:
        raise ValueError(
            f"Rebuilt vela_quickapp.bin ({len(rebuilt):,} B) exceeds ceiling "
            f"({max_size:,} B, over by {len(rebuilt) - max_size:,} B)"
        )
    verify_quickapp_romfs(rebuilt, max_size=max_size)

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(rebuilt)
    sha = hashlib.sha256(rebuilt).hexdigest()[:12]
    print(
        f"[Q65-RPK-PORT] Built {out_path} ({len(rebuilt):,} B / ceiling {max_size:,} B, "
        f"delta={len(rebuilt) - len(o_raw):+,} B, updated={len(updated)} rpks, sha256={sha})"
    )
    return {
        "out": str(out_path),
        "size": len(rebuilt),
        "max_size": max_size,
        "delta": len(rebuilt) - len(o_raw),
        "updated": updated,
        "skipped_unmatched": skipped_unmatched,
    }


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------

def main() -> int:
    parser = argparse.ArgumentParser(
        description="Port Redmi Watch 7 (q65, HyperOS 4.100.125) native 432x514 assets to o65m."
    )
    parser.add_argument(
        "--q65",
        type=Path,
        required=True,
        help="Path to q65 firmware ZIP (q65_fw.bin) or vela_resource.bin; auto-downloaded if missing",
    )
    parser.add_argument(
        "--q65-url",
        default=DEFAULT_Q65_FW_URL,
        help="Download URL for q65 firmware when --q65 does not exist locally",
    )
    parser.add_argument(
        "--o65m",
        type=Path,
        help="Input o65m OTA .zip or directory of vela_*.bin files (required for --patch-* / --port-q65-rpks)",
    )
    parser.add_argument(
        "--grasslte",
        type=Path,
        default=None,
        help="Optional Xiaomi Watch 5 eSIM (grasslte) mcu_res_ota.zip or dir for HyperOS 4 Airplane Mode icons",
    )
    parser.add_argument(
        "--out-dir",
        type=Path,
        help="Output directory for patched vela_*.bin files (default: writes into --out-dir/patched_bins)",
    )
    parser.add_argument(
        "--in-place-bins-dir",
        type=Path,
        help="Directory containing already-patched vela_*.bin files to overlay in place (used by build_hybrid_private.py)",
    )
    parser.add_argument("--patch-egmi", action="store_true", help="Patch exact/scaled/renamed/animation EGMI assets in vela_app.bin")
    parser.add_argument("--patch-whatsapp", action="store_true", help="Patch 100 WhatsApp icons in vela_system.bin")
    parser.add_argument("--patch-drain", action="store_true", help="Patch 249 water-ejection animation frames in vela_system.bin")
    parser.add_argument("--patch-misc", action="store_true", help="Update ca-certificates, zoneinfo, run_course in vela_misc.bin")
    parser.add_argument("--extract-watchfaces", type=Path, help="Extract 9 main + 6 AOD watchfaces to this directory")
    parser.add_argument(
        "--port-watchfaces",
        type=Path,
        help="Discover q65 432x514 main + AOD watchfaces, transcode LZ4->RLE, verify round-trip, and check budgets",
    )
    parser.add_argument(
        "--watchface-max-bytes",
        type=int,
        default=Q65_WATCHFACE_DEFAULT_MAX_SIZE,
        help=f"Per-watchface size budget in bytes for --port-watchfaces (default: {Q65_WATCHFACE_DEFAULT_MAX_SIZE})",
    )
    parser.add_argument(
        "--watchface-total-max-bytes",
        type=int,
        default=Q65_WATCHFACE_DEFAULT_TOTAL_MAX_SIZE,
        help=f"Total watchface budget in bytes for --port-watchfaces (default: {Q65_WATCHFACE_DEFAULT_TOTAL_MAX_SIZE})",
    )
    parser.add_argument("--extract-rpks", type=Path, help="Extract 6 QuickApp .rpk packages to this directory")
    parser.add_argument(
        "--port-q65-rpks",
        action="store_true",
        help="Port updated q65 RPKs (WeChat RTOS, SmartHome, BaiduMap, NetEase, Ximalaya, Baicizhan) into vela_quickapp.bin with 9,304,064 B ceiling",
    )
    args = parser.parse_args()

    if not args.q65.exists():
        fetch_q65_firmware(args.q65_url, args.q65)

    q_files = load_q65_resource_files(args.q65)

    need_patch = (
        args.patch_egmi
        or args.patch_whatsapp
        or args.patch_drain
        or args.patch_misc
        or args.port_q65_rpks
    )
    if need_patch:
        if args.in_place_bins_dir is not None:
            bins_dir = args.in_place_bins_dir
            bins_dir.mkdir(parents=True, exist_ok=True)
        else:
            if args.out_dir is None:
                parser.error("--out-dir or --in-place-bins-dir is required with --patch-* / --port-q65-rpks")
            bins_dir = args.out_dir / "patched_bins"
            bins_dir.mkdir(parents=True, exist_ok=True)

        if args.patch_egmi:
            src = bins_dir / "vela_app.bin" if (bins_dir / "vela_app.bin").is_file() else args.o65m
            if src is None:
                parser.error("--o65m is required when vela_app.bin is not in --in-place-bins-dir")
            grasslte_air = (
                load_grasslte_control_center_air_assets(args.grasslte)
                if args.grasslte is not None and args.grasslte.exists()
                else None
            )
            patch_egmi(q_files, src, bins_dir / "vela_app.bin", grasslte_air=grasslte_air)

        if args.patch_whatsapp:
            src = bins_dir / "vela_system.bin" if (bins_dir / "vela_system.bin").is_file() else args.o65m
            if src is None:
                parser.error("--o65m is required when vela_system.bin is not in --in-place-bins-dir")
            patch_whatsapp(q_files, src, bins_dir / "vela_system.bin")

        if args.patch_drain:
            src = bins_dir / "vela_system.bin" if (bins_dir / "vela_system.bin").is_file() else args.o65m
            if src is None:
                parser.error("--o65m is required when vela_system.bin is not in --in-place-bins-dir")
            patch_drain(q_files, src, bins_dir / "vela_system.bin")

        if args.patch_misc:
            src = bins_dir / "vela_misc.bin" if (bins_dir / "vela_misc.bin").is_file() else args.o65m
            if src is None:
                parser.error("--o65m is required when vela_misc.bin is not in --in-place-bins-dir")
            patch_misc(q_files, src, bins_dir / "vela_misc.bin")

        if args.port_q65_rpks:
            src = bins_dir / "vela_quickapp.bin" if (bins_dir / "vela_quickapp.bin").is_file() else args.o65m
            if src is None:
                parser.error("--o65m is required when vela_quickapp.bin is not in --in-place-bins-dir")
            port_q65_rpks(q_files, src, bins_dir / "vela_quickapp.bin", max_size=STOCK_QUICKAPP_MAX_SIZE)

    if args.extract_watchfaces:
        extract_watchfaces(q_files, args.extract_watchfaces)

    if args.port_watchfaces:
        port_watchfaces(
            q_files,
            args.port_watchfaces,
            max_watchface_size=args.watchface_max_bytes,
            max_total_size=args.watchface_total_max_bytes,
        )

    if args.extract_rpks:
        extract_rpks(q_files, args.extract_rpks)

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
