# Sound, conversations and camera sequences

Include `<sly/story.h>` from a format 3 C++ guest. For sound, also include `<sly/assets.h>`. Submit at most one change per update. Keep the ticket and poll `sly::command::getResult(ticket, status)` on a later update. A successful result turns the first ticket into your voice, conversation or sequence handle. Use separate tickets for edits.

| Feature | Required permissions |
|---|---|
| Play a packaged WAV | `assets.read`, `assets.write`, `audio.write` |
| Position a playing voice | `audio.write`, `camera.read` |
| Show a conversation | `dialogue.write` |
| Choose text using the player's locale | `localization.read` |
| Run a camera sequence | `cinematic.write`, `camera.write` |
| Bind an existing animated object | Also `animation.write` |
| Add voice lines or a soundtrack | Also the sound permissions above |

## Play and position a sound

Package a RIFF WAV file of at most 1 MiB. Use signed 16-bit PCM, one or two channels and 8,000 to 48,000 Hz. The reader accepts up to 64 word-aligned chunks, a single 16-byte or 18-byte PCM format chunk with no extra data, then one nonempty data chunk containing whole frames.

Resolve the name without its extension using `sly::assets::resolve("chime", sly::assets::Audio, clip)`. Submit `sly::assets::request(clip, ticket)` and wait for success before playing. Keep audio assets loaded while using voice lines and music. A direct voice already playing holds its own copy.

| Call | Effect |
|---|---|
| `sly::audio::play(clip, sly::audio::Effects, true, voice)` | Start a loop. Pass `false` for one playback. |
| `sly::audio::setEmitter(voice, {100, 0, 40}, 750, ticket)` | Pan relative to the camera and fade linearly to silence at 750 cm. |
| `sly::audio::setGain(sly::audio::Effects, 0.6f, ticket)` | Set a gain from 0 to 1 for the guest's current and future effects. The other buses are `Music` and `Speech`. |
| `sly::audio::stop(voice, 0.5f, ticket)` | Fade out over half a second. Use 0 for immediate release, up to 10 seconds for a fade. |

Positions use centimetres with Z up. Use coordinates within ±1,000,000 and a radius from 1 to 1,000,000. Each guest has up to four direct voices. The world supports 16 concurrent guest voices including speech and music. Game master volume and mute apply. `sly::audio::getState(voice, state)` reports bus, loop, playback position, left and right gain and remaining fade time. Finished voices return `SLY_E_STALE_HANDLE`.

## Author a conversation

Choose the text in the guest before submitting it. The game HUD accepts printable ASCII excluding ampersands. Zero-initialize all packets. Allow 23 characters each for speakers and choices, 47 per line and an optional second line. Use a localized fallback that fits those limits.

```cpp
#include <sly/story.h>

int offerRoute(sly::dialogue::Session& conversation) {
    namespace d = sly::dialogue;
    sly::language::Locale locale{};
    bool dutch = sly::language::getCurrent(locale) == SLY_OK &&
                 locale.code[0] == 'n' && locale.code[1] == 'l';
    static const d::Script en{1, 2, {
        {0, "Guide", "Go to the pier?", "", 2, {{"Yes", 1}, {"Later", d::End}}},
        {0, "Guide", "Follow the blue lamps.", "", 0, {}}
    }};
    static const d::Script nl{1, 2, {
        {0, "Gids", "Naar de steiger gaan?", "", 2, {{"Ja", 1}, {"Later", d::End}}},
        {0, "Gids", "Volg de blauwe lampen.", "", 0, {}}
    }};
    return d::start(dutch ? nl : en, conversation);
}
```

The first node is index 0. Give the script a nonzero ID and one to five reachable nodes. A node can have zero, one or two choices. Each choice points to a later node or `sly::dialogue::End`. The first field of each node accepts an optional WAV handle for spoken dialogue.

Use Up and Down to highlight a choice, Confirm to select and Back to leave. Confirm closes a line with no choices. A guest can call `choose(conversation, option, ticket)` with a zero-based option or `close(conversation, ticket)`. Read the latest session with `getState`. Its `chosen` field starts at `End` and retains the most recent choice after closing. Loss of gameplay input or 90 seconds of inactivity closes the overlay.

## Author a sequence

```cpp
#include <sly/story.h>

int reveal(sly::timeline::Sequence& sequence) {
    namespace t = sly::timeline;
    t::Track track{};
    track.id = 7;
    track.count = 2;
    track.duration = 4;
    track.keys[0] = {0, {0, 0, 180}, 90, 0, 65, t::Ease, "The pier", 1};
    track.keys[1] = {3, {250, 0, 220}, 105, -8, 52, t::Cut, "The blue lamp", 2};
    track.onSkip = 2;
    return t::play(track, sequence);
}
```

Choose coordinates appropriate to your scene. A key contains time, position, yaw, pitch, vertical field of view, outgoing interpolation, subtitle and event bit. Yaw turns from +X toward +Y. Use degrees, yaw within ±360, pitch within ±89 and field of view from 20 to 110. Choose `Linear`, `Cut` or `Ease`. Start at zero, increase times strictly and keep all ten or fewer keys within the duration of up to 300 seconds.

Set `track.bindings.origin` for a world-space offset, `music` for a loaded WAV or `animation` for an existing animation instance. Camera and animation follow simulation time. A seek restarts music at the requested offset when the clip extends that far. Audio plays on the game mixer clock between seeks.

Only one conversation or sequence holds foreground input. An existing camera lease blocks playback. `seek(sequence, seconds, ticket)` accepts times from zero through the duration. `skip(sequence, ticket)` and Back apply the authored `onSkip` event mask. `stop(sequence, ticket)` leaves remaining events untouched. Completion, interruption, skip and stop release the overlay, camera and music and restore the bound animation's saved playhead.

Read `sly::timeline::getState(sequence, state)` for the latest sequence. Assign a unique single bit per event or zero for no event. The mask accumulates through forward seeks and never resets on rewind. Handle each new bit once with `unsigned added = state.events & ~previous;` and then save `previous = state.events;`. The host leaves mission effects to the guest. The latest result remains available until the next sequence or module teardown.
