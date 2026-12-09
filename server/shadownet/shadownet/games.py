"""The games, their default speedrun categories and the Hackpack arcades.

Boards are rows in the database (admins can add / change / delete them); these are only the defaults seeded on
first start. Plausibility limits: a speedrun time below min_value (ms) or a score above max_value is refused. The
speedrun minimums are deliberately far below any plausible run; tune them with PUT /v1/admin/boards/{id}.
"""

from __future__ import annotations

GAMES: dict[str, str] = {
    "sly1": "Sly Cooper and the Thievius Raccoonus",
    "sly2": "Sly 2: Band of Thieves",
    "sly3": "Sly 3: Honor Among Thieves",
    "hackpack": "Bentley's Hackpack",
    "sly4": "Sly Cooper: Thieves in Time",
}

MIN = 60 * 1000
HOUR = 60 * MIN

# (board id, game, title, min ms, max ms)
SPEEDRUN_BOARDS: list[tuple[str, str, str, int, int]] = [
    ("sly1.any", "sly1", "Any%", 20 * MIN, 100 * HOUR),
    ("sly1.100", "sly1", "100%", 60 * MIN, 100 * HOUR),
    ("sly1.all-keys", "sly1", "All Keys", 40 * MIN, 100 * HOUR),
    ("sly2.any", "sly2", "Any%", 40 * MIN, 100 * HOUR),
    ("sly2.100", "sly2", "100%", 90 * MIN, 100 * HOUR),
    ("sly3.any", "sly3", "Any%", 40 * MIN, 100 * HOUR),
    ("sly3.100", "sly3", "100%", 90 * MIN, 100 * HOUR),
    ("hackpack.any", "hackpack", "Any%", 5 * MIN, 100 * HOUR),
    ("hackpack.100", "hackpack", "100%", 15 * MIN, 100 * HOUR),
    ("sly4.any", "sly4", "Any%", 60 * MIN, 100 * HOUR),
    ("sly4.100", "sly4", "100%", 120 * MIN, 100 * HOUR),
]

# Bentley's Hackpack: one score board per arcade stage, like the original's local boards
# (Bentley-Release/game/arcade.cpp keys them by the stage's level name). Created on the first valid submission.
HACKPACK_ARCADES: dict[str, str] = {
    "SparkRunner": "Spark Runner",
    "SystemCracker": "System Cracker",
    "AlterEgo": "Alter Ego",
}
HACKPACK_MAX_STAGES_PER_ARCADE = 24  # the 6 x 4 cabinet grid
HACKPACK_DEFAULT_MAX_SCORE = 10_000_000

# Trophies (GET/PUT /v1/trophies/{game}): the games that have a trophy set and its size (ids 0..count-1, the PS3
# trophy ids of the original's set). Earliest plausible unlock time: SafeHouse did not exist before 2026.
TROPHY_GAMES: dict[str, int] = {
    "hackpack": 15,   # NPWR04194_00 (no platinum)
    "sly4": 50,       # NPWR03581_00 (id 0 is the platinum)
}
TROPHY_MIN_TIME = 1767225600  # 2026-01-01 00:00 UTC

PLATFORMS = ("linux", "windows", "macos", "android", "ios", "switch", "quest", "steamframe", "steamdeck", "other")


def hackpack_board_id(arcade: str, stage: str) -> str:
    return f"hackpack.{arcade}.{stage}"
