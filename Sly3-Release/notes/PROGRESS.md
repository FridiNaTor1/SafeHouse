# Sly 3 campaign progress

Windows x64 verification for the European v1.00 (`SCES-53409`) and USA (`SCUS-97464`) retail discs. Both install from the player’s ISO and boot from extracted data. The remaining campaign checks resume from original checkpoints and verified saves.

The first per-map baseline was recorded on **2026-12-03** at `ff8c3bf`. The unmodified `v0.3.157` release is the build reference. It built on Windows x64 and its extractor accepted the tested USA disc. Comparable map-by-map results start with the ledger below. [Detailed runtime evidence](Sly3-Release/STATUS.md#pal-and-usa-campaign-verification)

## Windows downloads

[Sly 3 PAL and USA installer](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-pal-usa-abfac6f/SafeHouse-Launcher-Windows-x86_64-Setup.exe) · [Portable ZIP](https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-pal-usa-abfac6f/SafeHouse-Launcher-Windows-x86_64-Portable.zip) · [Release notes and checksums](https://github.com/Mr-Shakos/SafeHouse/releases/tag/sly3-pal-usa-abfac6f)

The Windows x64 build at `abfac6f` fixes a crash when switching playable characters. It includes the crocodile feeding trigger, both Lemonade Bar assists and the Grapple-Cam recovery fix for both editions. Use your own game disc. Windows may show a publisher warning for the project's self-signed installer. The launcher, other games and SlyForge components match the R2 bundle.

## Shared campaign map coverage

| Retail edition | Maps loaded by the native runtime | Matching progression tables |
| --- | ---: | ---: |
| Europe v1.00 (PAL) | 38/38 (100%) | 38/38 |
| USA | 38/38 (100%) | 38/38 |

Both editions use the same campaign code. The comparison covers the Hazard Room, Venice, Outback, Holland, China, Pirates and Kaine. The Prelude and finale share one map, `m_ext`. The additional `dvd_menu` table also matches. The runtime selects four edition-specific object numbers for the third Venice painting, Murray's boarding path, the RC hook and the tank turret in Holland.

The counts use existing map loads and a [comparison of both installations](Sly3-Release/STATUS.md#regional-object-references). The blue and green bars show the share of playable maps that load in each chapter. The orange bar tracks the project checklist.

## Implementation and gameplay progress

**Legend** · 🟧 Implementation · 🟦 PAL map coverage · 🟩 USA map coverage

```mermaid
---
config:
  xyChart:
    width: 860
    height: 658
    xAxis:
      labelFontSize: 13
  themeVariables:
    xyChart:
      plotColorPalette: '#d47627, #416dce, #14826e'
  themeCSS: |
    .bar-plot-0 rect:not(:first-child),
    .bar-plot-1 rect:nth-of-type(odd),
    .bar-plot-2 rect:first-child,
    .bar-plot-2 rect:nth-of-type(even) { display: none; }
---
xychart-beta horizontal
    x-axis ["Implementation · 100%", "Overall · PAL 100%", "Overall · USA 100%", "Prelude · PAL 100%", "Prelude · USA 100%", "Hazard Room · PAL 100%", "Hazard Room · USA 100%", "Venice · PAL 100%", "Venice · USA 100%", "Outback · PAL 100%", "Outback · USA 100%", "Holland · PAL 100%", "Holland · USA 100%", "China · PAL 100%", "China · USA 100%", "Pirates · PAL 100%", "Pirates · USA 100%", "Kaine finale · PAL 100%", "Kaine finale · USA 100%"]
    y-axis "Progress (%)" 0 --> 100
    bar [100, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]
    bar [0, 100, 0, 100, 0, 100, 0, 100, 0, 100, 0, 100, 0, 100, 0, 100, 0, 100, 0]
    bar [0, 0, 100, 0, 100, 0, 100, 0, 100, 0, 100, 0, 100, 0, 100, 0, 100, 0, 100]
```

## Recorded gameplay scores

These scores track mission checks and playtest sign-offs separately from the map coverage above. Both editions finished the Penelope escort, the ninth shrine and the fight through the first vault delivery from their original checkpoints. A continuous USA campaign run remains open.

| Chapter | PAL | USA |
| --- | ---: | ---: |
| **Overall** | **100%** | **64%** |
| Prelude | 100% | 100% |
| Hazard Room | 100% | 100% |
| Venice | 100% | 100% |
| Outback | 100% | 71% |
| Holland | 100% | 63% |
| China | 100% | 40% |
| Pirates | 100% | 50% |
| Kaine finale | 100% | 56% |

Episode gameplay percentages are the rounded averages of their map scores. The PAL and USA totals average the individual map entries, with separate entries for the Prelude and finale uses of `m_ext`. Menu records sit outside the totals.

The owner signed off Prelude, Hazard Room and Venice in both editions. On December 13 the owner also confirmed 100% for Outback and Holland on PAL. Native replay notes below describe their own test coverage separately.

## Implementation milestones

**7 of 7 implementation milestones accepted (100%).** The project owner signed off the Windows x64 implementation scope on 2026-12-20. Each milestone carries equal weight. [Gameplay verification](#recorded-gameplay-scores) is tracked separately for each disc.

| Milestone | State | Completion evidence |
| --- | --- | --- |
| Disc recognition and installation gate | Complete | SafeHouse checks the retail serial and revision for PAL v1.00 and USA and recognizes the listed unsupported regional discs and demos. |
| Retail-data extraction and native launch | Complete | Both retail editions extract locally and the launcher starts the Windows runtime from the installed files. |
| Regional runtime and world loading | Complete | The native Windows runtime loads every playable world from both regional installations. |
| Save and resume infrastructure | Complete | Game-created saves have survived a cold restart and restored mission progress on both editions. |
| Windows build and launcher delivery | Complete | The Windows x64 build and the launcher installation, startup, and update smoke checks pass. |
| Campaign missions and transitions | Accepted | PAL and USA replays completed the escort, delivered all four distinct vault keys and entered the next map. Separate checkpoint runs reached the ending. |
| Presentation, controls and performance | Accepted | The owner confirmed physical controller and mouse-wheel input. Lift conversation replays passed on Vulkan in both editions. Automated checks covered rendering, input, rumble, simulated audio and frame scheduling. |

The [campaign checks](Sly3-Release/STATUS.md#campaign-checks) document the remaining test gaps. Penelope still makes one abrupt move below the gallery during the long escort. Both editions finish the job.

## Gameplay and release checks

**Goal.** A player can install either retail edition from their ISO, start it natively from SafeHouse, play every required mission through the credits, and resume game-created saves. Builds and pull requests contain code and documentation. Extracted game files stay local.

Keep fixes in the shared runtime. Use edition-specific object lookups when the retail data differs. Track mission outcomes and transitions separately for each disc.

1. **Fix progression and state first.** Work in campaign order and tackle shared defects once in the common runtime. Start with character health and mission retries, then required interactions, objectives, cutscene handoffs and save or resume failures. Use the affected task or checkpoint to reproduce each defect and verify its fix on PAL.
2. **Finish control and presentation reports.** Prioritize anything that hides an objective, blocks a controller or keyboard action, or makes a required encounter hard to read. The open reports below track input prompts, camera, HUD, dialogue, visual effects and audio. Compare shared fixes with an adjacent scene, and keep the existing Sly 2 behavior covered where code is shared.
3. **Complete the remaining campaign gates.** The PAL Pirates and finale checkpoint runs have reached 80%. Check remaining gaps between checkpoints during ordinary play. Keep the remaining USA checks separate. Carry forward verification for maps at 80% or higher and the recorded save and resume results. Exercise ordinary mission triggers, retries and exits. Check the remaining maps’ graphics, audio and input at normal speed.
4. **Verify the shipped build.** Build and package Windows x64, install from both retail ISOs into separate edition directories, and launch from SafeHouse with the ISO removed after extraction. Check unsupported disc recognition, the audio and input settings, and the Sly 2 PAL and USA launch regression. Record the verified build and results in this ledger.

Use the shortest replay that proves each fix. Keep full captures and logs local and report the first failed condition with its map, task and region. Update map percentages only when the corresponding verification gate passes.

## How to read the score

Each cell is **baseline → current**. The baseline stays fixed. The score is the highest consecutive verification step supported by evidence for that edition, except for the documented PAL status overrides for China, Pirates and the Kaine finale. Existing save and resume results apply to every map on PAL and USA.

| Score | Evidence required |
| ---: | --- |
| 0% | No qualifying run has been recorded in this ledger. |
| 20% | The native Windows build loads the authored map from extracted retail data. |
| 40% | Normal input completes an authored objective or advances an authored sequence. |
| 60% | A completion and original exit are recorded, and a later gameplay change still needs a matching replay or the evidence covers only part of the map's route. |
| 80% | The required map objectives and original exit or story transition are verified for the edition. |
| 100% | The map passes on the ordinary campaign route, with the applicable graphics, audio and input checks at normal speed. |

An isolated checkpoint can prove loading or a specific objective. A map completion needs the preceding authored sequence verified as well. A dash in the evidence column indicates that the ledger has no result for that map. The scores track test coverage, and the time remaining depends on the defects each test reveals.

## Level-by-level verification

The PAL and USA retail world tables contain the same 40 IDs. `m_ext` is shared by the Prelude and the Kaine finale, so the two story passages are scored independently. The entry for `sampler_menu` records its place in the table.

### Prelude

| World ID | Native map | PAL v1.00 | USA | Latest evidence |
| ---: | --- | ---: | ---: | --- |
| 35 | `m_ext` | 80% → 100% | 80% → 100% | Original exit and cold resume of the completed Prelude on both discs. Both editions played the restored spring-pad animation and reached the factory roof in the same replay. |

### Hazard Room

| World ID | Native map | PAL v1.00 | USA | Latest evidence |
| ---: | --- | ---: | ---: | --- |
| 2 | `i_trainer` | 60% → 100% | 60% → 100% | The owner set both editions to 100%. Prior native replays completed both lessons, returned to episode selection and reopened both completed lessons from their own autosave. The restored L3 waypoint and next Navigation trigger were also verified on both discs. |

### Venice

| World ID | Native map | PAL v1.00 | USA | Latest evidence |
| ---: | --- | ---: | ---: | --- |
| 3 | `v_ext` | 40% → 100% | 40% → 100% | Both editions finished and cold resumed the Venice jobs through Aboriginal Ball. Each continued from its own autosave through the complete opera heist, defeated Octavio and started Outback after reopening the resulting autosave. |
| 4 | `v_canal` | 80% → 100% | 80% → 100% | Both editions cold resumed their own Recon saves, defeated all three boats with damage and gun heat active and returned to Venice through the original exit. The Windows runtime `037C8C46` ran both replays with ordinary controller input, fixed simulation steps and accelerated dialogue. Each new mission autosave cold resumed with the three boats and mission complete, and the save bytes matched. |
| 5 | `v_apt` | 40% → 100% | 40% → 100% | Both editions passed all three password gates, opened all three safes and escaped from their Into the Depths autosaves. The original Guard Duty autosaves reopened with the job complete. |
| 6 | `v_gauntlet` | 80% → 100% | 40% → 100% | Both editions finished Into the Depths from their Octavio autosaves and cold resumed in Venice. In USA, the original scene started after Sly took out all three guards. The same run passed the third timed door, finished the final fight and saved with the next Day Two objective active. |
| 7 | `v_interpol` | 80% → 100% | 80% → 100% | Both original Interpol escapes continued into the chase and produced a Recon autosave that was reopened. Isolated dial replays opened the lock with PAL keyboard and USA mouse bindings. The original controller rotation still opened the dial. |

### Outback

| World ID | Native map | PAL v1.00 | USA | Latest evidence |
| ---: | --- | ---: | ---: | --- |
| 8 | `o_ext` | 40% → 100% | 40% → 60% | Both editions reached the end of Search for the Guru, passed the stockade and cleared all four drills. PAL now linked all four drills to all three refinery hits and the original return to the hub in one controller replay on `9F90F015` from `8:2677`. Tasks 2690 and 2693 were complete after the transition. The previous USA replay on `23F8D2E7` finished the refinery from `8:2686`. |
| 9 | `o_quarry` | 0% → 100% | 0% → 80% | Both editions passed the quarry gate, caught the first eight scorpions and operated the tower lever with controller input. The USA replay continued from the authored tower setup through the original handoff to Murray. Separate post-tower replays reached 20/20, returned to the hub and cold resumed each edition’s native autosave. |
| 10 | `o_arena` | 0% → 100% | 0% → 40% | PAL completed The Claw in one controller replay on Windows build `BBC060E7` from `10:2629`. It cleared the defenses at the first two fields, carried Murray twice, hit all six oil wells and returned to the hub through the original exit. The USA replay reached the second field after carrying Murray. |
| 11 | `o_cave_a` | 0% → 100% | 0% → 80% | Both editions previously resumed their Big Truck autosaves, entered from the normal Outback door and cleared Cave A. New controller replays from the original lock checkpoint finished the timed escape, crossed the outdoor spires and conveyor and entered the second cave. Both continued through Cave B and cold resumed the new saves with Dark Caves complete. |
| 12 | `o_cave_b` | 20% → 100% | 0% → 80% | Both editions entered from the original hub doorway during the joined Dark Caves replay. Each crossed the nine moving hooks, opened the safe, played the guard scene and escaped via the original exit. Both cold resumed pause-menu saves with the job complete. |
| 13 | `o_bar` | 0% → 100% | 0% → 80% | A paired controller replay on Windows build `23F8D2E7` started at the authored brawl checkpoint (13:2763). Both editions continued through the original retries, knocked out the 300 HP opponent and returned to the Outback hub through the closing scene. Task 2763 remained complete after the transition. |
| 14 | `o_cave_murray` | 60% → 100% | 40% → 80% | USA cold resumed its Guru autosave and completed the pressure plates, drills and original exit in one run. PAL repeated that sequence from the original cave checkpoint `14:2605` after earlier tests verified entry and the first obstacles. The original retry restored Murray's health and kept the plate progress. Both editions cold resumed a game-created save with Spelunking complete and task 2704 active. |

### Holland

| World ID | Native map | PAL v1.00 | USA | Latest evidence |
| ---: | --- | ---: | ---: | --- |
| 15 | `h_ext` | 40% → 100% | 40% → 60% | Both editions reached the Flight Roster and Hangar A, launched ACES Semifinals and returned through the original transition. PAL [defended the hangar](tools/sly3-holland/rc-defense.route) through six tanks and the last guards, then completed the original ending. Bentley landed four darts and the Guru [rode the wolf](tools/sly3-holland/wolf-ride.route) through all 15 pilots, the job exit and the handoff to task 3161. PAL also cleared [Windmill I](tools/sly3-holland/windmill-one.route), [II](tools/sly3-holland/windmill-two.route), [III](tools/sly3-holland/windmill-three.route) and [IV](tools/sly3-holland/windmill-four.route) from separate checkpoints. The last hack ended the job. In a single [hotel replay](tools/sly3-holland/hotel.route) from 16:3228, Bentley challenged Muggshot, Sly drew Carmelita to the square, and she defeated Muggshot and finished the job. From 15:3261, Sly placed all four transmitters ([1](tools/sly3-holland/first-airship.route), [2](tools/sly3-holland/second-airship.route), [3](tools/sly3-holland/third-airship.route), [4](tools/sly3-holland/fourth-airship.route)). The same run continued with Murray through nine rowing gates, takeoff and the `h_dogfight` briefing. Travel between the mills remains for the continuous campaign check. |
| 16 | `h_hotel` | 60% → 100% | 60% → 80% | Starting before the hotel, both controller replays completed Dimitri’s conversation, crossed the castle and finished Flight Roster through its original exit. Each game wrote its own completion autosave. Fresh title resumes restored the hotel, castle and roster tasks as complete and enabled task 3027. A manual save in the unfinished job restarts at the hotel on the original PS2 editions. |
| 17 | `h_hangar_a` | 0% → 100% | 0% → 80% | Both replays from the authored sewer departure followed Murray's route through Holland and entered the original hangar door. Both broke all four tethers, placed the Viking helmet and returned to Holland through the original exit. The PAL completion save was previously reopened from the title. |
| 18 | `h_hangar_b` | 0% → 100% | 0% → 80% | Both editions solved both safes, finished the Flight Roster job, returned to Holland and cold resumed the original autosave. USA entered via the castle route. PAL started at the authored hangar opening. |
| 19 | `h_hangar_c` | 0% → 100% | 0% → 40% | PAL [controller replays](tools/sly3-holland/verify-holland.py) on `07413E01` and `CEF4D074` cleared all five engine strikes in one life, reached practice, completed the trap lessons and cleared live defense. The original exit returned to Holland and activated the RC chopper job. These were three separate checkpoint runs. USA cleared the brawl and practice. |
| 20 | `h_sewer` | 0% → 100% | 0% → 60% | Both editions rowed from the original briefing (20:3064) and crossed the platforms to the hotel through the original exit. On `A1E89418`, PAL controller replays completed the return platforms from the vent (20:3078) and the return voyage from the original dock checkpoint (20:3080). Tasks 3078, 3080 and 3082 completed and the original exit opened Holland's exterior. USA has completed the outward route. |
| 21 | `h_dogfight` | 0% → 100% | 0% → 60% | Both editions finished ACES Semifinals and cleared the heist dogfight. On Windows build `4786694F`, the PAL replay from the original boss checkpoint finished all five phases and the closing task 1821, then returned to the original menu. An earlier USA replay completed the battle and reached the episode chooser. The matching USA replay on the current build remains open. On PAL, [the altitude test](tools/sly3-holland/verify-holland.py) checks the warning before a stall and its removal after recovery, with aircraft sound on and off. |
| 22 | `h_hack` | 0% → 100% | 0% → 40% | On PAL two [scripted controllers](tools/sly3-holland/verify-holland.py) cleared all six Hackathon boards, defeated the boss, docked both ships and returned to the original menu with 131,400 points. The run used ordinary stick and button input, with no power-up or health injections. The separate four-player diagnostic checked HUD bindings, respawns and the shared laser. USA passed the 130- and 270-kill goals. |

### China

**PAL status set by the owner.** All eight maps reached 80% in the [checkpoint results](https://github.com/Mr-Shakos/SafeHouse/commit/3a87cf1754799179234bf7493fc03abf89dae46b). The owner requested 100% once all eight passed. The PAL total before this change was 86%. Headless tests leave movie playback and a continuous playthrough unverified.

| World ID | Native map | PAL v1.00 | USA | Latest evidence |
| ---: | --- | ---: | ---: | --- |
| 23 | `c_ext` | 40% → 100% | 40% → 40% | Both editions finished the Van job, earned enough coins through ordinary play to buy the Grapple-Cam, and cold resumed the completed purchase. PAL now uses the retail bindings for Bentley's Fishing Pole. PAL also completed the [crypt](tools/sly3-china/crypt.route) and returned to point 424. Two more routes link the city to Hall B and the tilt hall. The [battery delivery](tools/sly3-china/battery.route) finishes both deliveries and the ten-second defence. The [dragon replay](tools/sly3-china/dragon.route) on PAL `09FF7FF3` deals 40 hits across three rides (15, 20, 5), with a HUD update per hit. Sly has 30 HP remaining. Job 3712 closes and the menu loads after the headless movie skip. The [boarding check](tools/sly3-china/dragon-board.route) independently confirms nine hits and a second grip on the rail. The [RC race](tools/sly3-china/race.route) finished with 55 HP and closed job 3672. |
| 24 | `c_intro` | 60% → 100% | 40% → 80% | Both editions reached the RC car after Murray's five pillars and cleared the bamboo, pinwheels, observations and fireworks. The original lift entered the flashback. USA verified the objectives and handoff in a single controller replay from Murray's first playable checkpoint. The final campaign pass still covers the route into this opening from the preceding episode. |
| 25 | `c_flashback` | 60% → 100% | 60% → 80% | Both editions entered from the fireworks and lift in earlier replays. Matched replays from the authored flashback opening on `1d03526` verified Panda King's restored floor contact, finished combat and used the original exit. Each wrote a pause-menu save in China and cold resumed with all three tasks complete and identical save bytes. |
| 26 | `c_forest` | 0% → 100% | 0% → 20% | The PAL [forest replay](tools/sly3-china/treetops.route) completes both duels in one attempt from 26:1809. Six aerial strikes lead into the ground fight with 25 HP. Sly defeats Tsao with 3 HP left, completes job 3584 and returns to town at point 424 with task 3628 active. The separate [ground replay](tools/sly3-china/tsao.route) also passes from 26:3617. USA passed the startup check. |
| 27 | `c_apt` | 20% → 100% | 0% → 20% | The [PAL apartment replay](tools/sly3-china/apartment.route) started outdoors at 23:3632, entered the apartment, selected the third reply and returned through the original exit. Task 3637 completed and 3640 became active in the hub. USA passed the startup check. |
| 28 | `c_hall_a` | 20% → 100% | 0% → 20% | The [door replay](tools/sly3-china/grapple.route) uses the Grapple-Cam on L1 to clear both pressure plates and the lasers. The [balcony replay](tools/sly3-china/balcony.route) starts at 28:3573 with upgrades enabled and uses console 68934. From [28:3578](tools/sly3-china/webcam.route), Bentley delivered four keys, docked, completed job 3540 and returned to town at 70153. USA passed the startup check. |
| 29 | `c_hall_b` | 0% → 100% | 0% → 40% | Both editions cold resumed their own post-flashback slot, selected Bentley and entered Hall B with ordinary controller input. Each completed tasks 3453 and 3455, took the original exit and completed task 3458 in the hub. Both runs continued through the disguise password and took the first approved photograph with each region's controls. A pause-menu save kept the first-visit task states in its file. Cold resume applies the original unfinished-job restart at Get a Job. PAL also finished Get a Job from the second visit with three accepted interior photos, the original exit and task 3537 active. The separate bridal exit reached 3788. The [PAL vase replay](tools/sly3-china/vases.route) stabilized all 16 vases and took the exit to 3775. The [ThiefNet replay](tools/sly3-china/thiefnet.route) enters from town, clears four locks, docks and returns to town with 3596 active. |
| 30 | `c_tilt_hall` | 0% → 100% | 0% → 20% | Both editions loaded in the native startup check. The [PAL heist replay](tools/sly3-china/heist.route) entered from town, completed the front door interaction, waited for Penelope to finish her path and drove the RC car. From [30:3758](tools/sly3-china/trapdoor.route), Murray crossed the hall, synchronized both switches with Penelope and returned through the trapdoor to town. The [maze](tools/sly3-china/maze.route) and [30 alarms](tools/sly3-china/alarms.route) each passed from their original checkpoints. The latter stopped the timer and activated 3758. |

### Pirates

**PAL status set by the owner.** Each of the four maps reached 80% in the [checkpoint results](https://github.com/Mr-Shakos/SafeHouse/commit/d6e0eb9f941e348494ada95474a670a8073d6783). The owner requested 100% at that milestone. The runs use separate checkpoints. Continuous campaign play and normal-speed visuals and audio remain open.

| World ID | Native map | PAL v1.00 | USA | Latest evidence |
| ---: | --- | ---: | ---: | --- |
| 31 | `p_ext` | 20% → 100% | 0% → 40% | PAL completed sailing task 4010 and [sailed out](tools/sly3-pirates/ext-sail.route) into the sea battle. Murray also [recovers](tools/sly3-pirates/water-recovery.route) from repeated water hits at 4062. Penelope [regained her combo chain](tools/sly3-pirates/sword.route) and [defeated LeFwee in all three phases](tools/sly3-pirates/duel.route). After a retry Murray can [row and fire](tools/sly3-pirates/rowboat.route) and [hit the target](tools/sly3-pirates/rowboat-hit.route). The [full rowboat chase](tools/sly3-pirates/jolly.route) registers six hits and closes job 4038 after one automatic retry. [Pirate dialogue](tools/sly3-pirates/recon.route) now accepts all 15 choices and closes job 3848. On PAL `09FF7FF3`, the [escort](tools/sly3-pirates/escort-route.route) starts the Grapple-Cam automatically and closes job 3907 from 3963 without an assigned gadget slot. The [last checkpoint](tools/sly3-pirates/escort.route) also closes the job and confirms that Penelope walks into the exit. On the follow-up builds, both editions completed the long and short escort routes. One position jump remains on the long route below the gallery. The short approach is continuous. The PAL heist now connects the [naval battle](tools/sly3-pirates/wharf.route), [plank dialogue and rowing](tools/sly3-pirates/plank.route), [ascent](tools/sly3-pirates/ascent.route) and [squid fight](tools/sly3-pirates/heist-squid.route) to the duel in overlapping checkpoint runs. The [direct harbour restart](tools/sly3-pirates/harbour.route) also works. A continuous hub run remains open. USA also passed the native startup check. |
| 32 | `p_at_sea` | 40% → 100% | 40% → 40% | Both editions completed the second naval battle and sailed into the third. Separate third-battle replays defeated all four opponents and cold resumed the completed job’s autosave on both editions. Targeted rendered checks opened the sea chart, showed the ship icon and closed the chart to resume sailing. PAL also [won the first battle](tools/sly3-pirates/battle.route) with one six-shot volley, four hits, boarding and deck combat. The same run sailed into the second battle. PAL entered Search from the [dive introduction](tools/sly3-pirates/dive-intro.route). PAL closed job 4071 from the [post-fight checkpoint](tools/sly3-pirates/squid-ending.route). From 4092 PAL [cleared the last three squid rounds](tools/sly3-pirates/squid.route) and closed job 4071. A separate [island approach](tools/sly3-pirates/island.route) won the sea encounter and activated task 4024 on the treasure island. The [harbour transition](tools/sly3-pirates/heist-entry.route) from 4146 reaches world 31 at point 51044 and activates 4147. Panda King passes the [first](tools/sly3-pirates/squid-tar.route) and [second](tools/sly3-pirates/squid-redux.route) tar rounds. The [opening six tentacles](tools/sly3-pirates/squid-intro.route) and [forty-tentacle defence](tools/sly3-pirates/squid-clear.route) complete the checkpoint coverage of job 4071. A continuous sea run and normal-speed presentation checks remain open. |
| 33 | `p_dive` | 0% → 100% | 0% → 40% | Both editions completed Search, delivered all six cannon rings and caught both moving fish in one controller replay from the authored Search checkpoint. Separate replays from the authored fight checkpoint `33:4116` defeated three of five sharks on each edition with 30 HP remaining and no retry. A targeted retry check on each edition restored the sharks' patrols with Search and Collect still complete. Placed-player fixtures completed the full fight, returned to the ship and cold resumed the original autosave. On `09FF7FF3` the PAL [fight replay](tools/sly3-pirates/dive.route) defeats all five sharks with 20 HP left and returns to the ship without a retry. On the same build the [Search replay](tools/sly3-pirates/rings.route) delivers all six rings and catches both fish without a retry. The PAL [combined replay](tools/sly3-pirates/dive-retry.route) now runs from Search through one natural retry, verifies the restored objectives, clears all five sharks with 20 HP left and returns to the ship. A continuous run without a retry remains open. USA still needs the full fight and return. |
| 34 | `p_island_map` | 0% → 100% | 0% → 80% | Both editions started at the authored island arrival with the job unfinished, reached the original treasure trigger, cleared the two pirates and used the map for all six clues. The dig and closing scene wrote a new autosave and returned Sly to his ship. Both editions cold resumed aboard the ship with the job complete. PAL also reached the island from the sea. USA still needs the approach. Normal-speed presentation checks remain open. |

### Kaine finale

**PAL status set by the owner.** All five maps reached 80% in the [checkpoint results](https://github.com/Mr-Shakos/SafeHouse/commit/72832215fec32d041a38f005f6a8b55894bb23a1). The owner requested 100% once all five passed. The separate checkpoint runs leave continuous play and normal-speed presentation checks open.

| World ID | Native map | PAL v1.00 | USA | Latest evidence |
| ---: | --- | ---: | ---: | --- |
| 35 | `m_ext` | 40% → 100% | 40% → 40% | Both editions defeated the land beast, freed Sly, completed the first shark buoy and started the second pod through ordinary controller input. USA continued from the chooser through both buoys. A native retry kept both complete. With the restored shark jump, the same USA route destroyed the third buoy and started the fourth school briefing. The USA replay reached the final school's marker after an electric pulse removed the four resident sharks. USA still needs the last buoy and transition. PAL completed the [second](tools/sly3-kaine/shark-second.route), [third](tools/sly3-kaine/shark-third.route) and [fourth](tools/sly3-kaine/shark-fourth.route) buoy sequences from their respective briefings. Job 4369 closed and loaded the underwater tunnel via script 4105. |
| 36 | `m_underwater` | 0% → 100% | 0% → 60% | Both editions reached the original exit before claw damage was restored. On Windows build `1885180`, the same controller replay kept 200 HP through the intro, passed further active claws and restored 200 HP at the original retry. Surviving 50 HP hits play the authored reaction. PAL now [reaches the boss from the hub](tools/sly3-kaine/tunnel.route) with 50 HP and no tunnel retry. After one boss retry the game closes job 4396 and returns to the hub at point 15964. USA still needs the matching run. A 17-frame sample at normal game time shows the claws. Visibility during interactive play still needs review. |
| 37 | `m_vault` | 0% → 100% | 0% → 60% | A PAL controller replay from the authored opening completed Murray's first brawl wave (4515) and started wave two. The original retry kept wave one complete. A separate PAL controller replay completed wave two and started wave three. PAL also [delivered the first item to the centre stand](tools/sly3-kaine/vault-delivery.route) and [exited to Dr. M](tools/sly3-kaine/vault-exit.route) from separate checkpoints. The third wave and first delivery also passed in a single run. An earlier PAL run from 4523 [delivered all four items to the centre](tools/sly3-kaine/vault-keys.route) and reached the boss arena without a retry. [Returning an item to an outer stand](tools/sly3-kaine/vault-return.route) no longer counts. On `550867F7` both editions passed [Bentley's first delivery](tools/sly3-kaine/vault-first.route), the outer-stand check and a separate vault exit. The earlier longer replays stopped during the second delivery. Both editions now pass the fight from 4519 through the first key. On `EEB0D71D` the four-key routes on [PAL](tools/sly3-kaine/vault-keys.route) and [USA](tools/sly3-kaine/vault-keys-usa.route) reached the boss arena without a retry. The USA replay starts at 4523 and checks the preceding fight separately. The [socket regression](tools/sly3-kaine/vault-revisit.route) also confirms that the third key cannot count twice. |
| 38 | `m_gauntlet` | 0% → 100% | 0% → 40% | Both editions passed the first four ancestor statues from the authored opening with ordinary controller input. Both slots obtained the Paraglider through ThiefNet and kept it after a cold resume. PAL continued past the hammer ledges, both ropes and the retracting swords, [completed the sixth shrine](tools/sly3-kaine/gauntlet-sixth.route) and activated the seventh. From 4501 the [last laser section](tools/sly3-kaine/gauntlet-exit.route) ended with job 4479 closing and the vault loading. Separate PAL runs finished the [seventh](tools/sly3-kaine/gauntlet-seventh.route), [eighth](tools/sly3-kaine/gauntlet-eighth.route) and [ninth](tools/sly3-kaine/gauntlet-ninth.route) shrines. On `550867F7` both editions passed the seventh shrine, the [tenth shrine through to the vault](tools/sly3-kaine/gauntlet-tenth.route) and the last laser section from separate checkpoints. The follow-up also passed the ninth shrine on both editions with the same controller input. |
| 39 | `m_boss` | 20% → 100% | 0% → 80% | From 39:1848 on `550867F7`, both editions completed the [full fight](tools/sly3-kaine/boss.route) without a retry. The replay verified all three grips, Sly’s 20 hits, Carmelita’s six hits, the regional ending and credits requests, and the return to the menu. Both movies were skipped in this headless run. Earlier tests decoded both regions’ movies in full. |

### Retail menu records

| World ID | Native map | PAL v1.00 | USA | Latest evidence |
| ---: | --- | ---: | ---: | --- |
| 0 | `dvd_menu` | 40% → 40% | 40% → 40% | Episode selection worked after a cold resume on both discs. |
| 1 | `sampler_menu` | — | — | The retail world table has a placeholder with no world file. |

## Open player reports

| Area | Report | Scope to verify |
| --- | --- | --- |
| Hazard Room | The camera and waypoint lessons now animate the PlayStation guide and show the Xbox or keyboard and mouse prompts in native replays. | The owner confirmed physical controller operation. Check the prompts in the remaining lessons. |
| Bentley's bombs | The arm appears while Bentley holds a bomb and retracts on release. In PAL and USA opera fixtures positioned behind a guard, normal Triangle input triggered the original pocket placement animation. The bomb appeared in the pouch and its fuse dealt 20 damage to the guard on both discs. | Verify a regular campaign approach to a guard and repeat the placement during wider gameplay testing. |
| Bentley's movement | Matched PAL and USA replays verified Bentley stays in place with a neutral stick. The retail directional push blend also keeps the tested approaches aligned with the stick. In the PAL campaign replay it let Bentley reach the southeast pipe after the raised pipe. | Verify contact and positioning at the player's reported canal location on both editions. |
| Venice boat sequence | The reported camera and placement issue is at the opening. Native checkpoint replays capture the handoff from the cutscene to Sly on the barge. On both editions the first four projectiles use Carmelita's own launcher. | Compare the camera and Carmelita's movement with the retail opening. |
| Venice canal chase | On PAL and USA, mine hits reduce hull health and a retry restores full health. The gun heat meter shows partial heating and cooling. Matched captures and shot traces confirmed 34 uninterrupted shots before the gun locks, and firing resumed after release and cooling. Both editions cleared all three boats with damage and heat active and cold resumed the new mission autosaves from their own runs. | Repeat with normal-speed rendering on the continuous campaign route. |
| Octavio's tail | Both discs' mission scripts temporarily disable selected route objects and traps, then restore them on exit. An earlier continuous USA replay recorded ordinary guards activating and reacting before the first failure. | Confirm the reported guard locations on both editions during the final campaign pass. |
| Octavio's Ferris wheel eavesdrop and escape | Windows `d72561e` controller replays approach the wheel from the preceding authored checkpoint. Captures on both editions show Octavio riding in the gondola with Sly underneath during the call. Octavio then leaves the gondola on cue. Tasks 2268 and 2274 both complete and Sly stays at full health through the scene. The earlier `f6fd283` animation traces show the landing and advancing run clip. | Repeat the reported displacement and false detection from the full tailing route during the campaign pass. |
| Venice switch | In a rooftop checkpoint fixture, Sly activated a green wall switch with Circle on both editions. The same interaction object ran the original regional script and selected the linked handle. | Identify the exact placement in the player's report and repeat the check on that route. |
| Venice guard passwords | The player reports missing prompts or spoken lines at some guards. Normal-speed captures on Windows preview `84da183` verified the first Guard Duty guard (19900) and the first interior opera guard (PAL 144817, USA 144809). Both checks displayed all four prompts in keyboard/mouse mode and accepted the answer in Dutch PAL and English USA. For all four exchanges, the five audio streams matched the installed WAV samples at the mixer input. The opera tests used a checkpoint with the disguise and player position set for the test. | Verify the remaining guards, controller prompts and physical audio output. |
| Dialogue animation | The PAL lift replay checks both speakers, the elephant's arm movement and Dr. M's mouth during line 822. Carmelita and Dimitri bind their dialogue targets. | Check visible lip movement on the elephant and the other reported conversations. |
| Guards during dialogue | In paired PAL and USA Venice finale fixtures, removing the ambient spawners clears their spawned guards as on PS2. In matched `d72561e` fixtures, a guard hit Sly before the Ferris wheel scene. Sly kept the remaining 30 HP throughout the dialogue, and both editions reached the scene's completion step. Ordinary callouts from the same setup still let the guard deal damage. | Verify other mission briefings and interruptions from continuous campaign saves. |
| Run 'n Bomb | Both editions completed the full job from their own Guard Duty autosaves with normal controller inputs. Sly used the stage spring pad and crossed the final canal bridge by its ramp. The original opera-house scene completed the job and wrote PAL slot 3 and USA slot 1. Both saves cold resumed on the current Windows build with the job complete. | Check the camera at the sign on PAL, where it can lose sight of Sly. |
| Venice spring plates | Both editions launched Sly from two metal street plates. A controller checkpoint replay jumped onto one from the pavement and Vulkan captures showed its cap lift. The original PAL routine launches on contact from above. | Identify the reported placement if another plate fails. |
| Turf War | Both editions continued from their own Run 'n Bomb autosaves with ordinary controller input and finished all four fights. The original retries retained earlier fights, the closing scene ran, and the game autosaved PAL slot 3 and USA slot 1. Cold title resumes kept Turf War and Run 'n Bomb complete on both editions. The five route-selection cutoffs stopped in the matched PAL checkpoint test. | Finish the other required Venice jobs on both editions. |
| Aboriginal Ball | Both editions resumed their own Turf War autosaves and finished all six tanks with normal controller inputs in one run. On PAL, leaving the fourth tank during the boosted bounce kept the tank phase active through the east bank and northeast bridge. Both editions finished the closing objective, wrote a native autosave and restored all six completed tasks and the next heist on a cold title resume. | Verify Chalk Talk 3 movie playback with rendering enabled. |
| Opera heist | Both editions on `f6fd283` resumed their Aboriginal Ball autosaves and completed the briefing, six pipes, rhythm game, lion boat and both phases of Octavio's fight in a continuous controller replay. PAL wrote slot 3 and USA wrote slot 1. Both resulting autosaves reopened through the title and started Outback. | Check the sequence at normal speed with graphics, audio and input active on both editions. |
| Opera disguise animation | Both editions use the original idle, walk and jump clips. Controller replays equipped the disguise through Gadget Grid and verified stationary and running jumps. Both landed correctly and passed the first indoor opera password in a separate checkpoint replay. The ordinary jump and double jump traces matched the baseline after removing the disguise. | Verify the remaining guards in a continuous opera run. |
| Guard reactions to fire | In an Into the Depths checkpoint fixture on both editions, an authored fire trap hit a Doberman guard. The original knockout event attached and emitted the guard's fire particles. The PAL capture shows the effect on the guard. | Identify the fire source in the player report and verify its reaction. |

## Verified player fixes

- Bentley and Murray use separate health counters. A focused checkpoint test set Bentley to 7 HP. After the world change, Murray started at 40 HP on PAL and USA. The same test on the previous USA build started Murray at 7 HP.
- Murray now uses his retail damage immunity handler. Both builds resolved the handler and took ordinary Octavio hits. During the second fight, a tar projectile took 10 HP from Murray in both editions. Five USA contacts and ten PAL contacts during his grounded recovery left him at 5 HP without restarting the reaction. In the paired USA replay, the old build landed the same first hit and restarted the knockback five times at 5 HP. The PAL probe later ran the original death retry.
- Murray keeps the retail immunity during the airborne part of ordinary knockback. In both Octavio replays the old runtime applied a second upward launch at the same contact. The updated runtime carries the first trajectory through to recovery.
- An in-place Opera retry now clears Murray's contact with the removed tar volume. In PAL and USA, a retry triggered while Murray was in that volume restored his safe ground history. A later fall into the canal returned him to the bank on both editions.
- The native PAL and USA Hazard Room replays show a compact waypoint and the orange L3 ping. The waypoint lesson completes with the usual controller input.
- Both editions resumed the reported Hazard Room save through the title menu. Circle started Navigation at the restored red switch, and reaching the first route marker preserved the completed Climbing lesson.
- In Venice, PAL and USA controller replays used the original standing Triangle attack from behind a guard and finished with Square. The finisher reduced the guard's health to zero. A separate PAL replay verified the Silent Obliteration variant.
- In the opera double jump on PAL and USA, both rocket flames now start at Bentley's wheelchair nozzles while the emitted smoke trails behind. The same USA replay previously left a visible gap under both nozzles.
- The Octavio photo review retains the white photo border through the animated debrief. Matched PAL and USA Vulkan captures on `f6fd283` show the framed photo, and the original photo objective completes on both.
- In Into the Depths, paired PAL and USA checkpoint tests took four 10 HP hits from the original laser. At zero health, Sly finished the death animation once, retried at the original checkpoint at 40 HP and moved again with ordinary controller input. The nearby fire trap also reached zero health and retried at full health on both editions. The baseline repeatedly restarted the damage reaction at zero health in both hazards.
- The Silver Watch stays in Sly's hand above the prize card and credits 41 coins once when the card ends. The same Venice pickup fixture verified prize types 1261 and 1263, worth 24 and 54 coins, on PAL and USA.
- In paired Venice tests, a guard that explicitly forgot Sly stopped pursuing and the music left its alert layer on both editions. A subsequent sighting restarted the pursuit. Shooting and proximity without sight kept the last-seen time intact.
- A controlled Venice drop knocked out an ordinary guard on both editions when its authored contact specified it. The same guard survived a short supported landing.
- A cold PAL launch with an existing slot waited at the title. Through Select, New Game started an empty second slot and Load Game opened the existing slot. The original slot copy kept the same checksum in both tests.
- Dutch PAL title screenshots verified the New Game prompt with an empty profile and the Resume Game prompt with a populated slot. The menu prompt is visible in both.
- The Windows Sly 3 Audio settings include a controller speaker toggle. A wired DualShock 4 received an in-game Venice line with the toggle enabled. With it disabled the line used the normal output. The previous named controller setting migrated to the enabled toggle. When Windows selects the controller as its default, the updated routing can keep the previously used game output or select the sole available alternative. The Windows audio self-test covers that selection and new-line fallback during device loss. The latest change still needs a physical retest.
- The OpenGL texture-buffer path rendered a resumed Sly 2 Paris save and the PAL Sly 3 Canal Chase after correcting the source copy for odd vertex counts. All 13 targeted Windows runtime checks passed.
- The prologue and Venice dialogue commands bind the original face and mouth animation targets for Dr. M and Carmelita on both editions. The full Venice conversation reached its original exit at task 2123. Matched USA frames also show Dr. M using the authored speaking gestures.
- The hotel dialogue binds its original face and mouth animations to the placed Dimitri on PAL and USA. The previous look-up selected an unused copy of the same character.
- A PAL replay shortened a pause on the ledge where a projectile had interrupted the prologue. It completed the shaft and boss fight, returned to the episode menu and wrote a native autosave with the Dr. M dialogue fix active.
- The updated PAL runtime cold resumed that autosave through the title, completed both Hazard Room lessons and entered Venice using normal controls.
- The PAL chapter menu opening and back actions show the intended localized labels. The PAL and USA replays both open and close the chapter page.
- Bentley responds to movement input after death in both Venice replays. The PAL in-place retry restores the hideout character selector, and the USA replay returns Bentley directly at its later checkpoint.
- The Ferris wheel camera follows Octavio's live actor on PAL and USA. The opening shot and the following dialogue show Octavio in the gondola with Sly hanging below it.
- The Ferris wheel checkpoint on both editions plays Octavio's authored landing and then advances his run clip and joint transforms through the escape. Both replays completed the eavesdrop.
- PAL and USA controller replays from the Ferris wheel checkpoint complete Octavio's mission and return movement control to Sly. A death and in-place respawn in the same sessions preserve control. Before the fix a retired scene's movement jobs replaced the player's stick input, including after respawn.
- The completed Octavio saves from both retail editions reopen from the title. Sly can leave the Venice hideout and move in the hub. An older full PAL controller recording diverges before the first photo on both the pre-fix and updated Windows builds.
- Bentley stays in his standing pose while held at the paired switch and at the dock in Into the Depths. Both editions keep his original helmet alignment after the dock dialogue.
- Bentley's separate health meter in the computer room follows four hits on both editions. The same test reaches zero and runs the original retry.
- Sly 2 and Sly 3 keep the same slot number in separate folders during launcher save migration. Standalone runtime checks also reject a shared profile owned by the other game and preserve the original save bytes.
- In Run 'n Bomb, PAL and USA controller replays from the mission checkpoint show the lit bomb on Sly's back, attach it to the first balloon anchor and complete that objective. The bomb stays on the anchor until the mission script removes it.

## Progress history

| Date | Reference commit | PAL | USA | Evidence |
| --- | --- | ---: | ---: | --- |
| 2026-12-03 | `ff8c3bf` | 26% | 21% | First scored snapshot from native Windows campaign and checkpoint results. |
| 2026-12-03 | `feb0ba2` | 35% | 33% | An additional 18 PAL and 23 USA startup checks passed. Every playable retail map now has a recorded native load on both discs. |
| 2026-12-03 | `708a745` | 36% | 34% | Native quarry replays started Big Truck training, and separate boss checkpoint replays completed the final job on both discs. |
| 2026-12-03 | `7cb1a2b` | 36% | 34% | Both editions completed the boss map from its authored opening through the original exit to the ending. |
| 2026-12-03 | `7cb1a2b` | 38% | 36% | Both editions passed Kaine’s first ancestor statue and resumed the finished Holland Flight Roster job after a cold restart. |
| 2026-12-03 | `223919d` | 39% | 37% | Each region cold resumed its native Hazard Room autosave with both authored lessons complete. |
| 2026-12-03 | `4739817` | 39% | 37% | Both editions restored the Baron’s return from the authored finale checkpoint. USA completed the combat and ending on the same route. |

| 2026-12-03 | `3dd4abf` | 41% | 38% | PAL and USA finished Dimitri's underwater boss route and returned to Kaine by its original exit. |
| 2026-12-04 | `a02b87e` | 41% | 39% | Both editions repeated the full dive route, saved after returning to Kaine, and cold resumed the next objective. |
| 2026-12-04 | `c1298a7` | 42% | 39% | Both editions finished Big Truck after the tower and reopened their game-created autosaves. The preceding gate, first wave and tower lever had already passed on PAL. |
| 2026-12-04 | `24e684d` | 42% | 40% | A USA controller replay climbed the drill tower, operated the original lever and returned control to Murray for the remaining scorpions. |
| 2026-12-04 | `82b2b9a` | 42% | 41% | USA finished Into the Depths from the Octavio autosave and resumed the next Day Two objective after a cold restart. |
| 2026-12-04 | `32d1175` | 42% | 42% | USA finished Guard Duty from its Into the Depths autosave and reopened the mission completion autosave. |
| 2026-12-04 | `458709d` | 43% | 42% | PAL finished Guard Duty from its Into the Depths autosave and reopened the mission completion autosave. |
| 2026-12-05 | `f6fd283` | 44% | 43% | Both editions opened the two Dark Caves dial locks and checked the three Spelunking pressure plates and the separate drill-room save and cold resume. |
| 2026-12-05 | `f6fd283` | 45% | 43% | PAL finished the opera heist in one replay from the Aboriginal Ball autosave, then reopened the new autosave and started Outback. Venice reached 80% on PAL. |
| 2026-12-05 | `f6fd283` | 45% | 44% | USA also finished the opera heist in one replay from its Aboriginal Ball autosave, then reopened the new autosave and started Outback. Venice reached 80% on both editions. |
| 2026-12-05 | `f6fd283` | 45% | 45% | USA completed the continuous Spelunking route from its Guru autosave and cold resumed both new saves. PAL entered Dark Caves through the original hub door and finished the Cave A introduction. |
| 2026-12-05 | `f6fd283` | 45% | 45% | PAL crossed Cave A's rotating rails during the continuous mission and cold resumed its new manual save at the first objective. Both editions opened the Cave B safe from the original introduction. |
| 2026-12-05 | `f6fd283` | 46% | 45% | PAL finished Cave B from its original introduction, escaped to Outback and cold resumed a pause-menu save with Dark Caves complete. |
| 2026-12-05 | `f6fd283` | 46% | 46% | USA also finished Cave B from its original introduction, escaped to Outback and cold resumed a pause-menu save with Dark Caves complete. |
| 2026-12-05 | `6d17771` | 47% | 47% | Both editions played Cave A from their Big Truck autosaves through the normal hub entrance and original exit. Cave B activated in play. Cold resuming the new saves restored the first Dark Caves objective. |
| 2026-12-10 | `150ed05` | 48% | 48% | Both editions cold resumed their own post-flashback China saves with all three flashback tasks complete. Both also completed Canal Chase with damage and heat active and cold resumed the mission autosave. |
| 2026-12-10 | `6c74b1c` | 48% | 48% | Both editions continued from before the hotel through the castle and Flight Roster, then cold resumed their own completion autosaves. The hotel reached 80% on both editions. |
| 2026-12-10 | `d7906e3` | 50% | 49% | Both editions completed an authored Hall B objective and the island treasure-map puzzle. PAL completed the Claw arena tutorial and the first vault brawl wave. |
| 2026-12-10 | `b0fddf7` | 50% | 50% | USA matched the PAL Claw arena replay through the tutorial and first two timed stages. |
| 2026-12-10 | `6c74b1c` | 51% | 50% | PAL completed Spelunking from the original cave checkpoint and cold resumed the new pause-menu save with the next objective active. |
| 2026-12-10 | `d7906e3` | 52% | 51% | Both editions played from the authored island arrival to the treasure objective, closing scene and original autosave, then cold resumed on the ship with the island job complete. |
| 2026-12-10 | `945fb31` | 52% | 51% | Both editions linked the Cave A lock checkpoint through the original exit and outdoor climb to a full Cave B clear. Each cold resumed a new save with both caves complete. |
| 2026-12-10 | `df84866` | 52% | 52% | USA played China’s recon objectives from the first playable checkpoint through the lift and the flashback briefing. Both editions cold resumed Dark Caves and reached the original drill briefing. Both Pirates replays reached the shark fight from Search. |
| 2026-12-10 | `15aa4da` | 53% | 52% | Both editions broke a Hangar A tether. USA linked the four drills to the refinery briefing after cold resuming Dark Caves. Both editions restored the swimming creatures' patrols after a Pirates retry. |
| 2026-12-10 | `64cf8e6` | 54% | 52% | PAL finished Hangar A from the authored sewer departure and cold resumed the native completion autosave with all Hangar A objectives complete. |
| 2026-12-10 | `1d03526` | 54% | 53% | China’s opening reaches 80% on both editions with the verified lift transition and the project's existing save evidence. Targeted flashback replays also confirmed combat, return to China and the completed save on both editions. |
| 2026-12-10 | `923053a` | 54% | 54% | USA finished Hangar A from the authored sewer departure, placed the Viking helmet and returned to Holland through the original exit. Hangar A reaches 80% on both editions. |
| 2026-12-10 | `d6eb29f` | 54% | 53% | PAL completed the sewer boat objective and reached the moving platforms. Both editions verified claw damage and full health after the original underwater retry. The full dive with damage active needs a new completion replay. |
| 2026-12-10 | `1d03526` | 55% | 53% | PAL completed the outbound sewer route from the boat briefing through the original hotel entrance. |
| 2026-12-11 | Owner playtest | 58% | 56% | The owner personally tested and signed off Prelude and Venice at 100%. The remaining chapter checks continue from original checkpoints. |
| 2026-12-11 | `23F8D2E7` | 58% | 57% | PAL and USA completed the refinery from the authored Outback checkpoint and returned to the hub. The Outback hub reaches 60% on both editions. |
| 2026-12-11 | `23F8D2E7` | 60% | 58% | Both editions completed the bar brawl and returned to Outback from checkpoint 13:2763. The bar reaches 80% on each edition. |
| 2026-12-11 | `9F90F015` | 61% | 58% | PAL completed the China forest opening, landed two hits in Tsao’s aerial duel and verified his scripted recovery. The forest reaches 40% on PAL. |
| 2026-12-11 | `9F90F015` | 61% | 58% | PAL cleared all four Outback drills and the refinery in one controller replay from 8:2677. The original exit returned to the hub with both refinery tasks complete. The hub reaches 80% and Outback reaches 74% on PAL. |
| 2026-12-11 | `BBC060E7` | 62% | 58% | PAL completed The Claw from 10:2629 and returned to the Outback hub. All seven PAL Outback maps reach 80%. |
| 2026-12-11 | Owner update | 63% | 59% | The owner marked Hazard Room at 100% for PAL and USA. |
| 2026-12-11 | `5A1D1980` | 64% | 61% | Both editions finished ACES Semifinals and reached the Black Baron after the heist dogfight. USA reached the sewer dock from the briefing and finished the Hangar C brawl. PAL landed three Hangar C engine hits. |
| 2026-12-11 | `9D15472F` | 65% | 62% | USA crossed the sewer platforms and reached the hotel from the original briefing. Both editions verified enemy kills counted by the Hackathon script. |
| 2026-12-11 | `4786694F` | 65% | 62% | PAL finished all five Black Baron phases and the original closing task. The dogfight map reaches 80% and Holland PAL reaches 65%. |
| 2026-12-11 | `A1E89418` | 66% | 62% | PAL finished the sewer return platforms and return voyage through the original exit. The sewer reaches 80% and Holland PAL reaches 68%. |
| 2026-12-11 | `07413E01` | 66% | 62% | PAL cleared the Hangar C defense and exited to the original RC chopper task. Hangar C reaches 60% and Holland PAL reaches 70%. Hackathon's second board now keeps enemy navigation on the active layer and reached 245 kills. |
| 2026-12-13 | `07413E01` | 67% | 62% | PAL finished the Hangar C brawl and repeated practice, live defense and the original exit. Six of eight Holland maps now have 80% verification. Holland PAL reaches 73%. |
| 2026-12-13 | `CEF4D074` | 67% | 62% | The PAL RC chopper now catches enabled tank turrets. Two successive tanks signaled their removal. All three Hangar C checkpoint replays passed again. |
| 2026-12-13 | `984AB904` | 67% | 62% | PAL Hackathon released all four controllers after docking and respawns. A separate assisted run scored 463,500 points and exited through the original menu. The verification scores stay unchanged. |
| 2026-12-13 | `C33B203F` | 68% | 62% | PAL cleared all six Hackathon boards and exited to the original menu using two scripted controllers. Seven of the eight Holland maps now reach 80%, bringing Holland PAL to 78%. |
| 2026-12-13 | `C821388E` | 68% | 62% | PAL finished the RC defense and the Wolf ride through their original job exits with ordinary controls. The remaining exterior objectives keep Holland at 78%. |
| 2026-12-13 | `1095BA8B` | 68% | 62% | The PAL hotel replay reached the square and completed the Muggshot fight and job ending without a retry. All eight Holland maps now meet the 80% objective and exit criteria. |
| 2026-12-13 | `1095BA8B` | 70% | 62% | The China apartment passed from the outdoor briefing through the handoff back in town. China PAL reached 50%. |
| 2026-12-13 | Owner sign-off | 77% | 62% | The owner confirmed Outback and Holland at 100% on PAL. The USA scores and all baselines are unchanged. |
| 2026-12-13 | `AC360F60` | 79% | 62% | PAL completed Tsao’s ground duel and two Hall B exits from their respective checkpoints. Penelope reached the doorway and control passed to the RC car. China reached 58%. |
| 2026-12-13 | `AC360F60` | 79% | 62% | The PAL trapdoor replay completed task 3758 and activated 3761 in the hub. China reached 60%. |
| 2026-12-13 | `4CCB71C5` | 79% | 62% | PAL Hall B passed the vase objective and its exit after the inset camera and script notification fixes. Hall B stays at 60% pending the hack. |
| 2026-12-13 | `4CCB71C5` | 81% | 62% | The PAL Hall A hack and city exit raised China to 65%. The PAL total is the rounded average of the 39 maps. |
| 2026-12-13 | `98E518D1`, `CCEF4260` | 82% | 62% | PAL China reaches 73% (580/8 = 72.5%). The city reaches 60% with the crypt and original exits. Hall B and the forest reach 80% with the four-lock hack and aerial duel. Hall A and the tilt hall remain at 60%. |
| 2026-12-13 | `CCEF4260`, `D6FAE3DE` | 83% | 62% | PAL China reaches 78% (620/8 = 77.5%). Hall A and the tilt hall reach 80%. The city remains at 60%. |
| 2026-12-13 | `5D1E1293`, `F55DB977` | 85% | 62% | PAL Pirates reaches 60% with the sailing exit and the five-shark return. The RC race and battery job are complete in China. |
| 2026-12-13 | `F55DB977` | 85% | 62% | PAL Pirates reaches 65%. The two dive replays cover Search through the shark briefing and the shark fight through the return. The 39-map average is 3320/39. |
| 2026-12-13 | `D6FAE3DE`, `F55DB977` | 86% | 62% | All eight China PAL maps reached 80% after the dragon defeat and mission exit (3340/39 overall). |
| 2026-12-13 | Owner override | 90% | 62% | China PAL promoted to 100% by request after reaching 80%. The resulting PAL average is 3500/39. |
| 2026-12-13 | `F55DB977` | 90% | 62% | PAL Kaine reaches 52% with the first vault delivery and the transition to the boss from the last vault checkpoint. PAL totals 3520/39. |
| 2026-12-13 | `7C0517BD` | 91% | 62% | PAL Pirates reaches 70% with the first naval battle and transition. Kaine reaches 56% with the Gauntlet exit. The PAL total is 3560/39. |
| 2026-12-13 | `09FE599F` | 93% | 62% | PAL Kaine reaches 68% after all four vault deliveries, the remaining Gauntlet shrines and the full boss replay. Pirates stays at 70%. The PAL total is 3620/39. |
| 2026-12-13 | `41AAA6B6` | 93% | 62% | PAL Kaine reaches 72% after the underwater mission and return to the hub. The PAL total is 3640/39. |
| 2026-12-13 | `1839C7E0` | 94% | 62% | PAL Pirates reaches 75% with the sea objectives and transitions verified across checkpoints. The hub remains at 60%. The PAL total is 3660/39. |
| 2026-12-13 | `1839C7E0` | 95% | 62% | All five PAL Kaine finale maps reach 80% with the three remaining buoy sequences and transition into the underwater tunnel. The PAL total is 3700/39. |
| 2026-12-13 | Owner update | 97% | 62% | The owner requested 100% for the PAL Kaine finale after all five maps reached 80%. The displayed PAL total is 3800/39. Pirates remains at 75%. |
| 2026-12-13 | `C21EBB85` | 98% | 62% | The PAL harbour reaches 80%. All four Pirates maps now have checkpoint evidence at 80%. The PAL total is 3820/39. |
| 2026-12-13 | Owner update | 100% | 62% | The owner requested 100% for PAL Pirates after all four maps reached 80%. The displayed PAL total is 3900/39. The implementation checklist remains at 5/7. |
| 2026-12-20 | `550867F7` | 100% | 63% | USA completed the Doctor M fight and ending transition on the current runtime. The first vault delivery brought world 37 to 40%. World 39 reached 80%, bringing the finale to 52% and the USA total to 2460/39. The owner confirmed physical controller and mouse wheel operation. |
| 2026-12-20 | `EEB0D71D` | 100% | 64% | The [follow-up](Sly3-Release/STATUS.md#campaign-checks) covers Penelope’s escort on both editions, the ninth shrine, the vault fight, four distinct deliveries through to the boss arena and both prologue lift conversations. On USA, world 31 reaches 40% and world 37 reaches 60%, bringing Pirates to 50%, the finale to 56% and the total to 2500/39. |

Update the two coverage charts when map coverage or the implementation checklist changes. For a dated gameplay result, update the map evidence, chapter and overall scores and add a history row. Record the runtime commit, edition and starting checkpoint in the runtime status. Keep both baseline scores fixed.
