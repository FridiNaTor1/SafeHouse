"""Play two PAL opera phrases, check Bentley's opening sounds and guard Circle against cutscene skip."""

from pathlib import Path
import re

import replay


DIRECTOR = "director3: 2463 "
PHRASES = ((0x80, 0x40, 0x40, 0x40, 0x40), (0x20, 0x40, 0x40, 0x40, 0x40))
SOUNDS = (232, 234, 240, 241, 240)


def expected():
    yield "flow: world 3 v_ext loaded"
    yield "task3: activate 2462 "
    for phrase, buttons in enumerate(PHRASES):
        yield DIRECTOR + "mode 1 "
        for key in buttons:
            yield DIRECTOR + f"result 0 button {key:#x} / {key:#x} "
        yield DIRECTOR + "mode 2 "
        for index, key in enumerate(buttons):
            yield DIRECTOR + f"result 4 button {key:#x} / {key:#x} "
            if phrase == 0:
                sound = SOUNDS[index]
                if sound == 234:
                    yield "Bentley voice at full gain"
                yield f"sndsrc: sfx {sound} -> running bank sound "
    yield DIRECTOR + "mode 1 "


def events(lines):
    for line in lines:
        if line.startswith(("skipcut: hint", "skipcut: skipping")):
            raise ValueError(f"Opera input reached the cutscene skip handler: {line.strip()}")
        if line.startswith("sndscript attenuate id 234 "):
            if not re.search(r"range 5000\.0 10000\.0 gain 1\.000000 ", line):
                raise ValueError(f"Muted or attenuated singing: {line.strip()}")
            yield "Bentley voice at full gain"
        else:
            yield line


def check(lines, goals):
    replay.verify(events(lines), goals, strict_events=(DIRECTOR,))


if __name__ == "__main__":
    flags = {"SLY3_DIRECTORPRINT": "1", "SLY2N_SNDSCRIPT": "234", "SLY2N_SNDSRC": "1",
             "SLY2N_SKIPPRESS": "1", "SLY2N_SKIPPRINT": "1"}
    replay.run(Path(__file__).resolve().parent, {"opera-audio": ("3:2462", 1525, flags, tuple(expected()))},
               check, __doc__)
