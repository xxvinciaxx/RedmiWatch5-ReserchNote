use anyhow::{anyhow, bail, Result};
use sha2::{Digest, Sha256};

pub const EXPECTED_AP_SIZE: usize = 21_979_136;
pub const EXPECTED_AP_SHA256: &str =
    "5854008a0df5e2d2a04e0dc1187403bcbf56c7b0254d6c5d589cbb311457f400";
pub const BASE_ADDR: usize = 0x605C_0000;

pub const EXPECTED_SENSOR_SIZE: usize = 876_544;
pub const EXPECTED_SENSOR_SHA256: &str =
    "42a771bd3a993563434ac3ef869b0912e8d25cca4c43c582720ccc0f0645254b";
pub const SENSOR_BASE_ADDR: usize = 0x0000_A000;

// Pre-verified constant/data table expectations (file offsets in vela_ap.bin)
const QA_LIMIT_OFF: usize = 0x4882D4;
const QA_LIMIT_EXPECT: &[u8] = &[0x13, 0x28, 0x26, 0xdc];
const QA_LIMIT_NEW: &[u8] = &[0xff, 0x28];

const WF_LIMIT_OFF: usize = 0x55EC10;
const WF_LIMIT_EXPECT: &[u8] = &[0x13, 0x2c, 0x01, 0xd9];
const WF_LIMIT_NEW: &[u8] = &[0xff, 0x2c];

const QA_SPACE_OFF: usize = 0x4882F4;
const WF_SPACE_OFF: usize = 0x55EC2E;
const SPACE_EXPECT: &[u8] = &[0xb2, 0xf1, 0xaf, 0x5f, 0x73, 0xf1, 0x00, 0x03];
const SPACE_NEW: &[u8] = &[0xb2, 0xf1, 0x00, 0x7f]; // cmp.w r2, #0x02000000 (32 MB)

const MENU_TABLE_OFF: usize = 0x14AD49C;
const MENU_ENTRY_SIZE: usize = 28;
const MENU_ENTRY_0_EXPECT: &str = "b0622961502b296100000000350000000a0000002d69a76000000000";
const MENU_ENTRY_6_EXPECT: &str = "f46329612464296100000000370000000a0000002d69a76000000000";

const PPG_TABLE_SLOT_OFF: usize = 0x12BA458;
const PPG_TABLE_SLOT_ORIG: &[u8] = &[0xa8, 0x2c, 0x21, 0x61]; // ORB_ID(sensor_humi)
const PPG_TABLE_SLOT_NEW: &[u8] = &[0x18, 0x30, 0x21, 0x61]; // ORB_ID(sensor_ppgd)

const HUMI_CB_OFF: usize = 0x7A9608;
const HUMI_CB_ORIG_HEX: &str = concat!(
    "f0b587b004afd0b31546c2b3d0e93d23",
    "014650f8046c0c1f304627f1c9fe18b3",
    "d5ed027afdeee77a304617ee901a28f1",
    "55fa9fed197b01238ded007b03970293",
    "d4e93e23c7e90001304628f165fb0b46",
    "0246304627f1ccfed7e90023304627f1",
    "c7fe0c37bd46f0bd0d4a40f293130320",
    "0c49009239f08eff"
);
const HUMI_CB_NEW_HEX: &str = concat!(
    "2de9f04188b006af98b392b3182b30d3",
    "154602eb0308d0e93d2350f8046c041f",
    "304627f1c5fe20b3d4e93e23032b20d0",
    "a968304628f152fa9fed177b01238ded",
    "007b03970293d4e93e23c7e900013046",
    "28f162fb0b460246304627f1c9fed7e9",
    "0023304627f1c4fe183505f118034345",
    "dad908b0bde8f081"
);
const HUMI_CB_LIT_OFF: usize = 0x7A96A0;
const HUMI_CB_LIT_EXPECT: &[u8] = &[0x00, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00];

const PPG_DEFAULT_INTERVAL_OFF: usize = 0x7A9F72;
const PPG_DEFAULT_INTERVAL_EXPECT_HEX: &str = "40f20e3303208f4a9649009539f00dfb";
const PPG_DEFAULT_INTERVAL_NEW_HEX: &str = "b9f1080f04d128237b6100f0dbb800bf";

const PPG_FIRST_SUB_BR_OFF: usize = 0x7AA1A0;
const PPG_FIRST_SUB_BR_EXPECT: &[u8] = &[0xe9, 0xe6];
const PPG_FIRST_SUB_BR_NEW: &[u8] = &[0xe7, 0xe6];

const QAPP_BG_TIMEOUT_OFF: usize = 0x489018;
const QAPP_BG_TIMEOUT_EXPECT: &[u8] = &[0x90, 0xb5, 0x8f, 0xb0, 0x14, 0x4c, 0x02, 0xaf];
const QAPP_BG_TIMEOUT_NEW: &[u8] = &[0x70, 0x47];

const WF_CLICK_CMP_OFF: usize = 0x96F878;
const WF_CLICK_CMP_EXPECT: &[u8] = &[0x42, 0x2d, 0xc7, 0xe9, 0x13, 0x86];
const WF_CLICK_CMP_NEW: &[u8] = &[0x18, 0x2d];

const WF_CLICK_BODY_OFF: usize = 0x96F8EA;
const WF_CLICK_BODY_EXPECT_HEX: &str = "c7e905132549254b79629b683a739847";
const WF_CLICK_BODY_NEW_HEX: &str = "b96000bf00bf254b00bf5b6800bf";

const WF_CLICK_LIT_OFF: usize = 0x96F97C;
const WF_CLICK_LIT_EXPECT: &[u8] = &[0x20, 0x7d, 0x90, 0x61];
const WF_CLICK_LIT_NEW: &[u8] = &[0x38, 0x00, 0x16, 0x00];

const HR_BG_KEYHOOK_OFF: usize = 0x58EF5A;
const HR_BG_KEYHOOK_EXPECT: &[u8] = &[0x78, 0xd1, 0x2b, 0x68];
const HR_BG_KEYHOOK_NEW: &[u8] = &[0x00, 0xbf];

