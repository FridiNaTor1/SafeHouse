# Import a save into SafeHouse

On the desktop launcher, select Sly 1, Sly 2 or Sly 3, choose the installed region above Play and close the game. Use **Import save** beside **Open save folder**, or drop one file on the game's page. On a PCSX2 folder card you can also select the individual `save1`, `save2` or `save3` file. No extraction step is needed for a ZIP.

Review the source, selected region, episode and play time. Use the arrows to choose between different saves. Confirm once to write the first free slot. An identical save already in the profile reuses its slot. Cancel changes nothing. An imported file may become the newest save shown by Resume Game. The load menu still has the previous slots.

Each game has its own folder. Its regions share the slots. For Sly 2 and Sly 3 the importer checks the installed region's progress table and the record in the file before offering it. When they match, PAL and USA do not need separate downloads. It preserves the entire slot and never edits its region or stamps a different layout onto it. An original PS2 slot does not include SafeHouse mod progress.

Sly 1's save is the same record on the American, European, Japanese and Korean disc, so a card from any of them works with any installed region. The importer checks the record's version, size and the sum the game itself writes over it, and refuses a damaged one. The slot is written as `Saves/slotN.sav`; the preview shows the furthest world played.

## Sources

| Input | What to select |
| --- | --- |
| [PCSX2](https://pcsx2.net/docs/configuration/memcards/) | A file card such as `Mcd001.ps2`, a folder card or a slot. Use the emulator's memory card settings to find the directory. |
| PS2 or compatible emulator | A readable [PS2 memory card](https://www.ps2savetools.com/ps2memcardformat.html) with 512 data bytes per page, with or without the 16 spare bytes. This includes compatible `.card`, `.bin`, `.vm2` and `.mcd` images. |
| Export of one game | An EMS `.psu` or a PS3 `.psv` export of a PS2 memory card save. |
| PS4 or PS5 | A readable PS2 virtual card or a ZIP that already contains one, for example `VMC0.card`. A console backup, an account-bound container and the HD Collection have different formats. |
| SafeHouse | A single plain `saveN` file from the same game, for Sly 1 a `slotN.sav` (ProjectCane's too). |

A damaged save on a memory card is left out; the good ones beside it are offered.

A save state includes emulator memory. Load it in its original emulator first and save through the game's menu. A state, an encrypted container or a file renamed to `.ps2` cannot be used as a memory card. [Sony describes the different storage options for PS4 and PS5](https://www.playstation.com/en-us/support/hardware/ps5-manage-storage-space/).

## Sharing and limits

Keep the original card private. To share progress with permission, send only the chosen slot inside a ZIP, such as `Sly2/save1`. There is no need to share an account, trophy information, a full memory card, a disc image or a user profile. The launcher scans locally and never uploads a save. Only the game record is written, under a slot name chosen by SafeHouse. No archive paths, scripts, artwork or emulator options are installed.

One input at a time, up to 80 MiB. ZIPs can hold at most 4,096 entries and 144 MiB of candidate data. The reader does not recurse into nested archives. This importer does not support HD Collection saves or arbitrary PS4 or PS5 titles.
