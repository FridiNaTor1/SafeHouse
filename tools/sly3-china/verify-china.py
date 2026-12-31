"""Replay PAL China missions and selected PAL/USA missions, including the RC car."""

import argparse
import hashlib
import math
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile


HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "sly3-pal"))
from hack_regions import board_event, fire_targets, object_id
from replay import check_inputs

APARTMENT = (
    "flow: world 23 c_ext loaded ",
    "task3: state 3632 -> 1 (state 0)",
    "task3: state 3632 -> 2 (state 1)",
    "exec 3633 [50] 68 exit",
    "flow: transition to world 27 requested (point 68026,",
    "flow: world 27 c_apt loaded ",
    "choices (title 3451):",
    "choices (title 3452): 3453 3458 3461",
    "exec 3636 [108] ",
    "task3: state 3635 -> 2 (state 1)",
    "task3: state 3637 -> 1 (state 0)",
    "exec 3636 [139] 68 exit",
    "flow: transition to world 23 requested (point 69199,",
    "flow: world 23 c_ext loaded ",
    "task3: state 3637 -> 2 (state 1)",
    "task3: state 3640 -> 1 (state 0)",
)
TSAO = (
    "flow: world 26 c_forest loaded ",
    "task3: state 3617 -> 2 (state 1)",
    "task3: state 3620 -> 1 (state 0)",
    "hit3: guard 68943 hp 290/300 ",
    "hit3: guard 68943 hp 0/300 ",
    "task3: state 3620 -> 2 (state 1)",
    "task3: state 3622 -> 1 (state 0)",
    "task3: state 3622 -> 2 (state 1)",
    "jobend3: job 3584 state 1 ",
    "task3: state 3622 -> 3 (state 2)",
    "jobend3: job 3584 state 8 ",
    "flow: transition to world 23 requested (point 424,",
    "flow: world 23 c_ext loaded ",
    "task3: state 3622 -> 3 (state -1)",
    "task3: state 3628 -> 1 (state -1)",
)
PRINCE = (
    "flow: world 29 c_hall_b loaded ",
    "task3: state 3489 -> 2 (state 1)",
    "task3: state 3491 -> 2 (state 1)",
    "7 -> 8 target 68591 ",
    "task3: state 3492 -> 2 (state 1)",
    "7 -> 8 target 68592 ",
    "task3: state 3495 -> 2 (state 1)",
    "7 -> 8 target 68593 ",
    "task3: state 3498 -> 2 (state 1)",
    "task3: state 3501 -> 2 (state 1)",
    "task3: state 3503 -> 2 (state 1)",
    "task3: state 3506 -> 2 (state 1)",
    "jobend3: job 3449 state 1 ",
    "task3: state 3506 -> 3 (state 2)",
    "jobend3: job 3449 state 8 ",
    "flow: transition to world 23 requested (point 70152,",
    "flow: world 23 c_ext loaded ",
    "task3: state 3537 -> 1 (state 0)",
)
BRIDE = (
    "flow: world 29 c_hall_b loaded ",
    "task3: state 3781 -> 1 (state 0)",
    "task3: state 3781 -> 2 (state 1)",
    "task3: state 3788 -> 1 (state 0)",
    "flow: transition to world 23 requested (point 69980,",
    "flow: world 23 c_ext loaded ",
    "task3: state 3788 -> 1 (state -1)",
)
DOOR = (
    "flow: world 30 c_tilt_hall loaded ",
    "task3: state 3714 -> 1 (state 0)",
    "exec 3715 [6] 52 dialog",
    "task3: state 3714 -> 2 (state 1)",
    "task3: state 3716 -> 1 (state 0)",
    "exec 3718 [37] 0C blockC",
    "pathstep: actor 31 done 1 ",
    "exec 3718 [35] ",
    "player 0's character -> 38546",
    "exec 3718 [126] 60 hint",
    "rccar3: 38546 mode 1 drive 900 "
)
HEIST = (
    "flow: world 23 c_ext loaded ",
    "task3: state 3713 -> 2 (state 1)",
    "task3: state 3714 -> 1 (state 0)",
    "flow: transition to world 30 requested (point 69761,",
    DOOR[0],
    *DOOR[2:],
)
TRAPDOOR = (
    "flow: world 30 c_tilt_hall loaded ",
    "task3: state 3758 -> 1 (state 0)",
    "exec 3759 [25] 15 vcall15",
    "exec 3760 [34] 56 releasefx",
    "exec 3759 [64] 19 dock",
    "exec 3759 [70] 52 dialog",
    "exec 3759 [71] 17 startscpt",
    "exec 3760 [34] 56 releasefx",
    "exec 3759 [123] 1E chkptasks",
    "task3: state 3758 -> 2 (state 1)",
    "task3: state 3761 -> 1 (state 0)",
    "exec 3759 [125] 68 exit",
    "flow: transition to world 23 requested (point 69858,",
    "flow: world 23 c_ext loaded ",
    "task3: state 3758 -> 2 (state -1)",
    "task3: state 3761 -> 1 (state -1)",
)
VASES = (
    "flow: world 29 c_hall_b loaded ",
    "task3: state 3766 -> 1 (state 0)",
    "task3: state 3766 -> 2 (state 1)",
    "task3: state 3768 -> 1 (state 0)",
    *(event for cmd in (8, 15, 22, 29, 36, 43, 51, 58, 65, 72, 79, 86, 93, 100, 107, 114)
      for event in (f"exec 3773 [{cmd}] 19 dock", "interact 24 uses 68934 (cid 0x21)")),
    "exec 3773 [115] 1F x1F",
    "exec 3773 [145] 1E chkptasks",
    "task3: state 3768 -> 2 (state 1)",
    "task3: state 3775 -> 1 (state 0)",
    "exec 3773 [147] 68 exit",
    "flow: transition to world 23 requested (point 69931,",
    "flow: world 23 c_ext loaded ",
    "task3: state 3768 -> 2 (state -1)",
    "task3: state 3775 -> 1 (state -1)",
)