const HR_BG_DESTROY_OFF: usize = 0x4944D4;
const HR_BG_DESTROY_EXPECT_HEX: &str = concat!(
    "01f016f901f042f900f0baff0c490d4b0c600d480d4a0e490e4d0f4e1c600460",
    "0e4b14600c6006200d4a0e4934602c60b2f730f00c4b1c70f8bd00bf"
);
const HR_BG_DESTROY_NEW_HEX: &str = concat!(
    "0f4b1c600f4b1c600f4b1c600f4b1c600f4b1c600f4b1c600f4b1c60f8bd00bf",
    "00bf00bf08b501f003f901f02ff900f0a7ff00220c4b1a7008bd00bf"
);

const HR_BG_QUIT_BNE_OFF: usize = 0x494AB8;
const HR_BG_QUIT_BNE_EXPECT: &[u8] = &[0x0a, 0xd1, 0x2c, 0x22];
const HR_BG_QUIT_BNE_NEW: &[u8] = &[0x0c, 0xd1];

const HR_BG_QUIT_TAIL_OFF: usize = 0x494AD0;
const HR_BG_QUIT_TAIL_EXPECT: &[u8] = &[0x30, 0x37, 0xbd, 0x46, 0x80, 0xbd, 0x00, 0xbf];
const HR_BG_QUIT_TAIL_NEW: &[u8] = &[0xff, 0xf7, 0x12, 0xfd, 0x0c, 0xb0, 0x80, 0xbd];

const WF_RIDE_BODY_OFF: usize = 0x96F8D6;
const WF_RIDE_BODY_EXPECT_HEX: &str =
    "3d1d2c2200212846c5f693dd09222549264b2846c7e905132549254b79629b683a739847d5e7";
const WF_RIDE_BODY_NEW_HEX: &str =
    "25f721f525f7f3f5274b01221a70062081f791f53d1ddce700bf00bf00bf00bf00bf00bf00bf";
const WF_RIDE_LIT_NEW: &[u8] = &[0xe0, 0xd5, 0xb8, 0x61];

const UI_INDEV_PARAMS_OFF: usize = 0x44A49C;
const UI_INDEV_PARAMS_EXPECT: &[u8] = &[0x0a, 0x0a, 0x03, 0x32, 0x90, 0x01, 0x64, 0x00];
const UI_INDEV_PARAMS_NEW: &[u8] = &[0x06, 0x07, 0x03, 0x28, 0x2c, 0x01, 0x50, 0x00];

const UI_INDEV_POLL_OFF: usize = 0x44A45A;
const UI_INDEV_POLL_EXPECT: &[u8] = &[0x10, 0x21]; // movs r1, #16
const UI_INDEV_POLL_NEW: &[u8] = &[0x08, 0x21];    // movs r1, #8

const FT_CACHE_OFF: usize = 0x49B332;
const FT_CACHE_EXPECT: &[u8] = &[0x40, 0x22, 0x10, 0x21]; // 64KB, 16 sizes
const FT_CACHE_NEW: &[u8] = &[0xff, 0x22, 0x20, 0x21];    // 255KB, 32 sizes

const TILEVIEW_OPA_OFF: usize = 0x564920;
const TILEVIEW_OPA_EXPECT: &[u8] = &[0xb0, 0xb5, 0x84, 0xb0];
const TILEVIEW_OPA_NEW: &[u8] = &[0x70, 0x47, 0x00, 0xbf]; // bx lr; nop

const RCS_POWER_LOG_OFF: usize = 0x112EF9E;
const RCS_POWER_LOG_EXPECT: &[u8] = b"power_log &";
const RCS_POWER_LOG_NEW: &[u8] = b"#power_log ";

const RCS_RIL_TRACE_OFF: usize = 0x112EB61;
const RCS_RIL_TRACE_EXPECT: &[u8] = b"set OFONO_RIL_TRACE 1";
const RCS_RIL_TRACE_NEW: &[u8] = b"set OFONO_RIL_TRACE 0";

// Disable offline_log (`log_service`) in embedded NSHInitVol /etc/init.d/rc.sysinit (VA 0x616EE5E3).
// Stock log_service calls fsync() on /data/log/last.log on every /dev/kmsg poll wakeup and spawns
// `gzip -f -1` every 5 MB, amplifying Flash write & AP wakeup drain.
const RCS_OFFLINE_LOG_OFF: usize = 0x112E5E3;
const RCS_OFFLINE_LOG_EXPECT: &[u8] = b"offline_log start &";
const RCS_OFFLINE_LOG_NEW: &[u8] = b"#offline_log start ";

// Silence dvfs_cpufreq_notifier per-transition syslog() call (`bl 0x60606568` at VA 0x60F6374A).
// Followed immediately by `movs r0, #0; adds r7, #4; mov sp, r7; pop {r4, r7, pc}`, so two 16-bit
// Thumb NOPs cleanly drop the kmsg spam on every CPU frequency transition.
const DVFS_LOG_BL_OFF: usize = 0x9A374A;
const DVFS_LOG_BL_EXPECT: &[u8] = &[0xa2, 0xf6, 0x0d, 0xdf]; // bl #0x60606568 (syslog)
const DVFS_LOG_BL_NEW: &[u8] = &[0x00, 0xbf, 0x00, 0xbf];    // nop; nop

const RET0_STUB: &[u8] = &[0x00, 0x20, 0x70, 0x47]; // movs r0, #0; bx lr
const RET1_STUB: &[u8] = &[0x01, 0x20, 0x70, 0x47]; // movs r0, #1; bx lr
const TELEMETRY_STUBS: &[(usize, &[u8], &[u8], &str)] = &[
    (0x3C4A98, &[0xf0, 0xb5, 0x83, 0xb0], RET0_STUB, "event_track_active_start"),
    (0x3C4B34, &[0x2d, 0xe9, 0xf0, 0x4f], RET0_STUB, "event_track_active_stop"),
    (0x3C4CEC, &[0xf0, 0xb5, 0x83, 0xb0], RET1_STUB, "event_track_app_event_start"),
    (0x3C4D88, &[0x2d, 0xe9, 0xf0, 0x4f], RET1_STUB, "event_track_app_event_stop"),
    (0x3C4F88, &[0xf0, 0xb5, 0x83, 0xb0], RET0_STUB, "event_track_app_event_abort"),
    (0x3C5198, &[0x2d, 0xe9, 0xf8, 0x4f], RET0_STUB, "event_track_scroll_show_create"),
    (0x3C52A8, &[0x00, 0x28, 0x36, 0xd0], RET0_STUB, "event_track_scroll_show_destroy"),
    (0x8F7050, &[0xf8, 0xb5, 0x06, 0x20], RET0_STUB, "log_uploader_log_upload"),
    (0x8F70CC, &[0xb0, 0xb5, 0x05, 0x46], RET0_STUB, "log_uploader_init"),
];

