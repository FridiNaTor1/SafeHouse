"""Test the PAL Guard Duty safe, overhead lights and Tony B. conversations."""

import math
from pathlib import Path
import re

import replay


FIRST_ROOM = (
    "flow: world 3 v_ext loaded ",
    "password: guard 19900 state 5 -> 6 ",
    "flow: transition to world 5 requested (point 139916,",
    "flow: world 5 v_apt loaded ",
    "po current: 25",
    "task3: state 2364 -> 1 ",
)

SAFE = FIRST_ROOM + (
    "viewer3: 139924 state -1 -> 0 (actor 25,",
    "po enable: 25 0 (was 1)",
    "po current: 139924",
    "po current: 25",
    "po enable: 25 1 (was 0)",
    "viewer3: 139924 state 0 -> 1 (actor 25, triangle 0,",
    "panel3: 15342 mode 0 -> 2 ",
    "po enable: 25 0 (was 1)",
    "po current: 15342",
    "panel3: 15342 nav 0 -> 2 (dial 2,",
    "panel3: 15342 mode 2 -> 3 ",
    "po current: 25",
    "po enable: 25 1 (was 0)",
    "viewer3: 139924 state 1 -> 0 (actor 25,",
    "po enable: 25 0 (was 1)",
    "po current: 139924",
    "po current: 25",
    "po enable: 25 1 (was 0)",
    "panel3: 15342 mode 0 -> 2 ",
    "po enable: 25 0 (was 1)",
    "po current: 15342",
    "panel3: 15342 nav 0 -> 1 (dial 0,",
    "panel3: 15342 nav 0 -> 1 (dial 1,",
    "panel3: 15342 nav 0 -> 1 (dial 2,",
    "panel3: 15342 mode 2 -> 0 ",
    "po current: 25",
    "po enable: 25 1 (was 0)",
    "task3: state 2364 -> 2 ",
    "task3: state 2365 -> 2 ",
)

LAMPS = FIRST_ROOM + (
    "task3: state 2365 -> 2 ",
    "flow: transition to world 3 requested (point 139935,",
    "flow: world 3 v_ext loaded ",
    "task3: state 2371 -> 1 ",
    "password: guard 19900 state 5 -> 6 ",
    "flow: transition to world 5 requested (point 139973,",
    "flow: world 5 v_apt loaded ",
    "po current: 25",
    "task3: state 2378 -> 1 ",
    "detstate det 77595 owner -1 target 25 0 -> 1",
    "launch 24849 by 6701 (parents 77594 148636)",
    "projectile 24849 hits 25 (cid 0x36): filter 0x100 state -10 launcher 6701",
    "hp: 40 -> 30 ",
    "detstate det 77595 owner -1 target 25 1 -> 0",
)


# Each guard speaks through a script callback and an explicit speaker, unlike Sly.
# Check the playback clock while each script is still waiting for its answer.
NICKNAME = (
    "flow: world 3 v_ext loaded ",
    "password accepted",
    "sound: dialog 1203",
    "password guard speaking",
    "exec 2387 [22] 5F ",
    "dialog 1203: pause 0 t 1.",
    "sound: dialog 1204",
    "sound: dialog 1205",
    "password guard speaking",
    "exec 2387 [25] 5F ",
    "dialog 1205: pause 0 t 7.",
    "exec 2387 [31] 15 ",
    "password accepted",
    "sound: dialog 1206",
    "password guard speaking",
    "exec 2387 [8] 5F ",
    "dialog 1206: pause 0 t 3.",
    "sound: dialog 1207",
    "sound: dialog 1208",
    "password guard speaking",
    "exec 2387 [11] 5F ",
    "dialog 1208: pause 0 t 6.",
    "sound: dialog 1209",
    "exec 2387 [31] 15 ",
)


def check(lines, expected):
    if expected is NICKNAME:
        def nickname_events():
            # Either patrol can reach Sly first. The reply must come from the guard who accepted the password.
            guard = None
            for line in lines:
                match = re.match(r"^password: guard (\d+) state 5 -> 6 ", line)
                if match:
                    guard = match[1]
                    yield "password accepted"
                elif guard and line.strip() == f"talk: speaker class 0xFFFFFFFF: {guard}":
                    yield "password guard speaking"
                else:
                    yield line

        return replay.verify(nickname_events(), expected)
    if expected is LAMPS:
        def lamp_events():
            for line in lines:
                line = re.sub(r"^(detstate|launch) t [\d.]+ ", r"\1 ", line)
                yield re.sub(r"^hp: frame \d+ t [\d.]+ ", "hp: ", line)

        return replay.verify(lamp_events(), expected)

    def events():
        # The current object changes during interaction. Track Bentley himself, not the camera focus.
        points = []
        origin = None
        viewing = False
        for line in lines:
            if line.startswith("viewer3: 139924 state -1 -> 0 "):
                viewing = True
            elif viewing and line.startswith("viewer3: 139924 state 0 -> 1 "):
                viewing = False
                if len(points) < 90:
                    raise ValueError(f"Only {len(points)} Bentley samples during the painting")
                print(f"Bentley displacement over {len(points)} samples: {max(points):.2f}")
            elif viewing and line.startswith("track 25 f "):
                pos = tuple(map(float, line.split(" pos ")[1].split()[:3]))
                if origin is None:
                    origin = pos
                points.append(math.dist(origin, pos))
                if not points[-1] < 1:
                    raise ValueError(f"Bentley moved while panning the painting: {line.strip()}")
            elif viewing and re.match(r"^(hp:|damage: t \S+ 25 from )", line):
                raise ValueError(f"Unexpected hit during the painting: {line.strip()}")
            elif line.startswith("aseg event 2 of 149093 (0) object 6763 "):
                raise ValueError("Canceling a dial also planted a bomb")
            yield line

    replay.verify(events(), expected)


if __name__ == "__main__":
    flags = {"SLY2N_TRACKOID": "25:3", "SLY2N_POPRINT": "1", "SLY2N_HITDEBUG": "1", "SLY2N_HPTRACE": "1",
             "SLY3_VIEWERPRINT": "1", "SLY3_PANELPRINT": "1", "SLY3_PASSWORDPRINT": "1",
             "SLY2N_RANDSEED": None, "SLY2_LANGUAGE": "dutch"}
    lamps = {**flags, "SLY2N_DETSTATE": "1", "SLY2N_PROJEND": "1"}
    nickname = {**flags, "SLY3_START": "-8565,6150,180,-1.2", "SLY3_START_SCRIPTS": "1",
                "SLY3_WEAROUTFIT": "23.85:1881", "SLY2N_SNDLOG": "1",
                "SLY2N_TALKPRINT": "1", "SLY2N_DLGSTATE": "1"}
    scenarios = {"coffeehouse-safe": ("3:2353", 8600, flags, SAFE),
                 "coffeehouse-lamps": ("3:2353", 16800, lamps, LAMPS),
                 "coffeehouse-nickname": ("3:2385", 5900, nickname, NICKNAME)}
    replay.run(Path(__file__).resolve().parent, scenarios, check, __doc__,
               sizes={name: "640x480" for name in scenarios})
