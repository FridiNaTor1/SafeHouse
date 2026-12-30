"""Verify the stock quarry marksmen use Sly's left-stick timestamps on both editions."""

from pathlib import Path
import math
import re

import replay


def inspect(lines):
    """Match actual shots and stick reads, not just the presence of the launcher."""
    start = stopped = None
    samples, moving, aimed, idle = [], [], [], []
    accuracy = None
    for line in lines:
        step = re.match(r"route: step ([23]) at frame \d+ \(t ([0-9.]+)\)", line)
        if step:
            if step[1] == "2":
                start = float(step[2])
            else:
                stopped = float(step[2])
        if start is not None:
            if line.startswith("optwatch: bif 111 option 1081 of -1: "):
                raw = line.split()[-1]
                try:
                    timestamp = float(raw)
                except ValueError as exc:
                    raise ValueError(f"Sly's last left-stick movement is missing ({raw})") from exc
                if not math.isfinite(timestamp):
                    raise ValueError("Invalid left-stick timestamp")
                if stopped is None:
                    if timestamp < start - 0.05:
                        raise ValueError("Stale left-stick timestamp while moving")
                    samples.append(timestamp)
                elif abs(timestamp - stopped) > 0.05:
                    raise ValueError(f"Last movement was at {timestamp}, expected near {stopped}")
            if line.startswith("optwatch: bif 111 option 1872 of 36250: "):
                accuracy = float(line.split()[-1])
                if not 0 <= accuracy <= 1:
                    raise ValueError("Invalid accuracy")
            shot = re.match(r"launch: t ([0-9.]+) 36254 \(cid 0x5B\) .* speed 12000\.0 ", line)
            if shot:
                t = float(shot[1])
                if accuracy is None:
                    raise ValueError("Ape bullet without an accuracy reading")
                if stopped is None:
                    if accuracy != 0:
                        raise ValueError(f"Ape aimed at moving Sly at {t} (accuracy {accuracy})")
                    if samples:
                        moving.append(t)
                else:
                    elapsed = t - stopped
                    if elapsed < 3.0 and accuracy != 0:
                        raise ValueError("Ape was already accurate immediately after Sly stopped")
                    if elapsed > 3.0 and accuracy > 0:
                        aimed.append(t)
                    if elapsed >= 6.05 and accuracy == 1:
                        idle.append(t)
                accuracy = None
        yield line
    if stopped is None or len(set(samples)) < 2 or not moving:
        raise ValueError("No sustained stick input and shots during Sly's approach")
    if not aimed or not idle:
        raise ValueError("No targeted shots at full accuracy after Sly stopped")
    print(f"{len(samples)} active readings, {len(moving)} moving shots, "
          f"{len(aimed)} targeted shots at rest, {len(idle)} at maximum accuracy")


def check(lines, expected, *, usa=False):
    replay.verify(inspect(lines), expected, usa=usa)


if __name__ == "__main__":
    name = "quarry-aim"
    flags = {"SLY2_LANGUAGE": "dutch", "SLY2N_HITDEBUG": "1", "SLY2N_OPTWATCH": "1081,1872"}
    expected = ["flow: world 9 o_quarry loaded ", "task3: state 2910 -> 2 (state 1)",
                "task3: state 2918 -> 1 (state 0)", "task3: state 2920 -> 1 (state 0)"]
    replay.run(Path(__file__).resolve().parent, {name: ("9:2910", 5200, flags, expected)},
               check, __doc__, sizes={name: "800x450"}, usa_scenarios=(name,))