const IOS_QA_STATE_OFF: usize = 0x48ABB0;
const IOS_QA_STATE_EXPECT: &[u8] = &[0x2e, 0xd1];
const IOS_QA_STATE_NEW: &[u8] = &[0x2e, 0xe0];

const IOS_QA_REG_OFF: usize = 0x48AC9C;
const IOS_QA_REG_EXPECT: &[u8] = &[0x1f, 0xd1];
const IOS_QA_REG_NEW: &[u8] = &[0x1f, 0xe0];

const IOS_QA_BOOT_OFF: usize = 0x48AFE0;
const IOS_QA_BOOT_EXPECT: &[u8] = &[0x18, 0xd1];
const IOS_QA_BOOT_NEW: &[u8] = &[0x18, 0xe0];

const QAPP_STOP_TIMER_OFF: usize = 0x7AAD18;
const QAPP_STOP_TIMER_EXPECT: &[u8] = &[0x2d, 0xe9, 0xf0, 0x43, 0x85, 0xb0];
const QAPP_STOP_TIMER_NEW: &[u8] = &[0x01, 0x20, 0x01, 0x21, 0x70, 0x47];

const RCS_ONETRACK_OFF: usize = 0x112EFAA;
const RCS_ONETRACK_EXPECT: &[u8] = b"onetrack &\nif [ -d /data/running ]";
const RCS_ONETRACK_NEW: &[u8] = b"#onetrack ";

const RCS_MODEM_OFF: usize = 0x112EAD6;
const RCS_MODEM_EXPECT: &[u8] =
    b"set run_modemservice `getprop persist.autorun.modemservice`";
const RCS_MODEM_NEW: &[u8] =
    b"set run_modemservice 0 #                                   ";

const RCS_BOOT_HOOK_OFF: usize = 0x112EF78;
const RCS_BOOT_HOOK_EXPECT: &[u8] = concat!(
    "healthd &\n",
    "chargerd &\n",
    "charger_manage &\n",
    "power_log &\n",
    "onetrack &\n",
    "if [ -d /data/running ]; then\n",
    "rm -r /data/running\n",
    "fi\n",
    "miwear_algo_service &\n",
    "echo \"rc init stop...\"\n"
)
.as_bytes();
const RCS_BOOT_HOOK_NEW: &[u8] = concat!(
    "healthd &\n",
    "chargerd &\n",
    "charger_manage &\n",
    "power_log &\n",
    "rm -r /data/running\n",
    "miwear_algo_service &\n",
    "sh /data/quickapp/files/com.dbg.o65m/boot.sh &\n",
    "#                  \n"
)
.as_bytes();
const RCS_UI_BOOST_ONLY_NEW: &[u8] = concat!(
    "healthd &\n",
    "chargerd &\n",
    "charger_manage &\n",
    "power_log &\n",
    "rm -r /data/running\n",
    "miwear_algo_service &\n",
    "sh /quickapp/u.sh &\n",
    "#                                             \n"
)
.as_bytes();
const RCS_UI_BOOST_AND_BOOT_HOOK_NEW: &[u8] = concat!(
    "healthd &\n",
    "chargerd &\n",
    "charger_manage &\n",
    "power_log &\n",
    "rm -r /data/running\n",
    "miwear_algo_service &\n",
    "sh /quickapp/u.sh &\n",
    "sh /data/quickapp/files/com.dbg.o65m/boot.sh &\n"
)
.as_bytes();

const CANOPUS_MPU_R1_RBAR_OFF: usize = 0x60F5_E30C - BASE_ADDR;
const CANOPUS_MPU_R1_RBAR_EXPECT: &[u8] = &[0x43, 0xf0, 0x03, 0x03];
const CANOPUS_MPU_R1_RBAR_NEW: &[u8] = &[0x43, 0xf0, 0x02, 0x03];

const CANOPUS_MPU_R1_RLAR_OFF: usize = 0x60F5_E430 - BASE_ADDR;
const CANOPUS_MPU_R1_RLAR_EXPECT: &[u8] = &[0xf9, 0x3f, 0xd7, 0x63];
const CANOPUS_MPU_R1_RLAR_NEW: &[u8] = &[0xe9, 0x3f, 0xd7, 0x63];

const GNSS_ALT_LOCK_OFF: usize = 0x60D6_9AE0 - BASE_ADDR;
const GNSS_ALT_LOCK_EXPECT: &[u8] = &[0x69, 0xd5, 0x95, 0xed, 0x06, 0x0a];
const GNSS_ALT_LOCK_NEW: &[u8] = &[0x00, 0xbf];

// sensor_gps_topic_cb @ 0x60D699A0: relax isnormal() (< FLT_MIN) checks on altitude, speed,
// haccuracy, and vaccuracy while keeping latitude/longitude < FLT_MIN and all NaN/Inf (bhi) checks.
const GNSS_ALT_ZERO_OFF: usize = 0x60D6_99E2 - BASE_ADDR;
const GNSS_ALT_ZERO_EXPECT: &[u8] = &[0xc0, 0xf2, 0xc4, 0x80];
const GNSS_ALT_ZERO_NEW: &[u8] = &[0x00, 0xbf, 0x00, 0xbf];

const GNSS_SPD_ZERO_OFF: usize = 0x60D6_9A56 - BASE_ADDR;
const GNSS_SPD_ZERO_EXPECT: &[u8] = &[0xc0, 0xf2, 0x8a, 0x80];
const GNSS_SPD_ZERO_NEW: &[u8] = &[0x00, 0xbf, 0x00, 0xbf];

const GNSS_HACC_ZERO_OFF: usize = 0x60D6_9A78 - BASE_ADDR;
const GNSS_HACC_ZERO_EXPECT: &[u8] = &[0x79, 0xdb];
const GNSS_HACC_ZERO_NEW: &[u8] = &[0x00, 0xbf];

const GNSS_VACC_ZERO_OFF: usize = 0x60D6_9A94 - BASE_ADDR;
const GNSS_VACC_ZERO_EXPECT: &[u8] = &[0x6b, 0xdb];
const GNSS_VACC_ZERO_NEW: &[u8] = &[0x00, 0xbf];

