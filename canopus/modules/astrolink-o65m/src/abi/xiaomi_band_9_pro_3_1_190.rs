//! Exact N67 (Xiaomi Smart Band 9 Pro) 3.1.190 integration.
//! EVID-ASTROLINK-N67-ABI-001 records every verified BTM/BTS GAP, LE CoC owner,
//! NuttX borrowed-file and QuickJS/Ferry host contract for vela_ap.bin.
//! Zero entries are unused contracts, not call targets.

use canopus_target_generated as fw;

pub const TARGET_ID: &str = "xiaomi-band-9-pro-3.1.190";
/// Exact entry bytes for legacy advertising/scan, external queue and CoC owner.
pub const SIGNATURES: &[(usize, [u8; 12])] = &[
    (
        0x0c3bf808,
        [
            0x2d, 0xe9, 0xf0, 0x47, 0x90, 0xb0, 0x06, 0x46, 0x0c, 0x46, 0x02, 0xaf,
        ],
    ),
    (
        0x0c3be5e8,
        [
            0x2d, 0xe9, 0xf0, 0x47, 0x8c, 0xb0, 0x05, 0x46, 0x04, 0xaf, 0x07, 0x20,
        ],
    ),
    (
        0x0c396b88,
        [
            0x2d, 0xe9, 0xf0, 0x4f, 0x83, 0xb0, 0xdf, 0xf8, 0xc4, 0xa0, 0x81, 0x46,
        ],
    ),
    (
        0x0c399a1c,
        [
            0x2d, 0xe9, 0xf0, 0x47, 0x82, 0xb0, 0x16, 0x7a, 0x14, 0x46, 0x06, 0xf0,
        ],
    ),
];
pub const SUPPORTED: bool = true;
pub const CURRENT_TASK: usize = fw::canopus_fw_current_task;
pub const F_NXSCHED_FOREACH: usize = fw::CANOPUS_FW_NXSCHED_FOREACH_CALLABLE;
pub const LEGACY_APPLICATION_DESTROY_SLOT: usize = 8;
pub const D_BT_SERVICE_LOOP: usize = fw::canopus_fw_bts_service_loop;
pub const D_GAP_READY_FLAGS: usize = fw::canopus_fw_bts_adapter_ready;

crate::abi_legacy_btm_shims!(fw);
