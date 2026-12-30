#![no_std]
#[path = "../../include/sly/sdk.rs"]
pub mod sly;

#[panic_handler]
fn panic(_: &core::panic::PanicInfo) -> ! { core::arch::wasm32::unreachable() }

#[unsafe(no_mangle)]
pub extern "C" fn sly_mod_init() -> i32 {
    match sly::version() {
        Ok(sly::ABI_VERSION) => sly::message("Rust guest online"),
        Ok(_) => -1,
        Err(error) => error,
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn sly_mod_update(_seconds: f32) {}

#[unsafe(no_mangle)]
pub extern "C" fn sly_mod_shutdown() { sly::message(""); }
