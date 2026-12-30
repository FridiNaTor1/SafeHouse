#include <sly/sdk.h>

// Tune the effect here. Positions are in centimetres and dt is in seconds.
constexpr float StartSpeed = 80.f;
constexpr float FullSpeed = 550.f;
constexpr float ExtraDegrees = 15.f;
constexpr float ResponseSeconds = .18f;

static sly_handle_t actor, lease;
static sly_vec3_t previous;
static float normal, blend;

static void restore() {
    if (lease) sly::camera::release(lease);
    lease = 0;
    blend = 0;
}

int sly_mod_init() { return SLY_OK; }

void sly_mod_update(float dt) {
    sly_handle_t current{};
    sly_vec3_t position{};
    if (dt <= 0.f || sly::player::entity(current) != SLY_OK ||
        sly::entity::position(current, position) != SLY_OK) {
        actor = 0;
        restore();
        return;
    }
    const float dx = position.x - previous.x, dy = position.y - previous.y;
    previous = position;
    if (actor != current) { // Entering a vehicle changes the controlled object.
        actor = current;
        restore();
        return;
    }
    const float speed = __builtin_sqrtf(dx*dx + dy*dy) / dt;
    if (speed > 6000.f) { restore(); return; } // Ignore teleports.
    const float target = speed <= StartSpeed ? 0.f : speed >= FullSpeed ? 1.f :
        (speed - StartSpeed) / (FullSpeed - StartSpeed);
    if (!lease) {
        sly::camera::View view{};
        if (!target || sly::camera::state(view) != SLY_OK ||
            sly::camera::acquire(lease) != SLY_OK) return;
        normal = view.fovY;
    }
    // Change only the lens so that the original follow camera keeps working.
    blend += (target - blend) * dt / (ResponseSeconds + dt);
    if (!target && blend < .005f) { restore(); return; }
    float degrees = normal + blend * ExtraDegrees;
    if (degrees > 110.f) degrees = 110.f;
    if (sly::camera::setFov(lease, degrees) != SLY_OK) restore();
}

void sly_mod_shutdown() { restore(); }
