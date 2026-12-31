"""Catch Carmelita's first bomb, fire it back and verify the quarry hit on PAL and USA."""

from pathlib import Path

import replay


def check(lines, expected, *, usa=False):
    plate, bomb, truck, claw, target = ((125456, 121069, 121098, 125421, 121345) if usa else
                                         (125462, 121075, 121104, 125427, 121351))

    def writes(*options):
        return tuple(f"optwatch: bif 110 option {option} of {bomb}: <t34>" for option in options)

    # PAL option 556 is normalized to USA 555 before OPTWATCH. Repeated
    # bounces can occur before the script secures the bomb to the truck.
    impact = (
        f"barrier {plate}: event 5, toucher {bomb} t ",
        f"optwatch: bif 111 option 555 of {plate}: <t31>",
        f"optwatch: bif 111 option 64 of {bomb}: <t24>",
        f"optwatch: bif 111 option 64 of {truck}: <t24>",
        f"optwatch: bif 111 option 65 of {bomb}: <t24>",
        *writes(64, 69, 70),
        f"parent {bomb} -> {truck} grf 3 ",
        *writes(194, 195),
    )
    catch = (
        f"trigger3: {claw} state 0 -> 1 ",
        *writes(194, 195, 69, 70),
        f"parent {bomb} -> -1 grf 3 ",
        # Throw writes velocity before freeing the constraints. Drop does
        # the reverse. Only a hit reaches command 20; 9 damages the truck.
        *writes(64, 69, 70),
        f"trigger3: {target} state 0 -> 1 ",
        "exec 2904 [20] 15 vcall15",
    )
    replay.verify(lines, (*expected, *impact, *catch), usa=usa,
                  strict_events=("exec 2904 [9] ", "exec 2904 [20] ", catch[0], catch[-2]))


if __name__ == "__main__":
    name = "outback-truck"
    start = ("flow: world 9 o_quarry loaded ", "task3: state 2905 -> 1 (state 0)")
    flags = {"SLY2_LANGUAGE": "dutch", "SLY2N_BARRIERPRINT": "1", "SLY2N_PARENTPRINT": "1",
             "SLY3_TRIGPRINT": "1", "SLY2N_OPTWATCH": "555,64,65,194,195,69,70"}
    replay.run(Path(__file__).resolve().parent, {name: ("9:2901", 365, flags, start)},
               check, __doc__, sizes={name: "640x360"}, usa_scenarios=(name,))