def key_transfer(color):
    """Match the ship pickup, color check and handoff to a receiver."""
    return (
        "optwatch: bif 111 option 2309 of 68937: ",
        "optwatch: bif 111 option 2309 of 74254: ",
        f"optwatch: bif 111 option 2310 of 74269: {color}",
        f"optwatch: bif 111 option 2310 of 74254: {color}",
        "optwatch: bif 111 option 2311 of 74269: ",
        "task3: broadcast 0x1D object 74254 ",
    )


DRAGON_HIT = (
    "optwatch: bif 111 option 2297 of 3797: ",
    "optwatch: bif 111 option 1152 of 3799: ",
)

def dragon_hits(*strikes):
    # Require damage and a matching health update for every swing.
    return tuple(event for oid in strikes
                 for event in (f"task3: broadcast 0x59 object {oid} ", *DRAGON_HIT))


def dragon_contacts(*oids):
    return tuple(f"task3: broadcast 0x{code} object {oid} "
                 for oid in oids for code in ("1D", "1E"))


DRAGON_APPROACH = (
    "flow: world 23 c_ext loaded ",
    "task3: state 3788 -> 1 (state -1)",
    "exec 3789 [463] 1E chkptasks",
    "task3: state 3788 -> 2 (state 1)",
    "task3: state 3797 -> 1 (state 0)",
    "exec 3798 [5] 0E blockE",
    "exec 3798 [3] 69 x69",
    "task3: broadcast 0x1D object 5929 ",
    "task3: broadcast 0x1D object 70114 ",
    "exec 3798 [6] 52 dialog",
    "task3: broadcast 0x1D object 70119 ",
    "exec 3798 [7] 0E blockE",
    "task3: broadcast 0x1E object 5929 ",
    "task3: broadcast 0x1D object 90806 ",
    "task3: broadcast 0x1E object 90806 ",
    "task3: broadcast 0x1D object 90802 ",
    "task3: broadcast 0x1E object 90802 ",
    "task3: broadcast 0x1D object 90796 ",
    "task3: broadcast 0x1E object 90796 ",
    "task3: broadcast 0x1D object 90793 ",
    "task3: broadcast 0x1E object 90793 ",
    "task3: broadcast 0x1D object 70118 ",
    "task3: broadcast 0x1E object 70118 ",
)

# Check the dismount, both attack sequences and the return to the rail.
# Crossing the arm breaks the combo. The next swing starts on the opposite side.
DRAGON_BOARD = (
    *DRAGON_APPROACH,
    "task3: broadcast 0x1D object 9735 ",
    "task3: broadcast 0x1E object 9735 ",
    *dragon_hits(7579, 7581),
    *dragon_hits(7581, 7579, 7581, 7579, 7581, 7579, 7581),
    "task3: broadcast 0x1D object 9735 ",
)

# The two editions have different arm-sweep timing on the second ride.
# Group successive blows between dodges. Each hit has its own HUD update.
# The three rides deal 18, 17 and 5 hits. The second and third rides
# each require two separate grabs of the head rail before attacking.
DRAGON_FIRST = (
    *DRAGON_APPROACH,
    *dragon_contacts(9735),
    *dragon_hits(7579, 7581),
    *dragon_hits(7581, 7579, 7581, 7579, 7581, 7579, 7581),
    *dragon_hits(7579, 7581, 7579, 7581, 7579),
    *dragon_hits(7579, 7581, 7579, 7581),
    "task3: broadcast 0x1E object 70114 ",
    "task3: broadcast 0x1E object 90617 ",
    "task3: broadcast 0x1D object 5929 ",
    "task3: broadcast 0x1D object 90621 ",
    "task3: broadcast 0x1D object 70114 ",
    "exec 3798 [8] 52 dialog",
    "task3: broadcast 0x1D object 70119 ",
    "task3: broadcast 0x1E object 5929 ",
    "task3: broadcast 0x1E object 90621 ",
    "task3: broadcast 0x1D object 90811 ",
    "task3: broadcast 0x1D object 90617 ",
    "task3: broadcast 0x1E object 90811 ",
    *dragon_contacts(90806, 90802, 90796, 90790, 9735, 9735),
)

DRAGON_SECOND = (
    *dragon_hits(7581, 7579),
    *dragon_hits(7579, 7581, 7579, 7581, 7579, 7581),
    *dragon_hits(7579, 7581, 7579, 7581, 7579),
    *dragon_hits(7579, 7581, 7579, 7581),
)

DRAGON_SECOND_USA = (
    *dragon_hits(7581),
    *dragon_hits(7579, 7581, 7579, 7581, 7579),
    *dragon_hits(7579, 7581, 7579, 7581, 7579),
    *dragon_hits(7579, 7581, 7579, 7581),
    *dragon_hits(7579, 7581),
)

