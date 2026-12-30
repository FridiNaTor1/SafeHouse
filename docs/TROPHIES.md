# Trophies (Sly 1, 2 and 3, Bentley's Hackpack, Sly 4)

Hackpack and Sly 4: no trophy names, details or icons are in git; they come from the user's own trophy pack at install
time. Sly 1, 2 and 3: the sets come with SafeHouse.

## Sly 1, 2 and 3

The three sets of The Sly Collection on the PS3, 36 trophies each (0 is the platinum: every other one is there).

| Game | Set | Names, texts, pictures |
|---|---|---|
| Sly 1 | NPWR01435_00 | `assets/trophies/sly1.json`, `sly1.png` |
| Sly 2 | NPWR01433_00 | `assets/trophies/sly2.json`, `sly2.png` |
| Sly 3 | NPWR01490_00 | `assets/trophies/sly3.json`, `sly3.png` |

The installs are of the PS2 games, which have no trophy pack, so these three sets come with SafeHouse (an exception by
the project's owner; the credit is in `assets/trophies/NOTICE.md`). `tools/make-trophy-assets.py` makes the files from
the collection's packs. Names and texts stand as in the original, its mistakes too. The sets have 13 of our 15
languages; Polish and Russian (`own` in the json) are SafeHouse's own words and wait for a native speaker's look.

Earned no matter what: with cheats, mods and the debug menu too. No sound at all.

### In a game

`ape-common/trophies/sly_trophies.h` is the one interface for the three games; its first lines say how to use it. In
short: a mark is set where a value that counts may have changed, and only after a mark the game is asked once per frame
what its state proves now. Without news a frame costs a look at one number. The file, the platinum and the sync are the
store's (below), the same as the Hackpack's.

- The message is one line at the right of the HUD's box (it follows HUD Placement), under the counters: picture, cup,
  "Trophy unlocked", name. It is made as a finished picture on a thread of its own with its own letters (`names-latin.ttf`,
  `names-cjk.otf`), so that every language shows in every region's game, and drawn by the game as one textured quad in
  every renderer. Several come one after the other. During films, scenes, conversations, prompts, menus and loading it
  waits. `Settings.ini [Display] Trophy Messages=Off`, or the launcher's Display settings, hide it.
- A loaded save: everything that it proves is given at once, with one line ("12 trophies from this save"). Only the save
  that becomes the running game counts, never one that a menu, the save import or a downloaded cloud save looks into.
- The Trophies page: "Trophies" in the pause menu (Sly 1 under Options..., Sly 2 before Exit to Desktop, Sly 3 beside
  Graphics) and in the title's options (Select) menu. It is the Hackpack's page: `trophy_page.cpp` has what is on it,
  where it is and how it moves, for every game; `trophy_ui.cpp` draws it with ape gui, `sly_page.cpp` for the three Sly
  games. When it opens, a worker makes one picture with every text, icon and shape that the page can show; a frame is
  then about a hundred rectangles out of it, which each game draws in its own way (`page::Draw`). The menu under it has
  no input and the game stays paused. Up / Down with the menus' repeat, L1 / R1 a page, Triangle, Circle or Start back;
  mouse and touch: hover, drag, wheel, a tap on Back, the right button back. The header has the set's picture in the
  Hackpack (from the player's install) and the platinum trophy's in the three Sly games. It is up to 1040 units wide (a
  picture is 720 high) and keeps out of the places of a phone's on-screen buttons. Its size and place do not follow HUD
  Placement: it is a full page in the middle. Tests: `SLY2N_TROPHYPAGE=1` (Sly 2, Sly 3), the menus' own entry in Sly 1,
  `SLY2N_TOUCHPANEL=1` the phone's layout on a PC.
  Fingers on a phone: while the page is open the on-screen pad (`TouchContext::Page`) keeps the menus' buttons, and a
  finger that lands on none of them is the page's (`platform/page_finger.h`, `touch_page.h`): nothing steers or turns.
  `SLY2N_TOUCHSCRIPT="frame:x,y[>x2,y2][+N];..."` runs such fingers through the pad's layout on a PC (pixels; frames of
  the page). The Hackpack reads its fingers itself (its `game/touch.cpp`, `BENTLEY_TOUCH_SCRIPT`).
- `cmake/trophies.cmake`: `cane_trophies(TARGET sly1)` gives a game the module and defines `CANE_TROPHIES`. The Sly 1
  fork's part (`Sly1-Release/safehouse/trophies.cpp`) is empty without it, so another project that builds the fork has
  no trophies.

### What each trophy asks for

Found by watching which values of the running game the PS3 version looks at, and compared with the PS2 games' own data:
the same names of missions, the same flags. A mission counts from the moment when its (last) task is solved.

**Sly 1** (`Sly1-Release/safehouse/trophies.cpp`)

| Trophies | Condition |
|---|---|
| 9 Sucker Punched! | the game runs |
| 2 Coin Collector, 3 Coin Recycler, 4 Coins, Coins Everywhere! | 1, 60, 99 coins at once in the counter (the 100th gives a charm or a life and starts again at 0) |
| 1, 5-8, 10-20 | that page or blueprint is taken out of its vault: 1 the police file, 5 / 6 / 7 / 18 the blueprints of the snowy, watery, Muggshot's and voodoo worlds, 8 Explosive Hat, 10 and 13 the shadow and slow motion upgrades, 11 Slytunkhamen's move, 12 the dive, 14 Slow Motion Jump, 15 Replica, 16 Coin Magnet, 17 Defy Gravity, 19 Speed Up the Clock, 20 Water Safety |
| 25 Time Stopper, 28 Complete Darkness, 35 Nimble Like A Thief | both slow motion pages; both shadow pages; both dive pages |
| 30 Meeting The Ancestors, 32 Greedy Raccoon | all four blueprints; everything of every vault |
| 34 Bottle Hoarder | every clue bottle of a level |
| 26, 27, 29, 31 | the first world, Muggshot's, the voodoo one, Clockwerk's is entered |
| 21-24, 33 | Raleigh's, Muggshot's, Mz. Ruby's, the Panda King's, Clockwerk's world is complete |

**Sly 2**

| Trophies | Condition |
|---|---|
| 12 / 16 / 26 / 31 | 100 / 500 / 1,000 / 1,500 coins in the purse now (not over the whole game) |
| 2 / 3 / 4 | 15 / 20 / 30 clue bottles of one episode |
| 5, 6, 7, 8, 18, 19, 20, 30, 33, 34 | the item is owned (its number in the save's list of items): 5 Diablo Fire Slam 0x13, 6 Hover Pack 0x0C, 7 Raging Inferno Flop 0x16, 8 Paraglider 0x1B, 18 Fists of Flame 0x0F, 19 Snooze Bomb 0x09, 20 Combat Dodge 0x18, 30 Alarm Clock 0x1A, 33 Trigger Bomb 0x07, 34 Silent Obliteration 0x1C |
| the others | a task of a mission is solved, below |

| Trophy | Task | Trophy | Task |
|---|---|---|---|
| 1 | t1_bug_complete | 21 | t1_dimitri_boss_fight |
| 9 | t0_van_escape | 22 | t6_heist_rc_chopper_2 |
| 10 | t2_heist_dance | 23 | t3_boss_pool |
| 11 | t4_pickpocket_item_3_complete | 24 | t5_heist_boss_1_battle |
| 13 | t5_heist_free_carmelita_hack | 25 | t5_heist_boss_2_battle |
| 14 | t6_carmelita_key_3 | 27 | t6_heist_complete |
| 15 | t6_kidnap_bearcubs_throw_in_cage2 | 28 | t7_boss_battle_phase4 |
| 17 | t4_hack_station6 | 29 | t7_robot_war_sly_get_costume |
| 32 | t8_debris_bash_head | 35 | t8_murray_open_head |

**Sly 3**

| Trophies | Condition |
|---|---|
| 15 / 27 / 32 | 500 / 1,000 / 2,500 coins in the purse now |
| 29 / 28 / 35 | the game's own percentage is 50 / 75 / 100 |
| 13, 16, 18, 30, 31, 33, 34 | the item is owned: 13 Alarm Clock 0x08, 16 Paraglider 0x1B, 18 Shadow Power 2 0x22, 30 Spin Attack 3 0x2B, 31 Jump Attack 3 0x2E, 33 Diablo Fire Slam 0x18, 34 Hover Pack 0x0B. For an item that the running mission is about to hand out, the mission's state counts |
| the others | a task of a mission is solved, below |

| Trophy | Task | Trophy | Task |
|---|---|---|---|
| 1 | t0_jbintro_land_beast | 12 | t5_love_lead_milestone_6 |
| 2 | t1_recon_tumble_lock | 14 | t5_treasure_complete |
| 3 | t1_disguise_gate1_complete | 17 | t6_boss_carmelita |
| 4 | t2_recon_complete | 19 | t1_heist_disguise_complete |
| 5 | t2_dumptruck_complete | 20 | t1_heist_complete |
| 6 | t6_vault_complete | 21 | t3_heist_complete |
| 7 | t1_canal_chase_complete | 22 | t3_muggshot_complete |
| 8 | t2_heist_complete | 23 | t4_heist_complete |
| 9 | t3_hangar_defense_chopper | 24 | t5_heist_complete |
| 10 | t2_bar_brawl_complete | 25 | t5_squid_complete |
| 11 | t4_zombies_complete | 26 | t6_boss_complete |

## User decisions (2026-12-01)

- Trophies for the Hackpack and Sly 4 (Sly 1, 2 and 3: 2026-12-30, above).
- Cosmetic: earned no matter what. Debug mode, cheats and mods do not block them (leaderboards still refuse those).
- Local first: each game keeps its progress in a file next to its saves and works offline without an account. Signed
  in to ShadowNet, the set syncs with the account (union, earliest unlock time kept, nothing ever lost), across
  devices and platforms.

## The trophy packs

| Game | Set | Source | TRP |
|---|---|---|---|
| Bentley's Hackpack | NPWR04194_00, 15 trophies (13 bronze, 1 silver, 1 gold), no platinum, policy "small" | the PSN .pkg's `TROPDIR/NPWR04194_00/TROPHY.TRP` (or the RPCS3 game folder's) | version 2, 32 entries, SHA-1 at 0x1C |
| Sly 4 | NPWR03581_00, 50 trophies (platinum id 0; every other `pid="000"`) | the disc's `PS3_GAME/TROPDIR/NPWR03581_00/TROPHY.TRP` | version 1, 67 entries, no SHA-1 |

Both packs are unencrypted: TROPCONF.SFM / TROP*.SFM are plain XML (with a `Sce-Np-Trophy-Signature` comment) and the
PNGs plain PNG. Encryption only comes with the later `.ESFM` packs (PS Vita style, some late PS3 titles): the reader
refuses those with a clear message. A version 2+ pack's SHA-1 (whole file with the field zeroed) is checked.
Language files: `TROP.SFM` (default) and `TROP_<nn>.SFM` per PS3 system language (00 ja, 01 en, 02 fr, 03 es, 04 de,
05 it, 06 nl, 07 pt, 08 ru, 09 ko, 10 zh-Hant, 11 zh-Hans, 12 fi, 13 sv, 14 da, 15 no, 16 pl, 17 pt-BR, 18 en-GB,
19 tr). Both packs carry 15 languages (default + 02-08, 12-18).

## Install (File Extractor/trophy_pack.h)

`installations/<game>/trophies/`: `trophies.json` (`version` 1, `npcommid`, `languages`, `title` per language, per
trophy `id`, `grade`, `hidden`, `pid`, `icon`, `name` / `detail` per language), `ICON0.PNG`, `icons/TROPnnn.PNG`.
`installation.json` gets `"trophies": {"version", "npcommid", "count", "languages"}` and the files in `files` (so
`safehouse --verify` covers them).

- Fresh installs write it (Hackpack: from the package / game folder; Sly 4: from the disc; both fall back to RPCS3's
  installed copy `dev_hdd0/home/<user>/trophy/<NP>/`). Optional: a pack that cannot be read never fails an install.
- **Upgrade in place, without an asset-version bump** (deliberate): `cane-extractor --game hackpack|sly4 --output DIR
  --add-trophies [--source S]` adds the folder to an existing install (written beside, swapped in, manifest last).
  The launcher runs it once per run before Play when the install has no `trophies` (backend.h
  `addTrophiesIfMissing`), from the source the install records or RPCS3's copy; a failure only logs. A bump of the
  asset version would make Play require the source again (the Hackpack's upgrade re-reads the package: phones would
  have to pick their files again) and block play for a cosmetic feature.
- `platform/ps3disc.h` now also indexes `PS3_GAME/TROPDIR/<NP>/TROPHY.TRP` as `../TROPDIR/<NP>/TROPHY.TRP` (images and
  folders); only Sly 4's installer iterates the file list (MOVIES/ only).

## Runtime (ape-common/trophies, shared)

- `trophies.h/.cpp`: the set (installed data; without it the built-in size, ids only), the local file through
  `shadownet/trophies.h`, `Unlock(id)` (once; queues the popup; then the platinum check and a sync), the PS3 system's
  platinum rule (every trophy with `pid` = the platinum earned), the ShadowNet sync (at start, after every unlock,
  retried every 3 min while pending).
- `trophy_page.cpp`: the Trophies list's content, layout and input, the same in every game.
- `trophy_ui.cpp`: the popup (top right of the 16:9 picture, slides in, 4 s; icon, grade cup, "Trophy unlocked",
  name) and the Trophies list (set icon + title, progress bar, per-grade counts, one row per trophy: icon greyed when
  locked, a hidden locked trophy shows "Hidden trophy" and no detail; date or "Locked"; sync state; Back). Pad (Up /
  Down with repeat, L1 / R1 page, Circle / Triangle / Start back), mouse (wheel, hover, click Back, right click back),
  touch / drag scroll. Text: the game's list font as is; where it lacks a letter (the games' clean fonts have no
  accents) the same font with Latin accents taken off; Cyrillic etc. from another loaded font (`gui::Font_All`).
- `trophy_text.cpp`: the UI texts in the Hackpack's 13 languages, Japanese and Korean (+ en-GB, pt-BR via their base) which include Sly 4's
  four; names / details come from the pack in the game's language (fallback: base language, then the pack default).
- Speedrunner mode: the launcher writes `trophies_dir.txt` into the temporary user folder, so trophies earned in a
  speedrun land in the real `<user>/Saves/trophies.json` (or `SAFEHOUSE_TROPHIES_DIR`).

## The Hackpack main menu's board (5 rows)

The main menu (HUDMenu `MainPauseMenu`, state `Main`) authors three rows 70 apart on the board's `Default` size; the
port adds Trophies and Exit Game. The original lengthens this board per page through the state's `SizeX` / `SizeY`
(Default / A / B: the `PauseMenu_*Expand*` clips): Options_Game, five rows 70 apart in the same 0.006 scale, is `B` `B`.
`ape::Hud_FitMenuState` (ape-common/world/hud.cpp) gives a lengthened page the size the HUD's own definition gives the
state whose list spans at least as much (the smallest such; the list span = the focusable rows first to last times the
text frame's scale), stored in `Hud::sizeFor` and used by the 3D layer's `stateSize`. The main menu's five rows
(1.68 world units) get `B` `B` like Options_Game; Options and back keep it. Before / after:
`build/qol-shots/trophies/menufit_BEFORE_*.png`, `menufit_*.png` (16:9, 32:9, 4:3, every language).

The pause menu (HUDMenu `PauseMenu`, `pausemenu.cpp`; a stage's and the hub's) has Trophies above Exit / Exit Game. Its
board gets the original's next size: a stage's six rows 60 apart `A` `A`, the hub's four `A` `Default` (long translations
of the last row). A page turn first goes back to the original's size, where every size's clip starts. The page opens over
the paused menu, which only hides; as Sly 4's guest the minigames have no such row.

## Unlock logic (the original's call sites)

The original gives a trophy only from the game's own trophy thread, fed by a queue.

### Bentley's Hackpack

`GiveAward(name)` -> Awards.xmb `Number` -> trophy id, called from the save block's checks (against `Game.Awards.*`)
and the FrontEnd director's GiveAward (the basement band). These were already ported (game/progress.cpp `CheckAwards`, world_game.cpp); the port's
`Achievements_Unlock` (which wrote `achievements.txt`) now unlocks into the shared store (an old achievements.txt is
imported once). Only Bentley-Release's `Game_Init` turns it on: as Sly 4's hacking-mission guest the same checks run
against the Hackpack's save block and must not touch Sly 4's set. The trophy titles were removed from the source.

### Sly 4

An award is given by its name's hash (through Awards.xmb's map), by its number, by a hit with a special weapon, or by
the original's cross-platform restore (here: the ShadowNet sync).

Director action GiveAward (`AwardName` hash, else `AwardNum`) -> ported in game/job.cpp: 20 awards in the
job scripts (the five "meet the ancestor", the five episode completes, CostumeFirst / CostumeAll, EnglandBossReveal,
JapanBossNoDamage, ArabiaCopterNoDamage, WestBeerNoFail, ArabiaDanceNoFail, EnglandClimbFast, EnglandArcheryNoFail,
EpilogueComplete). Checked: Breakout's "Free Rioichi!" -> JapanMeetRioichi (ctest sly4-trophy-award).

Awards given by the game's code, status:

| Award (id) | When | Condition | Port |
|---|---|---|---|
| ThiefNetBuyFirst (17), ThiefNetBuyAll (42) | purchase | bought >= 1; bought == upgrades on sale | progress::Buy |
| MaskFirst (21), MaskAll (47) | mask collected | masks of every episode >= 1; >= Game.Episode.MaxMasks (50) | progress::CollectMask |
| Treasures (26) | treasure stolen | treasure bits of every episode >= Game.Episode.TreasureAwardNumTreasures (20) | progress::CollectTreasure |
| HighScoreFirst (23), HighScoreAll (48) | a hideout arcade's score | arcade top scores beaten >= 1; > 5 | open: hideout arcades not ported |
| ArcadeFirst (25), ArcadeAll (46) | an arcade repaired | arcades repaired == 1; > 5 | open |
| CostumeDoorFirst (24) | a costume gate | first costume gate | open |
| IceAgePenguins (35) | penguins | the save's counter >= PenguinAwardNumPenguins | open |
| Compass (18) | compass | the save's counter >= tune | open |
| Slam (33) | slam | the save's counter >= tune | open |
| PocketBomb (34) | a pocket bomb | the save's counter (saturating at 255) >= EntityComp.Wheelchair.Remote.BombPocket.AwardNumBombs (60) | Actors::countPocketBomb (progress value PocketBombs) |
| StealthTakedown (41) | a stealth takedown | the save's counter >= tune | open |
| PickpocketA (22), PickpocketB (45) | an item picked from a pocket | unique items == tune values | open |
| SuperShot (37) | shots that hit | hits in window >= tune | open |
| Glider (36) | gliding | glide time >= tune | open |
| AlterEgoNoFail (40) | Alter Ego | Alter Ego done without level-up | open |
| IceAgeMontageNoFail (27) | montage | montage state 5 without fail | open |
| PingPong (29) | table tennis | a rally of Mechanic.PingPong.Award.NumHits (10) human hits sets the hideout's bit in the profile (6 hideouts: Arabia, England, IceAge, Japan, West, Paris); all NumLevels (6) bits | done: game/pingpong.cpp `rallied`; the bits in the progress value "PingPongHideouts"; unchecked in a real 10-hit rally |
| Maps (31) | maps | maps seen > 0x22 | open |
| SpecialWeaponHit (43) | special weapon | a special weapon hit, of two kinds | open |
| JapanSafe .. ArabiaSafe (3, 6, 9, 12, 16) | director GiveAward in the hub levels | the safe instance's open script h_675c8395 (`<Episode>_OpenSafe`, state "open"); the hub's StartLevel when the episode's safe state reads "disabled" | game/job.cpp openSafe / StateVar h_cfc9ee8e |

"open": that gameplay is not in the port yet; whoever ports it calls `cane::sly4::awards::Give("<name>")` at the same
point (game/awards.h). The platinum (0) is the PS3 system's rule (the game cannot unlock it: "Platinum trophy cannot be
unlocked"), done by the store.

**The safes**: the award is data, in the hub levels' cooked directors (not in
the loose Scripts XMBs the first search covered): Japan Village's safe instance `INST_Safe1` carries `h_675c8395="Japan_OpenSafe"`
(also England / West / IceAge / Arabia), whose state "open" runs `GiveAward AwardName="JapanSafe"`; the Village's StartLevel
reads the episode's safe state (`h_cfc9ee8e StateVar`: available, one without a known name, active, disabled, inactive)
and gives the award again on "disabled" (opened). Ported: Job::Impl::openSafe (the episode's safe state 3, then the instance's open script) and the StateVar action. The safe's own play (Entity.Safe:
the bottle code, the dial) is not ported yet, so nothing opens a safe in play; `SLY4_OPEN_SAFE=FRAME:INSTANCE` (developers)
opens one.

