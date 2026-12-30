# Tune the Canal Coupe

Open the editable project in SlyForge. Start in `src/main.cpp`, build the mod and export its `.sly3mod`. Import the package in SafeHouse and approve the updated mod. Restart Sly 3 after replacing a running mod.

## Drive and brake

Cross accelerates to 40 km/h. Square or Circle brakes first, then reverses up to 18 km/h if held. Hold Cross and either brake button together to stop without changing gear. Release both to coast.

Set `drive.brakeMps2` in `files/vehicles.json` to change the requested braking rate (28 m/s² by default). The road surface and tyre contact determine the actual stopping distance. In the updated game build, road cars have firmer damping, more grip under load and less bounce on impact.

## Try a moving exit

1. Spawn the car on a long, clear street. Enter through the driver's door.
2. Accelerate with Cross or the assigned keyboard key. Turn gradually and release the steering input. At speed, the front wheels use less lock.
3. Use the door prompt while still moving. The driver releases the pedals, opens the door and steps down beside the rolling car. The vehicle slows under its own resistance. Walls, kerbs, slopes and wheel grip still affect its path.
4. Wait for the car to slow to walking speed to board again. If there is no safe floor for the driver, control stays with the car. An active recovery jump must finish before the door can open.

## Change the feel

The `handling` namespace at the start of `src/main.cpp` is part of the mod. Change one value, build, and try the same stretch of road again.

| Setting | Default | Effect of increasing the value |
| --- | --- | --- |
| `engineBrake` | 2.30 m/s² | Slows the car faster as you release the accelerator. |
| `rollingBrake` | 1.70 m/s² | Shortens the distance travelled during and after a moving exit. |
| `highSpeedDrag` | 1.10 m/s² | Adds extra resistance near the top speed when coasting. |
| `turnSeconds` | 0.16 s | Gives a softer steering response. Keep it above zero. |
| `boardingSpeed` | 110 cm/s | Permits boarding at a faster forward or reverse speed. |
| `parkingSpeed` | 15 cm/s | Applies the parking brake sooner as the car rolls to a stop. |

Use the vehicle settings to change maximum speed, reverse speed, acceleration, brake strength and steering lock. To change the response curve, edit `handling::steer` and `handling::traction`. The latter returns a signed correction in cm/s². Keep the result between −6000 and 6000.

## How the mod receives motion

The `Control` frame supplies pedal input, the steering axis and the current signed speed. The mod returns a target speed and steering angle. A separate `Traction` frame supplies the wheel angle, speed limits and requested correction. In this frame `Driving` means the driver still controls the pedals. `Parked` means the pedals are disconnected, even if the car is rolling. The game applies the requested correction within its wheel contact budget. In `Interaction`, the mod checks the door distance and signed speed before showing a boarding prompt.

Newly placed cars have their parking brake on. If you exit above `parkingSpeed`, the car keeps rolling. The parking brake engages again when the car slows below that speed or when you place it again.

Earlier runtimes send neither `Driving` nor `Parked` for traction. In that case the sample keeps its original braking curve. Use the matching updated SafeHouse build for moving exits.

## Breakable objects

Drive directly into a breakable object above `health.impactThresholdKmh` (12 km/h by default). The game measures closing speed along the surface normal. A parked car, a glancing pass or a landing on top of a prop does not count as a ram. Each prop's scripted rules decide whether it breaks, needs another hit or drops items.

## Guard collisions

For a slower or faster knockout, open `files/vehicles.json` and change `guardImpact.impactThresholdKmh`. The default is 16 km/h. A parked car, gentle nudge or a passing scrape below the limit keeps the guard on patrol. A direct hit above the limit knocks an ordinary patrol guard back. The car still takes damage according to its own settings.

In `src/main.cpp`, look for `case GuardImpact`. The helper `vehicle::knockOutGuard(in, out)` requests the guard's remaining health as damage. To keep normal damage between 16 and 25 km/h and require 25 km/h for a knockout, use `vehicle::knockOutGuard(in, out, 25.f)`. To disable guard damage, set `guardImpact.damagePerKmh` to `0`. The engine checks for physical contact and applies the game's own hit animation and drops.
