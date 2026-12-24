# Place a car and use the driver's door

Include `<sly/garage_control.h>` in an approved `behavior.2` vehicle project. Add `vehicle.read` and `vehicle.write` to the existing permissions in `manifest.json`. Keep the vehicle's normal registration, placement and interaction callbacks. The original `spawn(ticket)`, `enter(ticket)` and `exit(ticket)` calls remain available in `<sly/commands.h>`.

## Read the garage

Call `sly::vehicle::getGarage(out)` before choosing a command. All three handles belong to this module and world.

| Field | What it identifies |
|---|---|
| `model` | The approved vehicle model in this package |
| `vehicle` | This model's current placement, or zero when absent |
| `actor` | The controlled character on foot or the driver of this car, or zero when unavailable |

Use fresh handles after placing or removing a vehicle, changing characters, leaving the car, reloading the module or changing worlds. Only one car can occupy the shared garage at a time. A car owned by another package stays under its owner's control.

## Request an action

The following helper queues a single request from a player action. Call it from a simulation event such as `sly::guest::Tick` with `events.subscribe` enabled. Keep the ticket and poll it during later ticks.

```cpp
#include <sly/garage_control.h>

enum class Action { Place, Board, Leave };

int requestCar(Action action, sly::command::Ticket& ticket) {
    namespace car = sly::vehicle;
    car::Garage g{};
    int rc = car::getGarage(g);
    if (rc != SLY_OK) return rc;
    if (!g.actor) return SLY_E_CONFLICT;
    if (action == Action::Place) {
        if (g.vehicle) return SLY_E_CONFLICT;
        car::Pose pose{450.f, 80.f, 0.f, 0.45f};
        car::Setup setup{110.f, 35.f};
        return car::spawn(g.model, pose, setup, ticket);
    }
    if (!g.vehicle) return SLY_E_CONFLICT;
    if (action == Action::Board)
        return car::enter(g.vehicle, g.actor, car::Seat::Driver, ticket);
    return car::exit(g.vehicle, g.actor, ticket);
}
```

In this example the vehicle faces 0.45 radians to the left at a point 450 cm ahead and 80 cm to the left of the player. The game resolves the pose from the player's heading and the ground beneath them when the request runs.

| Field | Accepted values |
|---|---|
| `Pose.forwardCm`, `Pose.leftCm` | Nonnegative forward offset and signed lateral offset within a horizontal radius of 1,200 cm. Negative lateral values point right. |
| `Pose.upCm` | −125 to 125 cm from the player's ground level |
| `Pose.yawRadians` | −π to π, positive to the left |
| `Setup.maxSnapCm` | 0 to 125 cm of vertical correction to the ground at the target centre. Default 125. |
| `Setup.maxStepCm` | 0 to 35 cm of height variation across the centre and four wheel supports. Default 35. |

The selected direction must be permitted by the vehicle's `Placement` response. The front sector covers offsets where the forward distance is at least the absolute lateral distance. The remaining offsets use the left or right sector. The host checks clearance from the player to the rotated vehicle body, ground support, water and obstructions. If the requested site fails, the host leaves the car unplaced.

## Follow the ticket and the door

An immediate `SLY_OK` means the request was queued. Submit one write at a time. Poll `sly::command::getResult(ticket, status)` on a later tick.

- If the poll returns `SLY_E_NOT_READY`, keep the ticket and poll again.
- If the poll returns `SLY_OK`, read `status` and discard the ticket. A completed placement with status `SLY_E_NOT_READY` may need its source model to finish loading. Retry with a fresh pose and handles when ready.
- `SLY_E_INVALID_ARGUMENT` covers unsupported seats and invalid numbers. `SLY_E_STALE_HANDLE` means a reference is wrong or expired. `SLY_E_CONFLICT` can mean a blocked location, a busy garage, unavailable controls or an unsuitable character or door.

Walk up to the authored driver entrance. The vehicle's `Interaction` callback must allow the door. Only `Seat::Driver` (0) supports boarding, using the native character animations for Sly, Bentley or Murray. Passengers are unsupported. An exit needs the current seated driver and a clear landing beside the door. The host checks that landing again as the driver steps out.

A successful door ticket starts the interaction. Watch `sly::vehicle::getState(state)` until `Transition` clears. Require `Driving` before sending drive commands. After an exit, confirm `Driving` has cleared and refresh the actor handle. A newly blocked landing can cancel the exit and leave the driver in the car.

The automated replay in `Sly3-Release/runtime/tests/Test-GarageControl.py` uses isolated copies of the SDK samples. It checks both vehicles and denied permissions in the Test World. A second route in Venice checks a blocked position, a fresh model load and a valid site beside the player.