## ShadowNet

The account keeps each game's trophies: a number and the time it was earned. What a device hands in is merged with what
is there (the earliest time counts, nothing is ever lost), and the answer is the whole set.

Client: `shadownet/trophies.h` (the file format, the merge, the locked read-modify-write, the sync) over
`shadownet::Client::trophies`; the games sync at start, after every unlock (offline: the file stays `dirty`, retried), the
launcher at sign-in and when its Trophies tab opens. `scripts/test-shadownet.py` checks it against a private server: two
devices, all 50 of Sly 4, all 36 of Sly 1, 2 and 3, the earliest time, and a trophy that waits until the server is back.

## Launcher

ShadowNet page: a Trophies section (signed in: synced; signed out or no ShadowNet: "Trophies on this device" under the
forms), per game: count, progress, grades, sync state, the list with icons from the install (main.cpp
`trophyIconLoader`). Sly 1, 2 and 3 are always there, installed or not: their sets are in the launcher
(`cane_trophy_sets`). Fixtures `shadownet:trophies` / `shadownet:trophies-local` (scripts/screenshot-launcher.sh).
11 new strings in all 15 launcher languages (test-launcher-l10n.py PASS, --l10n-check no missing glyphs).

## Tests

- ctest `trophies` (cane-trophy-tests): the store, the platinum rule, the languages, the TRP reader / converter on
  synthetic packs (checksum, ESFM refusal, v1, entities, manifest, RPCS3 folder).
- ctest `sly-trophies` (cane-sly-trophy-tests): the three sets, the message in all 15 languages, the marks, a loaded save
  in one line, the platinum.
- `tools/sly1-ready.sh BIN OUT trophies`: all 36 of Sly 1 from the values of the running game, then two saves: nothing
  while the Load Game menu shows them, what they prove once they are loaded. USA, Europe, Japan and Korea give the same 36.
- ctest `shadownet-client`: merge / covered / the local file (threads, damaged file).
- ctest `bentley-trophy-stage` (BENTLEY_TEST_INSTALL): System Cracker A won on autoplay with 99 tokens preset ->
  trophy 10 (Tokens1) and no other.
- ctest `sly4-trophy-award` (SLY4_TEST_INSTALL): the Breakout goal -> GiveAward JapanMeetRioichi -> trophy 1.
- `scripts/test-shadownet.py`: the sync against a private server.