DRAGON_THIRD = (
    "task3: broadcast 0x1E object 70114 ",
    "task3: broadcast 0x1E object 90617 ",
    "task3: broadcast 0xA object 24 ",
    "task3: broadcast 0x1D object 5929 ",
    "task3: broadcast 0x1D object 90621 ",
    "task3: broadcast 0x1D object 70114 ",
    "task3: broadcast 0x1D object 70119 ",
    "task3: broadcast 0x1E object 5929 ",
    "task3: broadcast 0x1E object 90621 ",
    "task3: broadcast 0x1D object 90806 ",
    "task3: broadcast 0x1D object 90617 ",
    "task3: broadcast 0x1E object 90806 ",
    *dragon_contacts(90802, 90796, 90793, 90790, 70118, 9735, 9735),
    *dragon_hits(7579, 7581, 7579, 7581, 7579),
    "task3: state 3797 -> 2 (state 1)",
    "task3: state 1822 -> 1 (state 0)",
    "task3: broadcast 0x1D object 2509 ",
    "exec 2509 [23] 36 drop36",
    "exec 2509 [24] 75 booty",
    "exec 2509 [49] 36 drop36",
    "exec 2509 [113] 36 drop36",
    "exec 2509 [152] 1E chkptasks",
    "task3: state 1822 -> 2 (state 1)",
    "task3: state 3805 -> 1 (state 0)",
    "task3: state 3807 -> 1 (state 0)",
    "jobend3: job 3712 state 1 ",
    "route: completed at frame ",
    "task3: state 3797 -> 3 (state 2)",
    "task3: state 1822 -> 3 (state 2)",
    "jobend3: job 3712 state 8 ",
    "flow: transition to world 0 requested (point 424,",
)

DRAGON = (*DRAGON_FIRST, *DRAGON_SECOND, *DRAGON_THIRD,
          "flow: movie 366 skipped (headless,", "flow: world 0 dvd_menu loaded ")
DRAGON_USA = (*DRAGON_FIRST, *DRAGON_SECOND_USA, *DRAGON_THIRD,
              "flow: movie 326 skipped (headless,", "flow: world 0 dvd_menu loaded ")

ICE_DROP = (
    "flow: world 23 c_ext loaded ",
    "task3: state 3514 -> 2 (state 1)",
    "task3: state 3516 -> 1 (state 0)",
    "projectile 88865 hits 68704 (cid 0x2F): filter 0x100 ",
    "scpt3: alarm 68739 set",
    "exec 3518 [9] ",
    "scpt3: alarm 68743 set",
    "exec 3518 [10] ",
)

BATTERY = (
    "flow: world 23 c_ext loaded ",
    "task3: state 3697 -> 1 (state 0)",
    "exec 3701 [7] 19 dock",
    "exec 3701 [12] 1E chkptasks",
    "task3: state 3697 -> 2 (state 1)",
    "task3: state 3702 -> 1 (state 0)",
    "exec 3701 [15] 39 remove",
    "task3: broadcast 0x41 object 9991 ",
    "exec 3703 [5] 0E blockE",
    "booty 9991: state 2 -> 4 (record 16676)",
    "booty 9991: state 4 -> 3 (record 16676)",
    "exec 3707 [3] 19 dock",
    "booty 9991: state 3 -> 1 (record 16676)",
    "exec 3707 [7] 1E chkptasks",
    "task3: state 3702 -> 2 (state 1)",
    "task3: state 3708 -> 1 (state 0)",
    "task3: state 3708 -> 2 (state 1)",
    "jobend3: job 3684 state 1 ",
    "task3: state 3702 -> 3 (state 2)",
    "task3: state 3708 -> 3 (state 2)",
    "jobend3: job 3684 state 2 ",
    "jobend3: job 3684 state 0 ",
)

# Wait for the car handoff in both editions. The same 106-frame burst must
# still produce at least eight alternating shots before checking R3.
BURST = (
    "flow: world 23 c_ext loaded ",
    "task3: state 3680 -> 1 (state 0)",
    "route: player 38546 current ",
    "exec 3681 [65] 15 vcall15",
    "route: step 3's script 3681 command 65 ran ",
    "route: step 4 at frame ",
    *(f"rccar3: 38546 shot 38587 (root 38587 in world 1 active 1) from {muzzle} "
      for muzzle in (35487, 35489) * 4),
    "markers: L3 at ",  # Common marker-reveal path, requested here with R3.
)

RACE = (
    "flow: world 23 c_ext loaded ",
    "task3: state 3680 -> 1 (state 0)",
    "route: player 38546 current ",
    "racer3: 69428 start at s 0 of 108616 ",
    "route: step 4 at frame 880 ",
    "exec 3681 [65] 15 vcall15",
    "rccar3: 38546 shot 38587 ",
    "route: step 4's drive along 69430 ended ",
    "exec 3681 [93] 0F alarmF",
    "exec 3681 [115] 15 vcall15",
    "racer3: 69428 stop at s ",
    "racer3: 69428 in its shape 89076: message 6",
    "player 0's character -> 26",
    "exec 3681 [171] 1E chkptasks",
    "task3: state 3680 -> 2 (state 1)",
    "task3: state 3683 -> 1 (state 0)",
    "task3: state 3683 -> 2 (state 1)",
    "jobend3: job 3672 state 1 ",
    "task3: state 3680 -> 3 (state 2)",
    "task3: state 3683 -> 3 (state 2)",
    "jobend3: job 3672 state 2 ",
    "jobend3: job 3672 state 0 ",
    "route: player 26 current ",
)