const GNSS_EPO_FALLBACK_OFF: usize = 0x0001_D402 - SENSOR_BASE_ADDR;
const GNSS_EPO_FALLBACK_EXPECT: &[u8] = &[0x22, 0xd8, 0x4f, 0xf4, 0x7c, 0x63];
const GNSS_EPO_FALLBACK_NEW: &[u8] = &[0x4e, 0xd8];

const GNSS_EPO_FDLEAK_OFF: usize = 0x0001_D422 - SENSOR_BASE_ADDR;
const GNSS_EPO_FDLEAK_EXPECT: &[u8] = &[0xdf, 0x23, 0xcc, 0xe7];
const GNSS_EPO_FDLEAK_NEW: &[u8] = &[0x0d, 0xe0];

const WAMR_INIT_WRAP_OFF: usize = 0x607D_1898 - BASE_ADDR;
const WAMR_INIT_WRAP_EXPECT: &[u8] = &[0x80, 0xb5, 0x00, 0xaf];
const WAMR_INIT_WRAP_NEW: &[u8] = &[0x10, 0xf0, 0x5c, 0xbf];

const WAMR_DESTROY_OFF: usize = 0x607E_2750 - BASE_ADDR;
const WAMR_DESTROY_EXPECT_HEX: &str =
    "80b5094b00af1868e5f720fb0748eef7a5f901f021ffeef7a9fcfef7";
const WAMR_DESTROY_NEW_HEX: &str = concat!(
    "704700bf",
    "044b1b7813b101207047",
    "00bf",
    "80b500af",
    "eff79ab8",
    "f4e8b761"
);

#[derive(Debug, Clone, Default, PartialEq, Eq, Hash)]
pub struct ApPatchOptions {
    pub quickapp_limit: bool,
    pub watchface_limit: bool,
    pub space_limit: bool,
    pub hr_broadcast_top: bool,
    pub hr_broadcast_direct: bool,
    pub ppg_via_humidity: bool,
    pub qapp_bg_keepalive: bool,
    pub wf_compass_hr_broadcast: bool,
    pub hr_broadcast_bg: bool,
    pub wf_compass_ride_hr: bool,
    pub ui_snappy: bool,
    pub ui_poll_8ms: bool,
    pub ft_cache_255k: bool,
    pub disable_tileview_opa: bool,
    pub ios_quickapp_keep: bool,
    pub qapp_bg_timers: bool,
    pub disable_onetrack: bool,
    pub disable_telemetry: bool,
    pub disable_power_log: bool,
    pub disable_ril_trace: bool,
    pub disable_offline_log: bool,
    pub silence_dvfs_log: bool,
    pub disable_modem: bool,
    pub enable_boot_hook: bool,
    pub enable_ui_boost: bool,
    pub enable_canopus: bool,
    pub fix_gnss_altitude: bool,
    pub fix_gnss_epo: bool,
    pub fix_wamr_multi_instance: bool,
}

impl ApPatchOptions {
    pub fn preset_all() -> Self {
        Self {
            quickapp_limit: true,
            watchface_limit: true,
            space_limit: false,
            hr_broadcast_top: false,
            hr_broadcast_direct: true,
            ppg_via_humidity: true,
            qapp_bg_keepalive: false,
            wf_compass_hr_broadcast: false,
            hr_broadcast_bg: false,
            wf_compass_ride_hr: true,
            ui_snappy: true,
            ui_poll_8ms: false,
            ft_cache_255k: false,
            disable_tileview_opa: false,
            ios_quickapp_keep: true,
            qapp_bg_timers: false,
            disable_onetrack: true,
            disable_telemetry: false,
            disable_power_log: false,
            disable_ril_trace: false,
            disable_offline_log: false,
            silence_dvfs_log: false,
            disable_modem: false,
            enable_boot_hook: false,
            enable_ui_boost: true,
            enable_canopus: false,
            fix_gnss_altitude: false,
            fix_gnss_epo: false,
            fix_wamr_multi_instance: true,
        }
    }

    pub fn disable_hr_broadcast(&mut self) {
        self.hr_broadcast_top = false;
        self.hr_broadcast_direct = false;
        self.hr_broadcast_bg = false;
        self.wf_compass_ride_hr = false;
        self.wf_compass_hr_broadcast = false;
    }

    pub fn needs_ap(&self) -> bool {
        self.quickapp_limit
            || self.watchface_limit
            || self.space_limit
            || self.hr_broadcast_top
            || self.hr_broadcast_direct
            || self.ppg_via_humidity
            || self.qapp_bg_keepalive
            || self.wf_compass_hr_broadcast
            || self.hr_broadcast_bg
            || self.wf_compass_ride_hr
            || self.ui_snappy
            || self.ui_poll_8ms
            || self.ft_cache_255k
            || self.disable_tileview_opa
            || self.ios_quickapp_keep
            || self.qapp_bg_timers
            || self.disable_onetrack
            || self.disable_telemetry
            || self.disable_power_log
            || self.disable_ril_trace
            || self.disable_offline_log
            || self.silence_dvfs_log
            || self.disable_modem
            || self.enable_boot_hook
            || self.enable_ui_boost
            || self.enable_canopus
            || self.fix_gnss_altitude
            || self.fix_wamr_multi_instance
    }

    pub fn needs_sensor(&self) -> bool {
        self.fix_gnss_epo
    }

    pub fn any_selected(&self) -> bool {
        self.needs_ap() || self.needs_sensor()
    }
}

pub fn sha256_hex(data: &[u8]) -> String {
    let mut h = Sha256::new();
    h.update(data);
    hex::encode(h.finalize())
}

fn hex_spaced(bytes: &[u8]) -> String {
    bytes
        .iter()
        .map(|b| format!("{:02x}", b))
        .collect::<Vec<_>>()
        .join(" ")
}

fn patch_bytes(
    buf: &mut [u8],
    off: usize,
    expected: &[u8],
    repl: &[u8],
    label: &str,
    base_addr: usize,
) -> Result<String> {
    let end = off
        .checked_add(expected.len())
        .ok_or_else(|| anyhow!("[{label}] offset overflow"))?;
    if end > buf.len() || off + repl.len() > buf.len() {
        bail!("[{label}] offset 0x{off:x} out of bounds for len {}", buf.len());
    }
    let actual = &buf[off..end];
    if actual != expected {
        bail!(
            "[{label}] Byte mismatch at 0x{off:x} (VA 0x{:08x}): expected {}, got {}",
            base_addr + off,
            hex_spaced(expected),
            hex_spaced(actual)
        );
    }
    buf[off..off + repl.len()].copy_from_slice(repl);
    Ok(format!(
        "  - {label}: off=0x{off:x} (VA 0x{:08x}) {} -> {}",
        base_addr + off,
        hex_spaced(&expected[..repl.len()]),
        hex_spaced(repl)
    ))
}

