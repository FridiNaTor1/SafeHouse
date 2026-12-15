// SlyForge guest ABI 0.1. All memory belongs to the calling guest.
#[link(wasm_import_module = "sly")]
unsafe extern "C" {
    fn sly_runtime_get_api_version(out_version: *mut u32) -> i32;
    fn sly_runtime_log(level: u32, text: *const u8, length: u32) -> i32;
    fn sly_entity_get_state(entity: u64, out_state: *mut EntityState) -> i32;
    fn sly_hud_set_message(text: *const u8, length: u32) -> i32;
    fn sly_world_get_current(out_world: *mut u64) -> i32;
    fn sly_player_get_entity(out_entity: *mut u64) -> i32;
    fn sly_entity_get_position(entity: u64, out_position: *mut Vec3) -> i32;
    fn sly_gadget_get_state(item: u32, out_state: *mut GadgetState) -> i32;
    fn sly_mod_command(opcode: u32, input: *const core::ffi::c_void, input_size: u32, output: *mut core::ffi::c_void, output_size: u32) -> i32;
    fn sly_camera_get_state(out_view: *mut CameraView) -> i32;
    fn sly_camera_acquire(out_lease: *mut u64) -> i32;
    fn sly_camera_set_view(lease: u64, view: *const CameraView) -> i32;
    fn sly_camera_set_fov(lease: u64, degrees: f32) -> i32;
    fn sly_camera_release(lease: u64) -> i32;
    fn sly_mod_call(provider: *const u8, size: u32, method: u32, value: i32, out: *mut i32) -> i32;
}

pub const ABI_VERSION: u32 = 1;
pub fn command(opcode: u32, input: &[u8], output: &mut [u8]) -> i32 {
    if input.len() > 1024 || output.len() > 1024 { return INVALID_ARGUMENT; }
    unsafe { sly_mod_command(opcode, input.as_ptr().cast(), input.len() as u32,
        output.as_mut_ptr().cast(), output.len() as u32) }
}
pub const OK: i32 = 0;
pub const UNSUPPORTED: i32 = -1;
pub const DENIED: i32 = -2;
pub const INVALID_ARGUMENT: i32 = -3;
pub const STALE_HANDLE: i32 = -4;
pub const NOT_READY: i32 = -5;
pub const LIMIT: i32 = -6;
pub const INTERNAL: i32 = -8;
pub const BUSY: i32 = -9;
pub const CONFLICT: i32 = -11;

#[repr(C)]
#[derive(Default, Copy, Clone)]
pub struct Vec3 { pub x: f32, pub y: f32, pub z: f32 }

pub const LOG_INFO: u32 = 0;
pub const LOG_WARNING: u32 = 1;
pub const LOG_ERROR: u32 = 2;
pub const ENTITY_CONTROLLED: u32 = 1;
pub const ENTITY_DRIVEN_VEHICLE: u32 = 2;
pub const ENTITY_HAS_VELOCITY: u32 = 4;

/// Snapshot of the controlled entity, in centimetres and centimetres per second.
#[repr(C)]
#[derive(Default, Copy, Clone)]
pub struct EntityState {
    pub oid: i32,
    pub cid: i32,
    pub flags: u32,
    pub position: Vec3,
    pub velocity: Vec3,
}

/// State of one original Sly 3 item. Slot masks use bits 0 to 2.
#[repr(C)]
#[derive(Default, Copy, Clone)]
pub struct GadgetState {
    /// Includes temporary mission loans.
    pub owned: u32,
    pub assigned_mask: u32,
    pub held_mask: u32,
    /// Accepted slot actions in this world. Passive items stay at zero.
    pub accepted_serial: u32,
}

#[repr(C)]
#[derive(Default, Copy, Clone)]
pub struct CameraView {
    pub position: Vec3,
    pub forward: Vec3,
    pub up: Vec3,
    pub fov_y: f32,
}

const _: () = {
    assert!(core::mem::size_of::<Vec3>() == 12);
    assert!(core::mem::size_of::<EntityState>() == 36);
    assert!(core::mem::offset_of!(EntityState, velocity) == 24);
    assert!(core::mem::size_of::<GadgetState>() == 16);
    assert!(core::mem::offset_of!(GadgetState, accepted_serial) == 12);
    assert!(core::mem::size_of::<CameraView>() == 40);
    assert!(core::mem::offset_of!(CameraView, fov_y) == 36);
};

fn output<T: Default>(read: impl FnOnce(*mut T) -> i32) -> Result<T, i32> {
    let mut value = T::default();
    match read(&mut value) {
        0 => Ok(value),
        error => Err(error),
    }
}

/// Up to four lines of 1..160 printable ASCII bytes per 60 host frames.
pub fn log(level: u32, text: &str) -> i32 {
    unsafe { sly_runtime_log(level, text.as_ptr(), text.len() as u32) }
}

pub fn entity_state(entity: u64) -> Result<EntityState, i32> {
    output(|out| unsafe { sly_entity_get_state(entity, out) })
}

pub fn player_entity() -> Result<u64, i32> {
    output(|out| unsafe { sly_player_get_entity(out) })
}

pub fn position(entity: u64) -> Result<Vec3, i32> {
    output(|out| unsafe { sly_entity_get_position(entity, out) })
}

/// Poll the regional item ID from Game samples. Requires gadget.read.
pub fn gadget_state(item: u32) -> Result<GadgetState, i32> {
    output(|out| unsafe { sly_gadget_get_state(item, out) })
}

pub fn call(provider: &str, method: u32, value: i32) -> Result<i32, i32> {
    if provider.is_empty() || provider.len() > 64 { return Err(-3); }
    output(|out| unsafe { sly_mod_call(provider.as_ptr(), provider.len() as u32, method, value, out) })
}

pub mod camera {
    use super::*;
    pub fn state() -> Result<CameraView, i32> {
        output(|out| unsafe { sly_camera_get_state(out) })
    }

    /// Keep a lease between callbacks. Release explicitly when the effect ends.
    /// Dropping a copy cannot restore the camera for another user of the same handle.
    pub fn acquire() -> Result<u64, i32> {
        output(|out| unsafe { sly_camera_acquire(out) })
    }

    pub fn set_view(lease: u64, view: &CameraView) -> i32 {
        unsafe { sly_camera_set_view(lease, view) }
    }

    pub fn set_fov(lease: u64, degrees: f32) -> i32 {
        unsafe { sly_camera_set_fov(lease, degrees) }
    }

    pub fn release(lease: u64) -> i32 {
        unsafe { sly_camera_release(lease) }
    }
}

pub fn version() -> Result<u32, i32> {
    let mut value = 0;
    match unsafe { sly_runtime_get_api_version(&mut value) } {
        0 => Ok(value),
        error => Err(error),
    }
}

pub fn current_world() -> Result<u64, i32> {
    let mut handle = 0;
    match unsafe { sly_world_get_current(&mut handle) } {
        0 => Ok(handle),
        error => Err(error),
    }
}

pub fn message(text: &str) -> i32 {
    if text.len() > 48 { return -6; }
    unsafe { sly_hud_set_message(text.as_ptr(), text.len() as u32) }
}