RACE_RETRY = (
    *RACE[:8],
    "exec 3681 [97] 0F alarmF",
    "exec 3681 [188] 15 vcall15",
    "jobend3: job 3672 state 9 ",
    "jobend3: job 3672 state 5 ",
    "jobend3: job 3672 state 7 ",
    "flow: transition to world 23 requested ",
    "jobend3: job 3672 state 8 ",
    "flow: world 23 c_ext reset in place ",
    "jobend3: job 3672 state 0 ",
    "racer3: 69428 start at s 0 of 108616 ",
    "route: player 38546 current ",
)

MAZE = (
    "flow: world 30 c_tilt_hall loaded ",
    "task3: state 3716 -> 1 (state -1)",
    "exec 3718 [126] 60 hint",
    "rccar3: 38546 shot 38587 ",
    "task3: state 3716 -> 2 (state 1)",
    "task3: state 3721 -> 1 (state 0)",
    "exec 3722 [1] 06 if",
    "exec 3722 [47] 1E chkptasks",
    "task3: state 3721 -> 2 (state 1)",
    *(f"task3: state {task} -> 1 (state 0)" for task in range(3723, 3753)),
)

# The car can hit a neighbouring alarm before the one being pursued.
# Validate all 30 distinct tasks against the live display, irrespective
# of order, and require the timer to stop before handing off to Murray.
ALARM_TASKS = frozenset(range(3723, 3753))
ALARM_CLEAR = "task3: state 3754 -> 1 (state 0)"

ALARMS = (
    MAZE[0],
    "task3: state 3721 -> 1 (state -1)",
    "exec 3722 [47] 1E chkptasks",
    "task3: state 3721 -> 2 (state 1)",
    ALARM_CLEAR,
    "exec 3755 [8] 11 stopscpt",
    "exec 3755 [20] 1E chkptasks",
    "task3: state 3754 -> 2 (state 1)",
    "task3: state 3758 -> 1 (state 0)",
)

CRYPT = (
    "flow: world 23 c_ext loaded ",
    "task3: state 3667 -> 1 (state 0)",
    "task3: state 3667 -> 2 (state 1)",
    "task3: state 3669 -> 1 (state 0)",
    "task3: state 3669 -> 2 (state 1)",
    "task3: state 3670 -> 1 (state 0)",
    "task3: state 3670 -> 2 (state 1)",
    "jobend3: job 3629 state 1 ",
    "task3: state 3669 -> 3 (state 2)",
    "task3: state 3670 -> 3 (state 2)",
    "jobend3: job 3629 state 8 ",
    "flow: transition to world 23 requested (point 424,",
    "flow: world 23 c_ext reset in place ",
    "jobend3: job 3629 state 0 ",
)

TREETOPS = (
    TSAO[0],
    "task3: state 1809 -> 2 (state 1)",
    "task3: state 3603 -> 1 (state 0)",
    # Each nonlethal aerial hit must lead back into Tsao's flight script.
    *(event for hp in (50, 40, 30, 20, 10)
      for event in (f"hit3: guard 68943 hp {hp}/60 flags 0x8 -> hit",
                    "exec 3609 [2] 62 guardcmd", "exec 3609 [3] 62 guardcmd")),
    "hit3: guard 68943 hp 0/60 flags 0x18 -> knocked out",
    "task3: state 3603 -> 2 (state 1)",
    "task3: state 3614 -> 1 (state 0)",
    "task3: state 3614 -> 2 (state 1)",
    "task3: state 3617 -> 1 (state 0)",
    *TSAO[1:],
)