pub fn verify_stock_ap(ap_bytes: &[u8]) -> Result<()> {
    if ap_bytes.len() != EXPECTED_AP_SIZE {
        bail!(
            "Unexpected vela_ap.bin size: {} (expected {EXPECTED_AP_SIZE})",
            ap_bytes.len()
        );
    }
    let sha = sha256_hex(ap_bytes);
    if sha != EXPECTED_AP_SHA256 {
        bail!(
            "Unexpected vela_ap.bin SHA-256:\n  got:      {sha}\n  expected: {EXPECTED_AP_SHA256}"
        );
    }
    Ok(())
}

pub fn verify_stock_sensor(sensor_bytes: &[u8]) -> Result<()> {
    if sensor_bytes.len() != EXPECTED_SENSOR_SIZE {
        bail!(
            "Unexpected vela_sensor.bin size: {} (expected {EXPECTED_SENSOR_SIZE})",
            sensor_bytes.len()
        );
    }
    let sha = sha256_hex(sensor_bytes);
    if sha != EXPECTED_SENSOR_SHA256 {
        bail!(
            "Unexpected vela_sensor.bin SHA256: {sha} (expected {EXPECTED_SENSOR_SHA256})"
        );
    }
    Ok(())
}

pub fn apply_ap_patches(ap_bytes: &[u8], opts: &ApPatchOptions) -> Result<(Vec<u8>, Vec<String>)> {
    verify_stock_ap(ap_bytes)?;
    apply_ap_patches_unchecked(ap_bytes, opts)
}

