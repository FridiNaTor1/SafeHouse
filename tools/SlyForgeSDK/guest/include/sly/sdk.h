#pragma once
#ifndef __wasm32__
#error SlyForge guest code requires wasm32
#endif
#define SLY_ABI_VERSION 1u
#define SLY_OK 0
#define SLY_E_UNSUPPORTED (-1)
#define SLY_E_DENIED (-2)
#define SLY_E_INVALID_ARGUMENT (-3)
#define SLY_E_STALE_HANDLE (-4)
#define SLY_E_NOT_READY (-5)
#define SLY_E_LIMIT (-6)
#define SLY_E_INTERNAL (-8)
#define SLY_E_BUSY (-9)
#define SLY_E_CONFLICT (-11)
#define SLY_CAMERA_API 1
typedef unsigned long long sly_handle_t;
typedef struct { float x, y, z; } sly_vec3_t;
// World coordinates in cm, Z up. Vertical field of view in degrees.
typedef struct { sly_vec3_t position, forward, up; float fovY; } sly_camera_view_t;
#ifdef __cplusplus
extern "C" {
#endif
// Values are guest offsets in the module's private linear memory.
__attribute__((import_module("sly"), import_name("sly_runtime_get_api_version")))
int sly_runtime_get_api_version(unsigned *out_version);
// Bounded typed operations, available in the command-enabled host. Permissions
// are checked for each request. Failed calls leave the caller's output intact.
__attribute__((import_module("sly"), import_name("sly_mod_command")))
int sly_mod_command(unsigned opcode, const void *input, unsigned inputSize, void *output, unsigned outputSize);
// runtime.basic, all mod roles. Send 1..160 printable ASCII bytes without a
// terminator. Four lines per 60 host frames per module. No guest file access.
#define SLY_LOG_INFO 0u
#define SLY_LOG_WARNING 1u
#define SLY_LOG_ERROR 2u
__attribute__((import_module("sly"), import_name("sly_runtime_log")))
int sly_runtime_log(unsigned level, const char *text, unsigned length);
// Optional world.read grant. Handles expire on unload and are never addresses.
__attribute__((import_module("sly"), import_name("sly_world_get_current")))
int sly_world_get_current(sly_handle_t *out_world);
// player.read returns a private handle to the currently controlled entity.
// Reacquire after a control change, world transition or module reload.
__attribute__((import_module("sly"), import_name("sly_player_get_entity")))
int sly_player_get_entity(sly_handle_t *out_entity);
// entity.read copies world coordinates in centimetres (Z up). On failure
// both queries leave their output untouched. Check the return code first.
__attribute__((import_module("sly"), import_name("sly_entity_get_position")))
int sly_entity_get_position(sly_handle_t entity, sly_vec3_t *out_position);
// entity.read, standalone mods. Read in the same frame as player.read.
// oid and cid are game data, never handles. Velocity is in cm/s when flagged.
#define SLY_ENTITY_CONTROLLED 1u
#define SLY_ENTITY_DRIVEN_VEHICLE 2u
#define SLY_ENTITY_HAS_VELOCITY 4u
// Optional read-only bits on entity::state for the controlled player. Older
// hosts clear PLAYER_EVENTS. Read on every update. Pulses may coexist and
// repeated occurrences in one update are coalesced. Reading never consumes one.
#define SLY_ENTITY_PLAYER_EVENTS 8u
#define SLY_ENTITY_WATER_ENTER 16u // entered a native water volume
#define SLY_ENTITY_DROWN 32u       // lethal water reaction
#define SLY_ENTITY_HIT 64u         // accepted hit, including protected-health reactions
#define SLY_ENTITY_BURN 128u       // accepted burn reaction
#define SLY_ENTITY_RESPAWN 256u    // dead actor restored in this world
#define SLY_ENTITY_JUMP 512u       // native jump launch, including a double jump
#define SLY_ENTITY_LAND 1024u      // jump state reached a supporting floor
#define SLY_ENTITY_DEATH 2048u     // health depleted by an accepted hit
typedef struct { int oid, cid; unsigned flags; sly_vec3_t position, velocity; } sly_entity_state_t;
__attribute__((import_module("sly"), import_name("sly_entity_get_state")))
int sly_entity_get_state(sly_handle_t entity, sly_entity_state_t *out_state);
// gadget.read (standalone mods). Use the stock Sly 3 item ID for this region.
// owned includes temporary mission loans. Slot bits 0..2 follow the current
// player's assignments. acceptedSerial counts accepted slot actions in this
// world, not successful effects. Passive items never generate slot actions.
typedef struct { unsigned owned, assignedMask, heldMask, acceptedSerial; } sly_gadget_state_t;
__attribute__((import_module("sly"), import_name("sly_gadget_get_state")))
int sly_gadget_get_state(unsigned item, sly_gadget_state_t *out_state);
// camera.read and camera.write are independent. Release before leaving your
// mode. Handles belong to this module and expire at world unload or reload.
__attribute__((import_module("sly"), import_name("sly_camera_get_state")))
int sly_camera_get_state(sly_camera_view_t *out_view);
__attribute__((import_module("sly"), import_name("sly_camera_acquire")))
int sly_camera_acquire(sly_handle_t *out_lease);
__attribute__((import_module("sly"), import_name("sly_camera_set_view")))
int sly_camera_set_view(sly_handle_t lease, const sly_camera_view_t *view);
__attribute__((import_module("sly"), import_name("sly_camera_set_fov")))
int sly_camera_set_fov(sly_handle_t lease, float degrees);
__attribute__((import_module("sly"), import_name("sly_camera_release")))
int sly_camera_release(sly_handle_t lease);
__attribute__((import_module("sly"), import_name("sly_hud_set_message")))
int sly_hud_set_message(const char *text, unsigned length);

// One private i32 argument and result. The host checks both grants and the
// direct dependency. No guest address crosses into the provider.
__attribute__((import_module("sly"), import_name("sly_mod_call")))
int sly_mod_call(const char *provider, unsigned length, unsigned method, int value, int *out_result);
#ifdef __cplusplus
#define SLY_SERVICE extern "C" __attribute__((export_name("sly_mod_service"))) int sly_mod_service
#else
#define SLY_SERVICE __attribute__((export_name("sly_mod_service"))) int sly_mod_service
#endif
int sly_mod_service(unsigned method, int value);

// Optional. Define once at file scope using SLY_EVENT. World lifecycle
// notifications have no payload. Host calls are disabled during unloading.
#define SLY_WORLD_LOADED 1u
#define SLY_WORLD_UNLOADING 2u
#ifdef __cplusplus
#define SLY_EVENT extern "C" __attribute__((export_name("sly_mod_event"))) void sly_mod_event
#else
#define SLY_EVENT __attribute__((export_name("sly_mod_event"))) void sly_mod_event
#endif
void sly_mod_event(unsigned type, unsigned payload_offset, unsigned payload_length);

int sly_mod_init(void);
void sly_mod_update(float seconds);
void sly_mod_shutdown(void);
#ifdef __cplusplus
}
namespace sly {
template<unsigned N>
inline int call(const char (&provider)[N], unsigned method, int value, int& result) {
    static_assert(N >= 2 && N <= 65, "Expected a direct dependency ID of 1 to 64 bytes");
    return sly_mod_call(provider, N - 1, method, value, &result);
}
inline int version(unsigned& version) { return sly_runtime_get_api_version(&version); }
template<unsigned N>
inline int log(unsigned level, const char (&text)[N]) {
    static_assert(N >= 2 && N <= 161, "Expected 1 to 160 printable ASCII bytes");
    return sly_runtime_log(level, text, N - 1);
}
inline int currentWorld(sly_handle_t& world) { return sly_world_get_current(&world); }
namespace player {
inline int entity(sly_handle_t& result) { return sly_player_get_entity(&result); }
}
namespace entity {
using State = sly_entity_state_t;
static_assert(sizeof(State) == 36);
inline int state(sly_handle_t actor, State& out) { return sly_entity_get_state(actor, &out); }
inline int position(sly_handle_t actor, sly_vec3_t& result) { return sly_entity_get_position(actor, &result); }
}
namespace gadget {
using State = sly_gadget_state_t;
static_assert(sizeof(State) == 16);
inline int state(unsigned item, State& out) { return sly_gadget_get_state(item, &out); }
}
namespace camera {
using View = sly_camera_view_t;
static_assert(sizeof(View) == 40);
inline int state(View& view) { return sly_camera_get_state(&view); }
inline int acquire(sly_handle_t& lease) { return sly_camera_acquire(&lease); }
inline int setView(sly_handle_t lease, const View& view) { return sly_camera_set_view(lease, &view); }
// A fresh lease follows the normal game camera. Setting a pose locks the
// view until release. Both modes accept a vertical FOV of 20 to 110 degrees.
inline int setFov(sly_handle_t lease, float degrees) { return sly_camera_set_fov(lease, degrees); }
inline int release(sly_handle_t lease) { return sly_camera_release(lease); }
}
namespace hud {
template<unsigned N>
inline int message(const char (&value)[N]) {
    static_assert(N <= 49, "Maximum 48 printable ASCII bytes");
    return sly_hud_set_message(value, N - 1);
}
inline int clear() { return sly_hud_set_message(nullptr, 0); }
}
}
#endif
