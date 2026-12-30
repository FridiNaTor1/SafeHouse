# Debug a C++ update task and capture simulation time

Use the Windows development runtime with an isolated Test World. The debugger stops the selected mod at source lines marked with `SLY_DEBUG_POINT`. The game keeps simulating and rendering. You can compare watched values across a helper call or find out which branch ran.

The runtime keeps WAMR instruction metering and the normal import budget enabled. The debugger uses the authenticated local inspection pipe. There is no network listener. Ordinary gameplay and F5 do not grant debug access.

## Try the included example

Start in the directory containing `SlyForge.Cli.exe` and `GuestSDK`. Open PowerShell and set `$game` to the development executable and `$data` to your extracted game data directory. Choose the edition matching the data.

```powershell
$cli = (Resolve-Path .\SlyForge.Cli.exe).Path
$region = 'Europe'     # or 'USA'
$root = Join-Path $env:TEMP ('SlyForge-Debug-' + [guid]::NewGuid())
$library = Join-Path $root 'library'
$stage = Join-Path $root 'test'
$project = Join-Path $root 'source\debugsample.slyn'
New-Item -ItemType Directory -Path $library -Force | Out-Null
& $cli new $project --region $region
Copy-Item .\GuestSDK\samples\debug-task\main.cpp "$root\source\src\main.cpp"
& $cli build $project
$archive = (Get-ChildItem "$root\source\dist\*.sly3mod").FullName
$info = & $cli library inspect $archive | ConvertFrom-Json
$info | Select-Object Id, Digest, Permissions
```

Check the package ID, digest and requested permissions. After review, stage this one project in the new test folder and run the game.

```powershell
& $cli library stage-test $library $archive $info.Digest $region $stage
& $game --data-dir $data --user-dir $root --mods $stage --no-mod-packages `
    --mod-test-world --guest-library $stage --guest-required $info.Id `
    --dev-inspect --dev-debug
```

Open a second PowerShell window in the same CLI directory. Use the process number reported by `discover` for this test. The example uses the ID `debugsample`.

```powershell
.\SlyForge.Cli.exe discover
$gameId = Read-Host 'Test World process number'
.\SlyForge.Cli.exe debug $gameId debugsample
.\SlyForge.Cli.exe debug $gameId debugsample pause inspect into inspect over inspect out inspect resume
.\SlyForge.Cli.exe debug $gameId debugsample break=main.cpp:10 inspect
.\SlyForge.Cli.exe capture $gameId 12
```

The first debug command lists observed locations. In the unchanged example the update stops at line 25, enters `award` at line 10, advances to line 13 and returns to line 27. The score rises from −3 to −2 and `awarded` changes to true. Each CLI invocation attaches, runs its action list in order and detaches. Check the returned sites again after editing the project.

## Mark a task

Include `<sly/debug.h>` and bracket `sly_mod_update` with `SLY_DEBUG_BEGIN()` and `SLY_DEBUG_END()`. Use a separate line for each checkpoint and nested task call. A checkpoint yields by returning from the update. The next scheduled update continues immediately after the checkpoint. Store values that must survive a yield in persistent guest storage. Save the original time step there too if the task needs it later.

```cpp
#include <sly/debug.h>

static int score;

int sly_mod_init() { return SLY_OK; }

void sly_mod_update(float) {
    SLY_DEBUG_BEGIN();
    score = 4;
    SLY_DEBUG_POINT(SLY_WATCH(score));
    score += 3;
    SLY_DEBUG_POINT(SLY_WATCH(score));
    SLY_DEBUG_END();
}

void sly_mod_shutdown() {}
```

Use `SLY_DEBUG_CALL(award())` to invoke a nested, instrumented void function. See `GuestSDK/samples/debug-task/main.cpp`. Keep arguments free of side effects, since a suspended child is entered again to continue. The macros use a switch and saved labels. Keep them out of nested switches. Avoid early returns, declarations crossing a checkpoint and unbounded recursion. The maximum depth is eight tasks including the update. A ninth task traps the guest.

### Scope and limits

- Use one independent HUD project without services, dependencies or an event export. Camera editing, live reload, replay and private object preview require a separate run.
- The guest supplies source metadata through the compiler's file basename, function name and line macros. The host checks it and binds only locations actually reached by this running guest. The symbols are guest-provided and cannot establish the authenticity of a source file. Use unique basenames. Only marked lines support stepping. Arbitrary DWARF lines, native frames and unmarked local variables are outside this interface.
- The host remembers up to 64 distinct locations in the current world. Use ASCII letters, digits and underscores for symbols. Filenames also accept dots and hyphens. Limits are 63 characters for filenames, 47 for functions and 31 for watch names.
- A stop exposes up to eight named `int`, `unsigned`, finite `float` or `bool` values from frame 0, the suspended task. The pipe accepts no addresses or memory ranges. Each checkpoint consumes a metered command import. Remove debugging probes for distribution.
- A suspended task skips updates. World movement, input, rendering and already queued commands continue. Refresh transient handles after resuming. Pausing the game menu, changing worlds, reauthenticating, disconnecting or exceeding the deadline releases the debug session.

## Local API

Use the existing same-user Windows named pipe and JSON-RPC 2.0 framing. Never copy a discovery token into a report. On a dedicated connection send `session.hello` with the token and `debug=true`. Check `runtime.getCapabilities` before issuing commands. Protocol 2 advertises the seven methods only after negotiation.

| Method | Parameters | Result |
| --- | --- | --- |
| `debug.attach` | `instance` with the approved mod ID | A connection-local `session` and observed `sites` |
| `debug.setBreakpoint` | `session`, `source`, `line` | The bound location and breakpoint ID. A new binding replaces the previous one |
| `debug.pause` | `session` | Ticket and confirmed stop at a cooperative checkpoint |
| `debug.step` | `session`, `mode` | The new location, reason and simulation frame |
| `debug.inspect` | `session`, `frame=0` | The stop and watched variables. Can wait for an armed breakpoint |
| `debug.resume` | `session` | Running status. An armed breakpoint stays active |
| `debug.detach` | `session` | Detached status. Releases the task and clears its breakpoint |

Use `into` for the next checkpoint, `over` to skip child tasks, or `out` to reach a parent. An armed breakpoint may interrupt a step. Each request can wait up to one second for a safe boundary. The pipe allows 32 exchanges, three seconds per exchange and 15 seconds per connection. The CLI allows up to 26 actions after setup and reserves the final exchange for detach.

Error `-32004` means the session or world expired. `-32007` indicates a missing grant, `-32008` an unavailable action or missing checkpoint, and `-32011` an unobserved line. A timeout returns `-32009` and revokes the session. Reconnect and check the new state before further changes.

## Capture recent simulation steps

Use `SlyForge.Cli.exe capture <pid> <frames>` in any isolated inspection run. A separate connection negotiates `capture=true` at `session.hello` and calls `profile.capture` with `frames` from 1 to 120. Let that many steps complete first. Error `-32005` indicates insufficient consecutive data in this world.

Each row includes a simulation tick, frame number, elapsed interval, simulation-thread CPU time, scheduled guest time, callback count, host and service calls, skipped work and budget overruns. Times are nanoseconds. The Windows CPU clock has coarse resolution, so a short interval can read zero. An unavailable clock returns null. GPU timestamps are unavailable and `gpuNs` is null. Use `profile <pid>` for cumulative per-mod totals and memory use.