/// Apply patches assuming `ap_bytes` has already passed `verify_stock_ap` (used by parallel `build-all`).
pub fn apply_ap_patches_unchecked(
    ap_bytes: &[u8],
    opts: &ApPatchOptions,
) -> Result<(Vec<u8>, Vec<String>)> {
    let mut buf = ap_bytes.to_vec();
    let mut notes = Vec::new();

    if opts.quickapp_limit {
        notes.push(patch_bytes(
            &mut buf,
            QA_LIMIT_OFF,
            QA_LIMIT_EXPECT,
            QA_LIMIT_NEW,
            "QuickApp install limit (20 -> 256)",
            BASE_ADDR,
        )?);
    }

    if opts.watchface_limit {
        notes.push(patch_bytes(
            &mut buf,
            WF_LIMIT_OFF,
            WF_LIMIT_EXPECT,
            WF_LIMIT_NEW,
            "Market watchface install limit (20 -> 256)",
            BASE_ADDR,
        )?);
    }

    if opts.space_limit {
        notes.push(patch_bytes(
            &mut buf,
            QA_SPACE_OFF,
            SPACE_EXPECT,
            SPACE_NEW,
            "QuickApp free-space reserve (350 MB -> 32 MB)",
            BASE_ADDR,
        )?);
        notes.push(patch_bytes(
            &mut buf,
            WF_SPACE_OFF,
            SPACE_EXPECT,
            SPACE_NEW,
            "Watchface free-space reserve (350 MB -> 32 MB)",
            BASE_ADDR,
        )?);
    }

    // IMPORTANT: Apply hr-broadcast-top BEFORE hr-broadcast-direct
    let mut hr_entry_off = MENU_TABLE_OFF + 6 * MENU_ENTRY_SIZE;
    let menu_e0_expect = hex::decode(MENU_ENTRY_0_EXPECT)?;
    let menu_e6_expect = hex::decode(MENU_ENTRY_6_EXPECT)?;

    if opts.hr_broadcast_top {
        let e0_off = MENU_TABLE_OFF;
        let e6_off = MENU_TABLE_OFF + 6 * MENU_ENTRY_SIZE;
        let e0 = buf[e0_off..e0_off + MENU_ENTRY_SIZE].to_vec();
        let e6 = buf[e6_off..e6_off + MENU_ENTRY_SIZE].to_vec();
        if e0 != menu_e0_expect {
            bail!(
                "[hr-broadcast-top] Entry[0] mismatch at 0x{e0_off:x}: {}",
                hex::encode(&e0)
            );
        }
        if e6 != menu_e6_expect {
            bail!(
                "[hr-broadcast-top] Entry[6] mismatch at 0x{e6_off:x}: {}",
                hex::encode(&e6)
            );
        }
        let span_end = e6_off + MENU_ENTRY_SIZE;
        let shifted = buf[e0_off..e6_off].to_vec();
        buf[e0_off..e0_off + MENU_ENTRY_SIZE].copy_from_slice(&e6);
        buf[e0_off + MENU_ENTRY_SIZE..span_end].copy_from_slice(&shifted);
        hr_entry_off = e0_off;
        notes.push(format!(
            "  - Settings menu reorder (hr_broadcast moved from [6] -> [0]): off=0x{e0_off:x}..0x{span_end:x} (196 bytes rotated)"
        ));
    }

    if opts.hr_broadcast_direct {
        let actual_entry = &buf[hr_entry_off..hr_entry_off + MENU_ENTRY_SIZE];
        if actual_entry != menu_e6_expect.as_slice() {
            bail!(
                "[hr-broadcast-direct] HR entry mismatch at 0x{hr_entry_off:x}: {}",
                hex::encode(actual_entry)
            );
        }
        let subid_off = hr_entry_off + 0x0C;
        notes.push(patch_bytes(
            &mut buf,
            subid_off,
            &[0x37, 0x00, 0x00, 0x00],
            &[0x38, 0x00, 0x00, 0x00],
            "HR broadcast skip confirm popup (0x00160037 -> 0x00160038)",
            BASE_ADDR,
        )?);
    }

    if opts.ppg_via_humidity {
        notes.push(patch_bytes(
            &mut buf,
            PPG_TABLE_SLOT_OFF,
            PPG_TABLE_SLOT_ORIG,
            PPG_TABLE_SLOT_NEW,
            "jse_sensor Humidity slot -> ORB_ID(sensor_ppgd)",
            BASE_ADDR,
        )?);
        let lit = &buf[HUMI_CB_LIT_OFF..HUMI_CB_LIT_OFF + HUMI_CB_LIT_EXPECT.len()];
        if lit != HUMI_CB_LIT_EXPECT {
            bail!(
                "[ppg-via-humidity] JS_UNDEFINED literal mismatch at 0x{HUMI_CB_LIT_OFF:x}: {}",
                hex::encode(lit)
            );
        }
        notes.push(patch_bytes(
            &mut buf,
            HUMI_CB_OFF,
            &hex::decode(HUMI_CB_ORIG_HEX)?,
            &hex::decode(HUMI_CB_NEW_HEX)?,
            "sensor_humi_cb -> 24B FIFO batch loop uint32_t ppg[0] passthrough",
            BASE_ADDR,
        )?);
        notes.push(patch_bytes(
            &mut buf,
            PPG_DEFAULT_INTERVAL_OFF,
            &hex::decode(PPG_DEFAULT_INTERVAL_EXPECT_HEX)?,
            &hex::decode(PPG_DEFAULT_INTERVAL_NEW_HEX)?,
            "jse_sensor subscribeHumidity -> force 40ms (25Hz, batch=0) interval",
            BASE_ADDR,
        )?);
        notes.push(patch_bytes(
            &mut buf,
            PPG_FIRST_SUB_BR_OFF,
            PPG_FIRST_SUB_BR_EXPECT,
            PPG_FIRST_SUB_BR_NEW,
            "jse_sensor 1st subscribe missing-interval -> route via 40ms PPG check",
            BASE_ADDR,
        )?);
    }

    if opts.qapp_bg_keepalive {
        notes.push(patch_bytes(
            &mut buf,
            QAPP_BG_TIMEOUT_OFF,
            QAPP_BG_TIMEOUT_EXPECT,
            QAPP_BG_TIMEOUT_NEW,
            "proxyquickapp music_timeout_cb -> bx lr (disable 60s background kill)",
            BASE_ADDR,
        )?);
    }

    if opts.hr_broadcast_bg {
        notes.push(patch_bytes(
            &mut buf,
            HR_BG_KEYHOOK_OFF,
            HR_BG_KEYHOOK_EXPECT,
            HR_BG_KEYHOOK_NEW,
            "hook_on_keyevent -> unblock crown/home key during HR broadcast",
            BASE_ADDR,
        )?);
        notes.push(patch_bytes(
            &mut buf,
            HR_BG_DESTROY_OFF,
            &hex::decode(HR_BG_DESTROY_EXPECT_HEX)?,
            &hex::decode(HR_BG_DESTROY_NEW_HEX)?,
            "hr_boardcasting on_destroy -> keep BLE HRS alive in BG + embed hr_broadcast_stop()",
            BASE_ADDR,
        )?);
        notes.push(patch_bytes(
            &mut buf,
            HR_BG_QUIT_BNE_OFF,
            HR_BG_QUIT_BNE_EXPECT,
            HR_BG_QUIT_BNE_NEW,
            "hr_quit.settings callback -> adjust non-click branch target",
            BASE_ADDR,
        )?);
        notes.push(patch_bytes(
            &mut buf,
            HR_BG_QUIT_TAIL_OFF,
            HR_BG_QUIT_TAIL_EXPECT,
            HR_BG_QUIT_TAIL_NEW,
            "hr_quit.settings Quit button -> call hr_broadcast_stop() before exit",
            BASE_ADDR,
        )?);
    }

    if opts.wf_compass_ride_hr {
        notes.push(patch_bytes(
            &mut buf,
            WF_CLICK_CMP_OFF,
            WF_CLICK_CMP_EXPECT,
            WF_CLICK_CMP_NEW,
            "Watchface image_click_cb cmp app_id 0x42 -> 0x18 (Compass widget)",
            BASE_ADDR,
        )?);
        notes.push(patch_bytes(
            &mut buf,
            WF_RIDE_BODY_OFF,
            &hex::decode(WF_RIDE_BODY_EXPECT_HEX)?,
            &hex::decode(WF_RIDE_BODY_NEW_HEX)?,
            "Watchface Compass tap -> start HR broadcast (0x180D) + launch Outdoor Cycling (sport_id=6)",
            BASE_ADDR,
        )?);
        notes.push(patch_bytes(
            &mut buf,
            WF_CLICK_LIT_OFF,
            WF_CLICK_LIT_EXPECT,
            WF_RIDE_LIT_NEW,
            "Watchface image_click_cb literal -> 0x61B8D5E0 (g_hr_broadcast_running)",
            BASE_ADDR,
        )?);
    } else if opts.wf_compass_hr_broadcast {
        notes.push(patch_bytes(
            &mut buf,
            WF_CLICK_CMP_OFF,
            WF_CLICK_CMP_EXPECT,
            WF_CLICK_CMP_NEW,
            "Watchface image_click_cb cmp app_id 0x42 -> 0x18 (Compass widget)",
            BASE_ADDR,
        )?);
        notes.push(patch_bytes(
            &mut buf,
            WF_CLICK_BODY_OFF,
            &hex::decode(WF_CLICK_BODY_EXPECT_HEX)?,
            &hex::decode(WF_CLICK_BODY_NEW_HEX)?,
            "Watchface image_click_cb -> open_page(msg) with msg+4",
            BASE_ADDR,
        )?);
        notes.push(patch_bytes(
            &mut buf,
            WF_CLICK_LIT_OFF,
            WF_CLICK_LIT_EXPECT,
            WF_CLICK_LIT_NEW,
            "Watchface image_click_cb literal -> 0x00160038 (hr.boardcast)",
            BASE_ADDR,
        )?);
    }

    if opts.ui_snappy {
        notes.push(patch_bytes(
            &mut buf,
            UI_INDEV_PARAMS_OFF,
            UI_INDEV_PARAMS_EXPECT,
            UI_INDEV_PARAMS_NEW,
            "LVGL indev responsiveness (scroll 6px/throw 7/gesture 40px/longpress 300ms)",
            BASE_ADDR,
        )?);
    }

    if opts.ui_poll_8ms {
        notes.push(patch_bytes(
            &mut buf,
            UI_INDEV_POLL_OFF,
            UI_INDEV_POLL_EXPECT,
            UI_INDEV_POLL_NEW,
            "LVGL indev poll period 16ms -> 8ms (125Hz touch sampling)",
            BASE_ADDR,
        )?);
    }

    if opts.ft_cache_255k {
        notes.push(patch_bytes(
            &mut buf,
            FT_CACHE_OFF,
            FT_CACHE_EXPECT,
            FT_CACHE_NEW,
            "FreeType glyph cache 64KB/16 sizes -> 255KB/32 sizes",
            BASE_ADDR,
        )?);
    }

    if opts.disable_tileview_opa {
        notes.push(patch_bytes(
            &mut buf,
            TILEVIEW_OPA_OFF,
            TILEVIEW_OPA_EXPECT,
            TILEVIEW_OPA_NEW,
            "Disable tileview_page_change_opa per-frame alpha redraw on swipe",
            BASE_ADDR,
        )?);
    }

    if opts.ios_quickapp_keep {
        notes.push(patch_bytes(
            &mut buf,
            IOS_QA_STATE_OFF,
            IOS_QA_STATE_EXPECT,
            IOS_QA_STATE_NEW,
            "proxyquickapp system_state_change_cb -> keep QuickApps on iOS",
            BASE_ADDR,
        )?);
        notes.push(patch_bytes(
            &mut buf,
            IOS_QA_REG_OFF,
            IOS_QA_REG_EXPECT,
            IOS_QA_REG_NEW,
            "proxyquickapp quickapp_register_app -> keep QuickApps on iOS",
            BASE_ADDR,
        )?);
        notes.push(patch_bytes(
            &mut buf,
            IOS_QA_BOOT_OFF,
            IOS_QA_BOOT_EXPECT,
            IOS_QA_BOOT_NEW,
            "proxyquickapp register_based_on_phone -> keep QuickApps on iOS",
            BASE_ADDR,
        )?);
    }

    if opts.qapp_bg_timers {
        notes.push(patch_bytes(
            &mut buf,
            QAPP_STOP_TIMER_OFF,
            QAPP_STOP_TIMER_EXPECT,
            QAPP_STOP_TIMER_NEW,
            "AIOTJS::__timer_run (stopTimer/resumeTimer) -> return JS_TRUE (keep timers alive in BG)",
            BASE_ADDR,
        )?);
    }

    if opts.enable_ui_boost && opts.enable_boot_hook {
        notes.push(patch_bytes(
            &mut buf,
            RCS_BOOT_HOOK_OFF,
            RCS_BOOT_HOOK_EXPECT,
            RCS_UI_BOOST_AND_BOOT_HOOK_NEW,
            "Install rcS UI-boost (/quickapp/u.sh) + boot hook (/data/.../boot.sh) & disable onetrack",
            BASE_ADDR,
        )?);
    } else if opts.enable_ui_boost {
        notes.push(patch_bytes(
            &mut buf,
            RCS_BOOT_HOOK_OFF,
            RCS_BOOT_HOOK_EXPECT,
            RCS_UI_BOOST_ONLY_NEW,
            "Install rcS UI-boost (/quickapp/u.sh) & disable onetrack",
            BASE_ADDR,
        )?);
    } else if opts.enable_boot_hook {
        notes.push(patch_bytes(
            &mut buf,
            RCS_BOOT_HOOK_OFF,
            RCS_BOOT_HOOK_EXPECT,
            RCS_BOOT_HOOK_NEW,
            "Install rcS boot hook (disables onetrack + runs /data/quickapp/files/com.dbg.o65m/boot.sh)",
            BASE_ADDR,
        )?);
    } else if opts.disable_onetrack {
        notes.push(patch_bytes(
            &mut buf,
            RCS_ONETRACK_OFF,
            RCS_ONETRACK_EXPECT,
            RCS_ONETRACK_NEW,
            "Disable onetrack telemetry daemon in rcS (`onetrack &` -> `#onetrack `)",
            BASE_ADDR,
        )?);
    }

    if opts.disable_power_log {
        notes.push(patch_bytes(
            &mut buf,
            RCS_POWER_LOG_OFF,
            RCS_POWER_LOG_EXPECT,
            RCS_POWER_LOG_NEW,
            "Disable power_log daemon in rcS (`power_log &` -> `#power_log `)",
            BASE_ADDR,
        )?);
    }

    if opts.disable_telemetry {
        for &(off, expect, stub, label) in TELEMETRY_STUBS {
            let ret_val = if stub == RET1_STUB { 1 } else { 0 };
            notes.push(patch_bytes(
                &mut buf,
                off,
                expect,
                stub,
                &format!("Disable telemetry {label} -> return {ret_val}"),
                BASE_ADDR,
            )?);
        }
    }

    if opts.disable_ril_trace {
        notes.push(patch_bytes(
            &mut buf,
            RCS_RIL_TRACE_OFF,
            RCS_RIL_TRACE_EXPECT,
            RCS_RIL_TRACE_NEW,
            "Disable OFONO_RIL_TRACE in rcS (`1` -> `0`)",
            BASE_ADDR,
        )?);
    }

    if opts.disable_offline_log {
        notes.push(patch_bytes(
            &mut buf,
            RCS_OFFLINE_LOG_OFF,
            RCS_OFFLINE_LOG_EXPECT,
            RCS_OFFLINE_LOG_NEW,
            "Disable offline_log / log_service in rc.sysinit (`offline_log start &` -> `#offline_log start `)",
            BASE_ADDR,
        )?);
    }

    if opts.silence_dvfs_log {
        notes.push(patch_bytes(
            &mut buf,
            DVFS_LOG_BL_OFF,
            DVFS_LOG_BL_EXPECT,
            DVFS_LOG_BL_NEW,
            "Silence dvfs_cpufreq_notifier syslog() call (nop; nop at VA 0x60F6374A)",
            BASE_ADDR,
        )?);
    }

    if opts.enable_canopus {
        notes.push(patch_bytes(
            &mut buf,
            CANOPUS_MPU_R1_RBAR_OFF,
            CANOPUS_MPU_R1_RBAR_EXPECT,
            CANOPUS_MPU_R1_RBAR_NEW,
            "xr_mpu_init Region 1 RBAR -> clear XN (0x61a5f8c3 -> 0x61a5f8c2)",
            BASE_ADDR,
        )?);
        notes.push(patch_bytes(
            &mut buf,
            CANOPUS_MPU_R1_RLAR_OFF,
            CANOPUS_MPU_R1_RLAR_EXPECT,
            CANOPUS_MPU_R1_RLAR_NEW,
            "xr_mpu_init Region 1 RLAR -> clear PXN (0x63d73ff9 -> 0x63d73fe9)",
            BASE_ADDR,
        )?);
    }

    if opts.disable_modem {
        notes.push(patch_bytes(
            &mut buf,
            RCS_MODEM_OFF,
            RCS_MODEM_EXPECT,
            RCS_MODEM_NEW,
            "Disable eSIM/modem service in rcS (force run_modemservice=0 -> miniap)",
            BASE_ADDR,
        )?);
    }

    if opts.fix_gnss_altitude {
        notes.push(patch_bytes(
            &mut buf,
            GNSS_ALT_ZERO_OFF,
            GNSS_ALT_ZERO_EXPECT,
            GNSS_ALT_ZERO_NEW,
            "sensor_gps_topic_cb: allow 0.0f altitude (nop blt.w #0x60d69b6e)",
            BASE_ADDR,
        )?);
        notes.push(patch_bytes(
            &mut buf,
            GNSS_SPD_ZERO_OFF,
            GNSS_SPD_ZERO_EXPECT,
            GNSS_SPD_ZERO_NEW,
            "sensor_gps_topic_cb: allow 0.0f speed (nop blt.w #0x60d69b6e)",
            BASE_ADDR,
        )?);
        notes.push(patch_bytes(
            &mut buf,
            GNSS_HACC_ZERO_OFF,
            GNSS_HACC_ZERO_EXPECT,
            GNSS_HACC_ZERO_NEW,
            "sensor_gps_topic_cb: allow 0.0f haccuracy when GST absent (nop blt #0x60d69b6e)",
            BASE_ADDR,
        )?);
        notes.push(patch_bytes(
            &mut buf,
            GNSS_VACC_ZERO_OFF,
            GNSS_VACC_ZERO_EXPECT,
            GNSS_VACC_ZERO_NEW,
            "sensor_gps_topic_cb: allow 0.0f vaccuracy when GST absent (nop blt #0x60d69b6e)",
            BASE_ADDR,
        )?);
        notes.push(patch_bytes(
            &mut buf,
            GNSS_ALT_LOCK_OFF,
            GNSS_ALT_LOCK_EXPECT,
            GNSS_ALT_LOCK_NEW,
            "sensor_gps_topic_cb: nop bpl #0x60d69bb6 so live GPS altitude refreshes [0x61a7c884]",
            BASE_ADDR,
        )?);
    }

    if opts.fix_wamr_multi_instance {
        notes.push(patch_bytes(
            &mut buf,
            WAMR_INIT_WRAP_OFF,
            WAMR_INIT_WRAP_EXPECT,
            WAMR_INIT_WRAP_NEW,
            "iwasm init wrapper @ 0x607d1898 -> b.w idempotent guard trampoline @ 0x607e2754",
            BASE_ADDR,
        )?);
        notes.push(patch_bytes(
            &mut buf,
            WAMR_DESTROY_OFF,
            &hex::decode(WAMR_DESTROY_EXPECT_HEX)?,
            &hex::decode(WAMR_DESTROY_NEW_HEX)?,
            "wasm_runtime_destroy @ 0x607e2750 -> bx lr + WAMR init guard (protects /etc/ofonod.aot)",
            BASE_ADDR,
        )?);
    }

    if buf.len() != EXPECTED_AP_SIZE {
        bail!("Patched vela_ap.bin size changed unexpectedly");
    }

    Ok((buf, notes))
}

