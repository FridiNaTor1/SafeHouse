# Trophies (Bentley's Hackpack, Sly 4)

Formats and code only: no trophy names, details or icons are in git; they come from the user's own trophy pack at
install time. Sly 1-3 have no trophies yet (user decision, 2026-12-01).

## User decisions (2026-12-01)

- Trophies for the Hackpack and Sly 4 only for now.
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
- `trophy_ui.cpp`: the popup (top right of the 16:9 picture, slides in, 4 s; icon, grade cup, "Trophy unlocked",
  name) and the Trophies list (set icon + title, progress bar, per-grade counts, one row per trophy: icon greyed when
  locked, a hidden locked trophy shows "Hidden trophy" and no detail; date or "Locked"; sync state; Back). Pad (Up /
  Down with repeat, L1 / R1 page, Circle / Triangle / Start back), mouse (wheel, hover, click Back, right click back),
  touch / drag scroll. Text: the game's list font as is; where it lacks a letter (the games' clean fonts have no
  accents) the same font with Latin accents taken off; Cyrillic etc. from another loaded font (`gui::Font_All`).
- `trophy_text.cpp`: the UI texts in the Hackpack's 13 languages (+ en-GB, pt-BR via their base) which include Sly 4's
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

## Unlock logic (the original's call sites)

PS3 API: `sceNpTrophyUnlockTrophy` (NID 0x8ceedd21) is called only from each game's trophy thread, fed by a queue.

### Bentley's Hackpack

`GiveAward(name)` (FUN_00434a28) -> Awards.xmb `Number` -> trophy id, called from the save block's checks
(FUN_0007ec00 / 7edf0 / 7eff0 / 7f6c8 / 7f8b8 / 7f3a0 against `Game.Awards.*`) and the FrontEnd director's GiveAward
(the basement band). These were already ported (game/progress.cpp `CheckAwards`, world_game.cpp); the port's
`Achievements_Unlock` (which wrote `achievements.txt`) now unlocks into the shared store (an old achievements.txt is
imported once). Only Bentley-Release's `Game_Init` turns it on: as Sly 4's hacking-mission guest the same checks run
against the Hackpack's save block and must not touch Sly 4's set. The trophy titles were removed from the source.

### Sly 4 (US EBOOT, its Ghidra export)

Queue push FUN_004fb520; callers: FUN_000b27b4 (by award name hash -> Awards.xmb map), FUN_000b277c (by number),
FUN_000b2ae0 (SpecialWeaponHit), FUN_000b0ff8 (TUS cross-platform restore: replaced by our ShadowNet sync).

Director action GiveAward (FUN_0007c8c8: `AwardName` hash, else `AwardNum`) -> ported in game/job.cpp: 20 awards in the
job scripts (the five "meet the ancestor", the five episode completes, CostumeFirst / CostumeAll, EnglandBossReveal,
JapanBossNoDamage, ArabiaCopterNoDamage, WestBeerNoFail, ArabiaDanceNoFail, EnglandClimbFast, EnglandArcheryNoFail,
EpilogueComplete). Checked: Breakout's "Free Rioichi!" -> JapanMeetRioichi (ctest sly4-trophy-award).

Code-side awards (FUN_000b27b4 with a constant), status:

| Award (id) | Original | Condition | Port |
|---|---|---|---|
| ThiefNetBuyFirst (17), ThiefNetBuyAll (42) | FUN_0049e15c (purchase) | bought >= 1; bought == upgrades on sale | progress::Buy |
| MaskFirst (21), MaskAll (47) | FUN_002e58c8 (mask collected) | masks of every episode >= 1; >= Game.Episode.MaxMasks (50) | progress::CollectMask |
| Treasures (26) | FUN_002e6320 (treasure stolen) | treasure bits of every episode >= Game.Episode.TreasureAwardNumTreasures (20) | progress::CollectTreasure |
| HighScoreFirst (23), HighScoreAll (48) | FUN_002e6a88 | arcade top scores beaten >= 1; > 5 | open: hideout arcades not ported |
| ArcadeFirst (25), ArcadeAll (46) | FUN_002e619c | arcades repaired == 1; > 5 | open |
| CostumeDoorFirst (24) | FUN_002e2b34 | first costume gate | open |
| IceAgePenguins (35) | FUN_002e5180 | block +0x197 counter >= PenguinAwardNumPenguins | open |
| Compass (18) | FUN_0029a978 | block +0x192 counter >= tune | open |
| Slam (33) | FUN_00146230 | +0x196 counter >= tune | open |
| PocketBomb (34) | FUN_002bcadc | +0x195 counter (saturating at 255) >= EntityComp.Wheelchair.Remote.BombPocket.AwardNumBombs (60) | Actors::countPocketBomb (progress value PocketBombs) |
| StealthTakedown (41) | FUN_0013d530 | +0x194 counter >= tune | open |
| PickpocketA (22), PickpocketB (45) | FUN_00268158 | unique items == tune values | open |
| SuperShot (37) | FUN_002caa90 | hits in window >= tune | open |
| Glider (36) | FUN_0014de88 | glide time >= tune | open |
| AlterEgoNoFail (40) | FUN_00175cf0 | Alter Ego done without level-up | open |
| IceAgeMontageNoFail (27) | FUN_00339998 | montage state 5 without fail | open |
| PingPong (29) | FUN_003ce128 | a rally of Mechanic.PingPong.Award.NumHits (10) human hits sets the hideout's bit in profile +400 (6 hideouts: Arabia, England, IceAge, Japan, West, Paris); all NumLevels (6) bits | done: game/pingpong.cpp `rallied`; the bits in the progress value "PingPongHideouts"; unchecked in a real 10-hit rally |
| Maps (31) | FUN_0048bf48 | maps seen > 0x22 | open |
| SpecialWeaponHit (43) | FUN_000b2ae0 | special weapon hit flags 0x400 / 0x800 | open |
| JapanSafe .. ArabiaSafe (3, 6, 9, 12, 16) | director GiveAward in the hub levels | the safe instance's open script h_675c8395 (`<Episode>_OpenSafe`, state "open"); the hub's StartLevel when the episode's safe state reads "disabled" | game/job.cpp openSafe / StateVar h_cfc9ee8e |

