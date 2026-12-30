"""Edition differences for the Holland and China hacking replays."""

import re


def object_id(pal, usa):
    # All targets, alarms, portals and key colours on these boards fall
    # inside one constant-delta interval of regionids.cpp.
    if not 64736 <= pal < 140120:
        raise ValueError(f"Object {pal} outside the supported hack boards")
    return pal - 6 if usa else pal


def fire_targets(tape, usa):
    """Only fire= takes raw object IDs. Retain stick coordinates, budgets and tasks."""
    def fire(match):
        return "fire=" + ",".join(str(object_id(int(oid), usa)) for oid in match[1].split(","))

    return re.sub(r"(?<!\S)fire=(\d+(?:,\d+)*)(?=\s|$)", fire, tape)


def board_event(line, usa):
    # Only the values of these options are raw object IDs. The option
    # numbers in the trace and the jobs/tasks are already shared.
    def replace(match):
        return match[1] + str(object_id(int(match[2]), usa))

    return re.sub(r"(\b(?:of|point|object|alarm) |: )(\d{5,6})\b", replace, line)
