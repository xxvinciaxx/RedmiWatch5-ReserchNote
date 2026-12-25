//! Exact N66 3.1.32 integration, isolated-runtime validation in progress.
//! EVID-ASTROLINK-N66-ABI-001 records every usable entry and incompatible shape.
//! Zero entries are unresolved contracts, not call targets.

use canopus_target_generated as fw;

pub const TARGET_ID: &str = "xiaomi-band-9-3.1.32";
/// Exact entry bytes for legacy advertising/scan, external queue and CoC owner.
pub const SIGNATURES: &[(usize, [u8; 12])] = &[
    (
        0x0c3d8614,
        [
            0x2d, 0xe9, 0xf0, 0x47, 0x90, 0xb0, 0x06, 0x46, 0x0c, 0x46, 0x02, 0xaf,
        ],
    ),
    (
        0x0c3d7598,
        [
            0x2d, 0xe9, 0xf0, 0x47, 0x8c, 0xb0, 0x05, 0x46, 0x04, 0xaf, 0x07, 0x20,
        ],
    ),
    (
        0x0c3ae8e4,
        [
            0x2d, 0xe9, 0xf0, 0x4f, 0x83, 0xb0, 0xdf, 0xf8, 0xc4, 0xa0, 0x81, 0x46,
        ],
    ),
    (
        0x0c3b219c,
        [
            0x2d, 0xe9, 0xf0, 0x47, 0x82, 0xb0, 0x16, 0x7a, 0x14, 0x46, 0x06, 0xf0,
        ],
    ),
];
pub const SUPPORTED: bool = true;
pub const CURRENT_TASK: usize = 0x2007da18;
/// EVID-N66-FILE-CAPTURE-002: scheduler-locked task identity walker.
pub const F_NXSCHED_FOREACH: usize = 0x0c13bdd4;
pub const LEGACY_APPLICATION_DESTROY_SLOT: usize = 19;
pub const D_BT_SERVICE_LOOP: usize = 0x200ac608;
pub const D_GAP_READY_FLAGS: usize = 0x200ac470;

crate::abi_legacy_btm_shims!(fw);
