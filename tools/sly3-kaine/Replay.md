# Kaine Island replay coverage

Each replay starts at a checkpoint in a fresh temporary profile. A passing replay
only covers its segment. The table follows the mission order shared by the retail
PAL and USA data. A dash means this verifier has no recording for the segment.

To check the extracted files without running the game, use
`python -B tools/sly3-kaine/verify-chain.py $pal $usa`. This checks the 87 tasks
from 1841 through 4568, their 99 links, and 39 checkpoint assignments against
the actual checkpoint objects. Each of the five worlds carries the shared task
graph. In particular, both vault introductions use point 16367 in world 37,
with the Gauntlet in world 38 between them. The 14 turret tasks can finish in
any order before 4455. This data check cannot establish playability.

Run one scenario at a time with an extracted installation of the matching region.

```powershell
python -B tools/sly3-kaine/verify-kaine.py $game $pal rescue
python -B tools/sly3-kaine/verify-kaine.py $game $usa rescue
python -B tools/sly3-kaine/verify-kaine.py $game $pal rescue-talk
python -B tools/sly3-kaine/verify-kaine.py $game $pal gauntlet-sixth --save $palParagliderSlot
python -B tools/sly3-kaine/verify-kaine.py $game $usa vault-keys
python -B tools/sly3-kaine/verify-kaine.py $game $usa credits
```

| Start | Segment and next checkpoint | Scenario | Region |
|---|---|---|---|
| 35:1841 | Free Sly, fight 4354, then 4367 through the handoff to 1842 | `rescue` | Both |
| 35:4367 | Carmelita's four replies, release of the Dr. M proxy, 1842 | `rescue-talk` | Both |
| 35:1842 | Shark group 1, gather 4377, attack 4379, then 4381 | `shark-first` via `verify-controls.py` | PAL |
| 35:4381 | Shark group 2 through 4385 | `shark-second` | PAL |
| 35:4385 | Shark group 3 through 4389 | `shark-third` | PAL |
| 35:4389 | Shark group 4, handoff to 1843, arrival at 36:4398 | `shark-fourth` | PAL |
| 35:1843 | Dive into world 36 at 15835, tunnel 4403, boss 4405/4408, finish 4411, return to 35 at 15964 | `tunnel-stick` via `verify-controls.py` | Both |
| 35:1844 | Three car stages 4418, 4424, 4429 and their jumps, finish 4434 | `bump-charge-jump` via `verify-bump-jump.py` | Both |
| 35:1845 | Turrets 4438, then 4455 | `air-towers` via `verify-air-route.py` | Both |
| 35:4457 | Collect 20 bird takedowns, then 4463 | `air-birds` via `verify-airfight.py` | Both |
| 35:4463 | Fight the flying beast through 4469 | `air-boss` via `verify-airfight.py` | Both |
| 35:4471 | Paraglider landing, 4475, flight completion and entrance to world 37 | `air-landing` via `verify-air-landing.py` | PAL with save |
| 37:1846 | Gauntlet introduction in the vault, then world 38 at 16184 | `vault-opening` via `verify-vault.py` | PAL |
| 38:4480 | First six shrines through 4493 | `gauntlet-sixth` | PAL with save |
| 38:4493 | Seventh shrine through 4495 | `gauntlet-seventh` | Both |
| 38:4495 | Eighth shrine through 4497 | `gauntlet-eighth` | PAL with save |
| 38:4497 | Ninth shrine through 4499 | `gauntlet-ninth-hooks` | Both |
| 38:4499 | Tenth shrine and rails through 4501/4504, return to 37:1847 at 16367 | `gauntlet-tenth-hooks` | Both |
| 37:1847 | Vault brawl 4515 and 4516/4518 with one retry per wave, then 4519 through 4521 | `vault-waves` via `verify-vault.py` | PAL |
| 37:4519 | Final wave 4521 and first key, through 4527 | `vault-delivery` | Both |
| 37:4523 | All four keys on stand 4, 4538, then 39:1848 at 9836 | `vault-keys` | Both |
| 39:1848 | Sly vs. Dr. M 4550, Carmelita 4560, ending, credits and menu | `credits` | Both |

The two rescue recordings use different controller timings. Both check that
Carmelita takes damage, crosses the platforms and fires on the beast after its
jump. The verifier checks the beast's movement and landing during the fight,
the dialogue and the handoff to 1842. Use the separate `rescue-talk` replay
for the camera and visibility checks.

The first shark replay steers around the mines placed ahead of the shark.
It requires both rider handoffs and a fresh L3 ping at the second target.
The remaining groups start from their own checkpoints.

The tunnel replay uses the left stick for the dive and checks a death and retry at 4408.
The landing and Gauntlet replays marked **PAL with save** copy a PAL slot with the paraglider purchased.
The original `gauntlet-ninth` and `gauntlet-tenth` recordings have different hook
timings. `gauntlet-exit` starts at 38:4501 for the rail section alone.

For the vault, check the outer stands in order 0, 2, 3, 1 and delivery to the
central stand 4 each time. `vault-return` checks returning the first key to
its own stand. `vault-revisit` checks that the central key cannot be picked
up while the script consumes it. `vault-first` and `vault-exit` isolate the first
delivery and the world transition respectively.

The final fight requires three hook grabs and twenty hits from Sly. Dr. M stays at 10 HP for the last hit before the handoff to Carmelita. Her six shots must register before the ending can start.

The graphics driver must be available for `rescue-talk` and `credits`. The
headless `boss` control uses the same fight inputs and requires the movies
to be skipped. Only `credits` requires playback of both movies through the
return to the main menu.