pub fn apply_sensor_patches(
    sensor_bytes: &[u8],
    opts: &ApPatchOptions,
) -> Result<(Vec<u8>, Vec<String>)> {
    verify_stock_sensor(sensor_bytes)?;
    apply_sensor_patches_unchecked(sensor_bytes, opts)
}

pub fn apply_sensor_patches_unchecked(
    sensor_bytes: &[u8],
    opts: &ApPatchOptions,
) -> Result<(Vec<u8>, Vec<String>)> {
    let mut buf = sensor_bytes.to_vec();
    let mut notes = Vec::new();

    if opts.fix_gnss_epo {
        notes.push(patch_bytes(
            &mut buf,
            GNSS_EPO_FALLBACK_OFF,
            GNSS_EPO_FALLBACK_EXPECT,
            GNSS_EPO_FALLBACK_NEW,
            "gnss_epo_6h_aiding: skip redundant reopen of elpo_G&R.arh (bhi #0x1d44a -> bhi #0x1d4a2)",
            SENSOR_BASE_ADDR,
        )?);
        notes.push(patch_bytes(
            &mut buf,
            GNSS_EPO_FDLEAK_OFF,
            GNSS_EPO_FDLEAK_EXPECT,
            GNSS_EPO_FDLEAK_NEW,
            "gnss_epo_6h_aiding: close r4 on GPS lseek failure (b #0x1d440 -> fclose + error return)",
            SENSOR_BASE_ADDR,
        )?);
    }

    Ok((buf, notes))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rcs_tail_lengths_match_exact() {
        assert_eq!(RCS_BOOT_HOOK_NEW.len(), RCS_BOOT_HOOK_EXPECT.len());
        assert_eq!(RCS_UI_BOOST_ONLY_NEW.len(), RCS_BOOT_HOOK_EXPECT.len());
        assert_eq!(
            RCS_UI_BOOST_AND_BOOT_HOOK_NEW.len(),
            RCS_BOOT_HOOK_EXPECT.len()
        );
        assert_eq!(RCS_MODEM_NEW.len(), RCS_MODEM_EXPECT.len());
        assert_eq!(RCS_POWER_LOG_NEW.len(), RCS_POWER_LOG_EXPECT.len());
    }

    #[test]
    fn hex_constants_decode_cleanly() {
        assert_eq!(hex::decode(HUMI_CB_ORIG_HEX).unwrap().len(), 120);
        assert_eq!(hex::decode(HUMI_CB_NEW_HEX).unwrap().len(), 120);
        assert_eq!(hex::decode(HR_BG_DESTROY_EXPECT_HEX).unwrap().len(), 60);
        assert_eq!(hex::decode(HR_BG_DESTROY_NEW_HEX).unwrap().len(), 60);
        assert_eq!(hex::decode(WF_RIDE_BODY_EXPECT_HEX).unwrap().len(), 38);
        assert_eq!(hex::decode(WF_RIDE_BODY_NEW_HEX).unwrap().len(), 38);
        assert_eq!(hex::decode(WAMR_DESTROY_EXPECT_HEX).unwrap().len(), 28);
        assert_eq!(hex::decode(WAMR_DESTROY_NEW_HEX).unwrap().len(), 28);
    }
}
