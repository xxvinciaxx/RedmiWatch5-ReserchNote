//! Feature registration through the Supervisor's QuickApp service on p67
//! `.043` (Canopus ADR-CAN-014). The Supervisor owns the ferry dispatch every
//! QuickApp starts through and registers this module's description into each
//! one after its stock init, so other modules can publish Features as well.
use super::*;
use canopus_abi::CanopusContext;

/// Publish the Feature to every QuickApp started after this succeeds.
/// QuickApps already running do not receive it.
///
/// # Safety
/// `ctx` must be the Supervisor context for this exact target, used from
/// serialized module activation. The adapter and this module's code/data must
/// remain live until reboot; the Supervisor accepts only a resident module.
pub unsafe fn install(ctx: *const CanopusContext, adapter: &'static Adapter) -> Result<(), i32> {
    if ctx.is_null() {
        return Err(-22);
    }
    if READY.load(Ordering::Acquire) {
        return Ok(());
    }
    let rc = fw!(
        abi::F_UV_MUTEX_INIT,
        unsafe extern "C" fn(*mut c_void) -> i32
    )(MUTEX.0.get().cast());
    if rc != 0 {
        return Err(rc);
    }
    (*STATE.0.get()).adapter = Some(adapter);
    // Lifecycle callbacks may run on a QuickApp JS task as soon as the next
    // QuickApp starts, so the state is ready before the description is public.
    READY.store(true, Ordering::Release);
    let description = (&DESCRIPTION as *const Description).cast::<c_void>();
    if let Err(error) = canopus_runtime::quickapp::register_feature(ctx, description) {
        READY.store(false, Ordering::Release);
        (*STATE.0.get()).adapter = None;
        return Err(error);
    }
    Ok(())
}
