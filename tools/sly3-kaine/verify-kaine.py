"""Run a PAL Kaine finale controller replay in a clean temporary profile."""

from pathlib import Path
import runpy


HERE = Path(__file__).resolve().parent
replay = runpy.run_path(str(HERE.parent / "sly3-pal" / "replay.py"))
check_inputs = replay["check_inputs"]
verify = replay["verify"]

VAULT_EXIT = (
    "flow: world 37 m_vault loaded ",
    "task3: state 4538 -> 1 (state 0)",
    "exec 4542 [113] 1E chkptasks",
    "task3: state 4538 -> 2 (state 1)",
    "task3: state 1848 -> 1 (state 0)",
    "jobend3: job 4505 state 1 ",
    "task3: state 4538 -> 3 (state 2)",
    "jobend3: job 4505 state 8 ",
    "flow: transition to world 39 requested (point 9836,",
    "flow: world 39 m_boss loaded ",
    "task3: state 1848 -> 1 (state -1)",
)

VAULT_DELIVERY = (
    "flow: world 37 m_vault loaded ",
    "task3: state 4519 -> 1 (state 0)",
    "task3: state 4519 -> 2 (state 1)",
    "task3: state 4521 -> 1 (state 0)",
    "exec 4522 [3] 52 dialog",
    "exec 4522 [7] 52 dialog",
    "exec 4522 [11] 52 dialog",
    "task3: state 4521 -> 2 (state 1)",
    "task3: state 4523 -> 1 (state 0)",
    "booty: 25 uses stand 16255 (id 0): carried -1, on it 10069 ",
    "task3: state 4523 -> 2 (state 1)",
    "task3: state 4526 -> 1 (state 0)",
    "booty: 25 uses stand 24740 (id 4): carried 10069, on it -1 ",
    "task3: state 4526 -> 2 (state 1)",
    "task3: state 4527 -> 1 (state 0)",
    "exec 4528 [2] 15 vcall15",
)

RAIL_HOPS = ("task3: broadcast 0x1D object 16218 ", "task3: broadcast 0x1E object 16218 ") * 8
GAUNTLET_EXIT = (
    "flow: world 38 m_gauntlet loaded ",
    "task3: state 4501 -> 1 (state 0)",
    "exec 4502 [40] 17 startscpt",
    *RAIL_HOPS,
    "task3: broadcast 0x1D object 16606 ",
    "exec 4503 [17] 52 dialog",
    "task3: broadcast 0x1E object 16606 ",
    *RAIL_HOPS,
    "task3: broadcast 0x1D object 16605 ",
    "task3: state 4501 -> 2 (state 1)",
    "task3: state 4504 -> 1 (state 0)",
    "exec 2328 [5] 52 dialog",
    "exec 2328 [20] 1E chkptasks",
    "task3: state 4504 -> 2 (state 1)",
    "task3: state 1847 -> 1 (state 0)",
    "jobend3: job 4479 state 1 ",
    "jobend3: job 4479 state 8 ",
    "flow: transition to world 37 requested (point 16367,",
    "flow: world 37 m_vault loaded ",
    "task3: state 1847 -> 1 (state -1)",
)

SCENARIOS = {
    "gauntlet-exit": ("38:4501", 3900, dict(SLY2_LANGUAGE="dutch", SLY3_BCASTPRINT="1"), GAUNTLET_EXIT),
    "vault-delivery": ("37:4519", 9300, dict(SLY2_LANGUAGE="dutch", SLY2N_BOOTYPRINT="1"), VAULT_DELIVERY),
    "vault-exit": ("37:4538", 3250, dict(SLY2_LANGUAGE="dutch"), VAULT_EXIT),
}


if __name__ == "__main__":
    replay["run"](HERE, SCENARIOS, verify, __doc__)