GRAPPLE = (
    "flow: world 28 c_hall_a loaded ",
    "task3: state 3565 -> 1 (state 0)",
    "grapple3: 6623 placed at ",
    "grapple3: 6623 state 0 -> 1 ",
    "grapple3: 6623 grapple 1 -> 2 ",
    "grapple3: hook holds 1 at ",
    "grapple3: 6623 grapple 2 -> 4 ",
    "grapple3: 6623 grapple 4 -> 5 ",
    "grapple3: 6623 grapple 5 -> 1 ",
    "grapple3: 6623 attached to 1 at ",
    "task3: broadcast 0x61 object 6623 ",
    "grapple3: 6623 noise (dialog ",
    "task3: broadcast 0x1D object 70227 ",
    "exec 3566 [4] 52 dialog",
    "grapple3: 6623 state 1 -> 2 ",
    "exec 3567 [3] 39 remove",
    "exec 3567 [8] 19 dock",
    "task3: state 3565 -> 2 (state 1)",
    "task3: state 3568 -> 1 (state 0)",
    "task3: state 3568 -> 2 (state 1)",
    "task3: state 3570 -> 1 (state 0)",
    "grapple3: 6623 state 0 -> 1 ",
    "task3: broadcast 0x1D object 70230 ",
    "grapple3: 6623 noise (dialog ",
    "task3: broadcast 0x1E object 70230 ",
    # Reel onto the upper landing itself. The invisible guard fence used
    # to catch this hook instead of the solid floor behind it.
    "grapple3: hook holds 1 at ",
    "grapple3: 6623 grapple 2 -> 4 ",
    "grapple3: 6623 grapple 4 -> 5 ",
    "grapple3: 6623 grapple 5 -> 1 ",
    "grapple3: 6623 attached to 1 at ",
    "task3: broadcast 0x1D object 70229 ",
    "task3: broadcast 0x1D object 68927 ",
    "exec 3571 [4] 52 dialog",
    "exec 3572 [7] 39 remove",
    "task3: state 3570 -> 2 (state 1)",
    "task3: state 3573 -> 1 (state 0)",
    "task3: state 3573 -> 2 (state 1)",
    "task3: state 3576 -> 1 (state 0)",
)
THIEFNET = (
    "flow: world 23 c_ext loaded ",
    "task3: state 3585 -> 2 (state 1)",
    "task3: state 3587 -> 1 (state 0)",
    "flow: transition to world 29 requested (point 68950,",
    "flow: world 29 c_hall_b loaded ",
    "task3: state 3587 -> 2 (state 1)",
    "task3: state 3589 -> 1 (state 0)",
    "exec 3590 [20] 1E chkptasks",
    "task3: state 3589 -> 2 (state 1)",
    "task3: state 3591 -> 1 (state 0)",
    *key_transfer(76130),
    *key_transfer(76130),
    *key_transfer(76131),
    *key_transfer(76131),
    "task3: broadcast 0x10 object 68951 ",
    "task3: broadcast 0x4A object 74225 ",
    "task3: state 3591 -> 2 (state 1)",
    "task3: state 3594 -> 1 (state 0)",
    "task3: state 3594 -> 2 (state 1)",
    "task3: state 3596 -> 1 (state 0)",
    "exec 3595 [17] 68 exit",
    "flow: transition to world 23 requested (point 68957,",
    "flow: world 23 c_ext loaded ",
    "task3: state 3591 -> 2 (state -1)",
    "task3: state 3594 -> 2 (state -1)",
    "task3: state 3596 -> 1 (state -1)",
    "exec 3597 [1] ",
    # Wait through the exterior handoff. The hint follows the new task's first call.
    "exec 3597 [73] 1E chkptasks",
    "task3: state 3596 -> 2 (state 1)",
    "task3: state 3598 -> 1 (state 0)",
    "exec 3599 [3] 15 vcall15",
    "exec 3597 [116] 60 hint",
    "route: player 24 current ",
)
WEBCAM = (
    "flow: world 28 c_hall_a loaded ",
    "task3: state 3578 -> 1 (state -1)",
    *(("task3: broadcast 0x4B object 78460 ",) * 3),
    *(("task3: broadcast 0x10 object 74216 ",) * 2),
    "task3: broadcast 0x10 object 78387 ",
    *key_transfer(76132),
    "task3: broadcast 0x10 object 78387 ",
    *key_transfer(76132),
    *(("task3: broadcast 0x10 object 78467 ",) * 2),
    *(("task3: broadcast 0x10 object 78387 ",) * 2),
    *key_transfer(76132),
    *key_transfer(76132),
    "task3: state 3578 -> 2 (state 1)",
    "task3: state 3581 -> 1 (state 0)",
    "task3: state 3581 -> 2 (state 1)",
    "jobend3: job 3540 state 1 ",
    "task3: state 3581 -> 3 (state 2)",
    "jobend3: job 3540 state 8 ",
    "flow: transition to world 23 requested (point 70153,",
    "flow: world 23 c_ext loaded ",
    "task3: state 3581 -> 3 (state -1)",
)

# Same inputs, first takeoff only. The last press cannot start a fourth boost.
JUMP = ("flow: world 28 c_hall_a loaded ", "task3: state 3576 -> 1 (state 0)",
        "jump: oid 25 kind 1 t ", "jump: oid 25 kind 6 t ")
BOOST = (*JUMP, JUMP[-1], JUMP[-1])

BALCONY = (
    "flow: world 28 c_hall_a loaded ",
    "task3: state 3573 -> 1 (state -1)",
    "task3: state 3573 -> 2 (state 1)",
    "task3: state 3576 -> 1 (state 0)",
    "interact 25 starts kind 7 on 68934",
    "interact 25 uses 68934 ",
    "exec 3577 [4] 39 remove",
    "exec 3577 [21] 1E chkptasks",
    "task3: state 3576 -> 2 (state 1)",
    "task3: state 3578 -> 1 (state 0)",
    "exec 3579 [2] 52 dialog",
)

SCENARIOS = {
    "balcony": ("28:3573", 2700, BALCONY),
    "jump": ("28:3573", 184, JUMP),
    "boost": ("28:3573", 184, BOOST),
    "dragon-board": ("23:3788", 9990, DRAGON_BOARD),
    "dragon": ("23:3788", 17090, DRAGON),
    "ice-drop": ("23:3514", 4200, ICE_DROP),
    "battery": ("23:3697", 8450, BATTERY),
    "race": ("23:3680", 11400, RACE),
    "race-retry": ("23:3680", 13300, RACE_RETRY),
    "burst": ("23:3680", 1100, BURST),
    "alarms": ("30:3721", 10700, ALARMS),
    "maze": ("30:3716", 8300, MAZE),
    "crypt": ("23:3667", 3900, CRYPT),
    "treetops": ("26:1809", 21000, TREETOPS),
    "grapple": ("28:3562", 6900, GRAPPLE),
    "heist": ("23:3713", 4940, HEIST),
    "thiefnet": ("23:3585", 12700, THIEFNET),
    "webcam": ("28:3578", 7500, WEBCAM),
    "vases": ("29:3766", 6200, VASES),
    "trapdoor": ("30:3758", 5100, TRAPDOOR),
    "door": ("30:3714", 3495, DOOR),
    "apartment": ("23:3632", 9800, APARTMENT),
    "tsao": ("26:3617", 8200, TSAO),
    "prince": ("29:3489", 5600, PRINCE),
    "bride": ("29:3781", 6800, BRIDE),
}