"open": that gameplay is not in the port yet; whoever ports it calls `cane::sly4::awards::Give("<name>")` at the same
point (game/awards.h). The platinum (0) is the PS3 system's rule (the game cannot unlock it: "Platinum trophy cannot be
unlocked"), done by the store.

**The safes**: the award is data, in the hub levels' cooked directors (not in
the loose Scripts XMBs the first search covered): Japan Village's safe instance `INST_Safe1` carries `h_675c8395="Japan_OpenSafe"`
(also England / West / IceAge / Arabia), whose state "open" runs `GiveAward AwardName="JapanSafe"`; the Village's StartLevel
reads the episode's safe state (`h_cfc9ee8e StateVar`, FUN_0007c40c: the 3-bit state through the table 0xac4e50 available /
0x9f632718 / active / disabled / inactive) and gives the award again on "disabled" (opened). Ported: Job::Impl::openSafe
(the episode's safe state 3, then the instance's open script) and the StateVar action. The safe's own play (Entity.Safe:
the bottle code, the dial) is not ported yet, so nothing opens a safe in play; `SLY4_OPEN_SAFE=FRAME:INSTANCE` (developers)
opens one.

## ShadowNet

Server (server/shadownet, version 1.1.0): migration 2 `trophies` (account, game, trophy id, earliest unlock, platform,
version, synced_at); `GET /v1/trophies`, `GET|PUT /v1/trophies/{game}` (union merge; ids checked against the set size
in games.TROPHY_GAMES; implausible times stored as the upload time; 240 PUTs/hour; signed in is enough); in the
account export and deleted with the account; `/v1/games` lists `trophies` per game. pytest: 17 passed (3 new).

Client: `shadownet/trophies.h` (the file format, the merge, the locked read-modify-write, get / put / sync); the games
sync at start, after every unlock (offline: the file stays `dirty`, retried), the launcher at sign-in and when its
Trophies tab opens. Checked against a local server (uvicorn + SQLite, 127.0.0.1): two devices, union with the earliest
time, the offline queue, and Bentley-Release itself (start sync, then the stage win's trophy uploaded).

## Launcher

ShadowNet page: a Trophies section (signed in: synced; signed out or no ShadowNet: "Trophies on this device" under the
forms), per game: count, progress, grades, sync state, the list with icons from the install (main.cpp
`trophyIconLoader`). Fixtures `shadownet:trophies` / `shadownet:trophies-local` (scripts/screenshot-launcher.sh).
11 new strings in all 15 launcher languages (test-launcher-l10n.py PASS, --l10n-check no missing glyphs).

## Tests

- ctest `trophies` (cane-trophy-tests): the store, the platinum rule, the languages, the TRP reader / converter on
  synthetic packs (checksum, ESFM refusal, v1, entities, manifest, RPCS3 folder).
- ctest `shadownet-client`: merge / covered / the local file (threads, damaged file).
- ctest `bentley-trophy-stage` (BENTLEY_TEST_INSTALL): System Cracker A won on autoplay with 99 tokens preset ->
  trophy 10 (Tokens1) and no other.
- ctest `sly4-trophy-award` (SLY4_TEST_INSTALL): the Breakout goal -> GiveAward JapanMeetRioichi -> trophy 1.
- server pytest (`test_trophies_*`).
