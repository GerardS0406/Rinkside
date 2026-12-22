// The delegate is called on the Cocoa main thread. Never wait there for a
// background job or for the state lock held by a Tauri command.
use crate::app::Shared;
use std::sync::OnceLock;

static STATE: OnceLock<Shared> = OnceLock::new();

extern "C" {
    fn rinkside_updates(automatic: bool, manual: bool);
}

pub fn initialize(app: Shared, automatic: bool) {
    if STATE.set(app).is_ok() {
        check(automatic, false);
    }
}

pub fn check(automatic: bool, manual: bool) {
    // The bridge copies two scalar values and dispatches onto the main queue.
    unsafe { rinkside_updates(automatic, manual) }
}

#[no_mangle]
extern "C" fn rinkside_update_idle() -> bool {
    STATE.get().and_then(|app| app.try_lock().ok())
        .is_some_and(|mut app| app.can_replace_bundle())
}