def dragon_route(tape, usa):
    """The dragon and its head are direct chase targets, not fire= arguments."""
    check_inputs(tape)

    def target(match):
        return match[1] + str(object_id(int(match[2]), usa))

    # Chase uses the raw instance id. Leave the class, frame budgets, stick
    # coordinates, buttons and waittask ids unmodified in both editions.
    return re.sub(r"(?m)^([ \t]*chase[ \t]+0x2F[ \t]+)(\d+)(?=[ \t])", target, tape)


def alarm_route(tape, usa):
    """The tapes use PAL vase IDs. Leave timing and task IDs alone."""
    check_inputs(tape)
    return re.sub(r"(?m)^([ \t]*chase[ \t]+0x6F[ \t]+)(\d+)(?=[ \t])",
                  lambda m: m[1] + str(object_id(int(m[2]), usa)), tape)


def race_route(tape, usa, retry=False):
    """Use the local start light and track curve, keeping the RC car and checkpoint IDs."""
    if usa:
        # The USA countdown releases control on 3681[65] at frame 901
        # rather than 882. Take the uphill corner wide after the bridge.
        tape = tape.replace("\nwait 878\n", "\nwait 897\n")
        tape = tape.replace("LX=0@3500+25", "LX=0@3500+25,LX=215@4752+18")
    steering = "drivepath 69430 915 160 "
    if tape.count("\n" + steering) != 1:
        raise ValueError("Expected the powder-cart steering curve")
    if retry:
        # Brake on the final approach to lose the race, then confirm the
        # restart with Cross. Let the new cart run before checking the pad.
        tape = tape.split("\nwaittask 3680 3 ", 1)[0] + """
input 80 SQUARE@1+40
waitcmd 3681 188 2300 ever
input 320 CROSS@50+3,CROSS@110+3,CROSS@170+3,CROSS@230+3,CROSS@290+3
waitpo 38546 450
wait 360
"""
    # drivepath is our only extra command. It steers with the stick and Cross.
    check_inputs(tape.replace("\n" + steering, "\n# " + steering))
    radius = 3500 if retry else 160
    return tape.replace(steering, f"drivepath {object_id(69430, usa)} 915 {radius} ")


def race_event(line, usa):
    if usa and line == "route: step 4 at frame 880 ":
        return "route: step 4 at frame 899 "
    # The runner, its end shape and the curve have different regional IDs.
    return re.sub(r"\b(69428|69430|89076)\b", lambda m: str(object_id(int(m[1]), usa)), line)


def check_murray(path, start):
    """The job stamp and a current player alone do not prove the pad is working."""
    samples = {}
    frame = -1
    with path.open(encoding="ascii") as stream:
        for line in stream:
            fields = line.split()
            if fields and fields[0] == "F":
                frame = int(fields[1])
            elif start <= frame <= start + 75 and len(fields) == 6 and fields[1] == "26":
                position = tuple(map(float, fields[3:]))
                if not all(map(math.isfinite, position)):
                    raise ValueError("Invalid Murray position")
                samples[frame] = position[:2]
    if len(samples) < 70 or math.dist(samples[min(samples)], samples[max(samples)]) < 40:
        raise ValueError("Murray did not move horizontally after the job stamp")


def ice_tow_trace(lines):
    # The hook kicks the hull down before the tow. A dry miss can also
    # trigger the release alarm, so verify() checks both contact and latch.
    prev = rest = start = release = None
    impact = False
    for line in lines:
        if line.startswith("scpt3: alarm 68739 set"):
            if prev is None:
                raise ValueError("Missing waterline before hook contact")
            start, rest = prev[1], prev[2]
        if start is not None and line.startswith("scpt3: alarm 68743 set"):
            release = prev[0]
            if start - prev[1] < 500 or not impact:
                raise ValueError("Expected a downward hook impact and a westward tow")
        if line.startswith("[water] t ") and " 68704 in 13766: depth " in line:
            fields = line.split()
            t, depth, x, vz = (float(fields[i]) for i in (2, 7, 15, 21))
            if start is not None:
                if not 0 < t - prev[0] < .020 or not 0 < depth < 1:
                    raise ValueError(f"Lost the ice van's waterline: {line.strip()}")
                # Use the splash speed from the water update.
                impact |= vz < -100 and depth > rest
            prev = (t, x, depth)
        yield line
    if release is None or prev[0] - release < 3 or abs(prev[2] - rest) > .05:
        raise ValueError("Missing three seconds of recovery to the pre-hook waterline")


def verify(lines, expected, *, usa=False):
    # Compute this before translating the tuple. The health callbacks themselves
    # use common option numbers and the same task and HUD ids in both editions.
    hits = 40 if expected is DRAGON else 9 if expected is DRAGON_BOARD else 0
    race = expected in (RACE, RACE_RETRY)
    counters = set() if expected is ALARMS else None
    broken = set()
    handoff = None
    receiver = f"task3: broadcast 0x1D object {object_id(74254, usa)} "
    if usa:
        if not hits and not race and expected not in (THIEFNET, WEBCAM, GRAPPLE, BURST, ALARMS, MAZE, CRYPT):
            raise ValueError("This mission requires the PAL recording")
        if expected is DRAGON:
            expected = DRAGON_USA
        if race:
            expected = tuple(race_event(e, True) for e in expected)
        elif expected not in (BURST, MAZE, ALARMS, CRYPT):
            expected = tuple(board_event(e, True) for e in expected)
    # For the dragon, input ends during the job handoff. Require the subsequent movie and menu load.
    complete = "route: completed at frame "
    trailer = () if complete in expected else (complete,)
    disc = () if usa else ("disc: Europe v1.00 (SCES-53409)",)
    pending = iter((*disc, "save: none", *expected, *trailer))
    goal = next(pending)
    # The HUD initializes once. Each accepted strike then needs its own
    # update, with no doubled damage or extra hits hidden between milestones.
    health = iter((DRAGON_HIT[1],) + DRAGON_HIT * hits) if hits else None
    rescue_launch = None
    unlocked = set()
    entered = False
    first_jump = True
    if expected is ICE_DROP:
        lines = ice_tow_trace(lines)
    for line in lines:
        # 2509[23] waits for Penelope to land before [24] attaches her.
        # The old placement shortcut executed both in the same frame.
        if hits == 40 and line.startswith("scpt3: frame "):
            step = re.match(r"scpt3: frame (\d+) exec 2509 \[(23|24)\] ", line)
            if step and step[2] == "23":
                rescue_launch = int(step[1])
            elif step and (rescue_launch is None or int(step[1]) <= rescue_launch):
                raise ValueError(f"Penelope skipped the rescue jump: {line.strip()}")
        if usa and line.startswith("disc: ") and not line.startswith("disc: USA (SCUS-97464)"):
            raise ValueError(f"Unexpected disc: {line.strip()}")
        if line.startswith("route:") and re.search(r"fail|timeout|unknown|invalid|bad line", line):
            raise ValueError(line.strip())
        # Only the recorded transition or deliberate powder-cart retry may reset in place.
        if ("reset in place" in line or re.match(r"jobend3: job \d+ state [5-9] ", line)) and not (
                goal and line.startswith(goal)):
            raise ValueError(line.strip())
        event = re.sub(r"^scpt3: frame \d+ ", "", line)
        event = re.sub(r"^route: step \d+'s player (\d+) current ", r"route: player \1 current ", event)
        if race and goal == "route: player 26 current " and event.startswith(goal):
            handoff = int(re.search(r"\(frame (\d+) ", event)[1])
        if counters is not None:
            completed = re.match(r"task3: state (\d+) -> 2 \(state 1\)", event)
            if completed and int(completed[1]) in ALARM_TASKS:
                task = int(completed[1])
                if task in broken or goal != ALARM_CLEAR:
                    raise ValueError(f"Unexpected alarm completion: {event.strip()}")
                broken.add(task)
            if event.startswith(ALARM_CLEAR) and broken != ALARM_TASKS:
                raise ValueError(f"Unbroken alarms: {sorted(ALARM_TASKS - broken)}")
            if event.startswith("taskcounter 3753:"):
                counter = re.search(r"lists 0 / 30 \(first 3723\), done (\d+) \(shown list (\d+)\), open (\d+)", event)
                if not counter:
                    raise ValueError(f"Truncated alarm counter: {event.strip()}")
                done, shown, remaining = map(int, counter.groups())
                if done or shown or remaining or counters or broken:
                    if done != shown or shown + remaining != 30 or shown != len(broken):
                        raise ValueError(f"Alarm tasks out of sync: {event.strip()}")
                    counters.add(shown)
        if health is not None and event.startswith(DRAGON_HIT):
            callback = next(health, None)
            if not callback or not event.startswith(callback):
                raise ValueError(f"Unexpected dragon health event: {event.strip()}")
        event = re.sub(r"^interact t [0-9.]+: ", "interact ", event)
        event = re.sub(r"^photo 24: frame \d+ t [0-9.]+ ", "", event)
        event = re.sub(r"^(pathstep: actor 31 )t [0-9.]+ ", r"\1", event)
        event = re.sub(r"^booty 9991 (?:0x)?[0-9a-fA-F]+: ", "booty 9991: ", event)
        if expected in (JUMP, BOOST) and first_jump and event.startswith("jump: oid 25 "):
            if goal == "route: completed at frame " and event.startswith(JUMP[-2]):
                first_jump = False
            elif not goal or not goal.startswith("jump: ") or not event.startswith(goal):
                raise ValueError(f"Unexpected takeoff or boost: {event.strip()}")
        if goal and event.startswith(goal):
            if goal == receiver:
                match = re.match(r"(?:0x)?([0-9a-fA-F]+) ", event[len(goal):])
                address = int(match[1], 16) if match else 0
                if not address or address in unlocked:
                    raise ValueError(f"Missing or repeated key receiver: {event.strip()}")
                unlocked.add(address)
            entered |= goal.startswith("flow: world ")
            goal = next(pending, None)
        elif line.startswith("flow: world ") or (entered and line.startswith("flow: transition to world ")):
            raise ValueError(f"Unexpected world change: {line.strip()}")
    if goal:
        raise ValueError(f"Missing event: {goal}")
    if health is not None and next(health, None):
        raise ValueError(f"Expected the initial health display and {hits} dragon hit/update pairs")
    if counters is not None and counters != set(range(31)):
        raise ValueError(f"Incomplete alarm counter progression: {sorted(counters)}")
    return handoff


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    parser.add_argument("scenario", choices=SCENARIOS)
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    data = args.data.resolve(strict=True)
    usa = (data / "SCUS_974.64").is_file()
    if usa:
        if args.scenario not in ("thiefnet", "webcam", "grapple", "dragon", "dragon-board", "race",
                                 "race-retry", "burst", "maze", "alarms", "crypt") or (data / "SCES_534.09").is_file():
            parser.error("Use a separate USA installation for a supported route")
        if hashlib.sha1((data / "SCUS_974.64").read_bytes()).hexdigest() != "5941b7877e6bf5dfb8acb2d04a3c5059367f385b":
            parser.error("Expected the retail Sly 3 USA boot file")
    elif not (data / "SCES_534.09").is_file():
        parser.error("Expected an extracted Sly 3 Europe installation")
    region = "USA" if usa else "PAL"
    checkpoint, frames, expected = SCENARIOS[args.scenario]
    print(f"{region} {checkpoint}, SHA256 {hashlib.sha256(exe.read_bytes()).hexdigest()}", flush=True)
    with tempfile.TemporaryDirectory(prefix="sly3-china-") as directory:
        root = Path(directory)
        route = HERE / ("jump.route" if args.scenario == "boost" else f"{args.scenario}.route")
        if usa and args.scenario in ("dragon", "dragon-board"):
            # The US dialogue holds the first jump 197 frames longer. Keep
            # the same post-route margin, with the local fireball timing.
            frames += 197
            route = HERE / f"{args.scenario}-usa.route"
        elif usa and args.scenario == "alarms":
            # The US car is released 12 frames earlier. It needs a shorter
            # approach to the southwest vase and different final turns.
            route = HERE / "alarms-usa.route"
        if args.scenario == "race-retry":
            route = HERE / "race.route"
        if (usa and args.scenario != "crypt") or args.scenario in ("dragon", "dragon-board", "race", "race-retry", "alarms"):
            tape = route.read_text(encoding="ascii")
            if args.scenario in ("race", "race-retry"):
                targets = race_route(tape, usa, retry=args.scenario == "race-retry")
            elif args.scenario in ("dragon", "dragon-board"):
                targets = dragon_route(tape, usa)
            elif args.scenario == "alarms":
                targets = alarm_route(tape, usa)
            else:
                targets = fire_targets(tape, usa)
            route = root / route.name
            route.write_text(targets, encoding="ascii")
        env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE_"))}
        env.update(HOME=directory, XDG_CONFIG_HOME=directory, XDG_DATA_HOME=directory, XDG_CACHE_HOME=directory)
        env.update(LOCALAPPDATA=directory, APPDATA=directory, SDL_AUDIODRIVER="dummy",
                   SLY2N_ROUTE=f"{route}@0", SLY2N_RANDSEED="100", SLY2N_FASTDIALOG="1",
                   SLY2N_TRANSLOG="1", SLY3_TASKPRINT="1", SLY3_SCPTPRINT="1", SLY3_JOBENDPRINT="1",
                   SLY2N_AUTOSAVEDIR=str(root / "writes"), SAFEHOUSE_CRASH_DIR=str(root / "crash"))
        if args.scenario == "balcony":
            env.update(SLY3_GADGETS="1", SLY2N_INTERPRINT="1")
        elif args.scenario in ("jump", "boost"):
            env["SLY2N_JUMPPRINT"] = "25"
            if args.scenario == "boost":
                # Populate the temporary profile only. Item 11 is passive.
                env["SLY3_GADGETS"] = "1"
        elif args.scenario == "grapple":
            # The isolated checkpoint lacks the player's slot assignments.
            env.update(SLY3_GADGETSLOTS="13", SLY3_GRAPPLEPRINT="1", SLY3_BCASTPRINT="1")
        elif args.scenario in ("race", "race-retry"):
            env.update(SLY2N_DRIVECOAST="1.25", SLY3_RACERPRINT="1", SLY3_RCPRINT="1", SLY3_DUMPOIDS=",26,")
        elif args.scenario == "alarms":
            env["SLY3_COUNTERPRINT"] = "1"
        elif args.scenario == "ice-drop":
            env.update(SLY2_LANGUAGE="dutch", SLY2_WATER="1", SLY2N_HITDEBUG="1", SLY3_ALARMPRINT="1")
        elif args.scenario == "battery":
            env.update(SLY3_BCASTPRINT="1", SLY2N_BOOTYPRINT="1")
        elif args.scenario in ("dragon", "dragon-board"):
            env.update(SLY3_BCASTPRINT="1", SLY2N_OPTWATCH="2297,1152")
        elif args.scenario in ("webcam", "thiefnet"):
            env.update(SLY3_BCASTPRINT="1", SLY2N_OPTWATCH="2309,2310,2311",
                       SLY2_LANGUAGE="english" if usa else "dutch")
        elif args.scenario in ("door", "heist", "maze", "burst"):
            env.update(SLY3_PATHPRINT="1", SLY3_RCPRINT="1")
            if args.scenario == "burst":
                env["SLY2N_MARKERPRINT"] = "1"
        elif args.scenario == "vases":
            env["SLY2N_INTERPRINT"] = "1"
        elif args.scenario in ("tsao", "treetops"):
            env["SLY2N_HITDEBUG"] = "1"
        elif args.scenario == "prince":
            env["SLY2N_PHOTOPRINT"] = "1"
        command = [exe, "--data-dir", data, "--user-dir", root, "--frames", str(frames),
                   "--headless", "--fixed-dt", "--no-mod-packages", "--world", checkpoint]
        if args.scenario == "race":
            command.extend(["--frame-dump", "murray.txt"])
        with subprocess.Popen(command, cwd=root, env=env, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, text=True, errors="replace") as game:
            try:
                handoff = verify(game.stdout, expected, usa=usa)
            except BaseException:
                game.kill()
                raise
            if game.wait():
                raise SystemExit(f"Game exited with code {game.returncode}")
        if args.scenario == "race":
            check_murray(root / "murray.txt", handoff)
    print(f"Passed {region} {args.scenario} from {checkpoint}")


if __name__ == "__main__":
    main()
