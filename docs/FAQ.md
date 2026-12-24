# FAQ and troubleshooting

[Back to the README](../README.md)

## Does SafeHouse include the games?

No. SafeHouse contains no game data. You need your own PlayStation 2 disc image (`.iso`) of each game, made from a disc
you own. The launcher installs the game from it.

## Which discs work?

| Game | Discs |
| --- | --- |
| Sly Cooper and the Thievius Raccoonus | USA (`SCUS-97198`), Europe, Japan and Korea |
| Sly 2: Band of Thieves | USA (`SCUS-97316`), Europe v1.00 and v2.01 (`SCES-52529`), Japan (`SCPS-15090`), Korea (`SCKA-20044`) |
| Sly 3: Honor Among Thieves | USA (`SCUS-97464`), Europe v1.00 (`SCES-53409`) and Korea (`SCKA-20063`). Not supported: the second Korean release (`SCKA-20111`) and the demos (`SCED-53802`, `SCUS-97484`, `SCUS-97527`) |

Use an `.iso` of the whole disc, or a `.chd` made from one. The file's name does not matter: SafeHouse reads the disc
itself. When an image is refused, the launcher says why: another game, an unsupported region, an incomplete image or not
enough free space.

## How do I install Sly 2 on a FAT32 Switch?

Copy `SafeHouse.nro` to `sdmc:/switch/SafeHouse/`. Hold **R** while starting a game to open the Homebrew Menu
with full memory. Launch SafeHouse and choose Sly 2.

The European ISO exceeds FAT32's 4 GiB file limit. Put the raw pieces together in one folder
(`sly2.iso.000`, `sly2.iso.001`, etc.) and select the first part. A CHD that fits on the card also works.
The installer reads either format directly. Keep the source until you have checked that the game starts.

After Clock-La Battle, the installer checks for duplicate files and converts the selected data in disc order.
The MiB counter measures input read, including the movie tracks that the installer strips out. A split ISO
avoids CHD decompression during installation.

New Switch installs keep each world in a single decompressed `.brx` file to reduce SD card writes.
Existing installations still work. For mods that replace individual world parts, keep an installation
with `.world.json` indexes and the corresponding parts.

Allow about **3 GiB free for one language** or **5 GiB for all 11** in addition to the source image on a
card with 32 KiB clusters. Larger clusters can require more space because the game uses thousands of small files.

## Is Sly 3 playable?

Yes, from the USA and European discs. It is the newest of the three ports, so it has had less testing than Sly 1 and
Sly 2: if something looks wrong or a job does not continue, please report it.

If you installed Sly 3 with SafeHouse 0.4 or older, it keeps working as it is. To get the game as separate music, dialog
and movie files (what [mods](MODDING.md) replace), use **Re-extract** on its game page with your disc image; your saves
stay.
Ask questions and follow progress on [Discord](https://discord.com/invite/SfvzvMg7Mk).

## Where are my files?

| | Installed games | Saves, settings and mods |
| --- | --- | --- |
| Linux | `~/.local/share/SafeHouse/installations` | `~/.config/SafeHouse` (Sly 2: `sly2/`) |
| Windows setup | `%LOCALAPPDATA%\SafeHouse\installations` | `%LOCALAPPDATA%\SafeHouse\user` (Sly 2: `sly2\`) |
| Windows portable | `data\installations` beside `bin` | `data\user` beside `bin` |

Until 2026-11-10 these folders had the project's old name (`projectcane` on Linux, `ProjectCane` on Windows). The first start of a newer launcher moves them to `SafeHouse` once: games, saves, settings, mods and logs carry over, and paths stored in the launcher's settings are updated. If both folders exist, files the new folder already has win and differing old versions are kept in `ProjectCane leftovers` inside it; nothing is deleted before it is in the new place. **Settings > Games > Install games to** puts new installations in another folder or on another drive (they go to a `SafeHouse` folder there); **Move…** moves an installed game. The game page's **Open save folder** and **Open game folder** buttons open them. Re-extracting or
uninstalling a game never touches your saves.

### Can I choose where games are installed?

Yes. **Settings > Games > Install games to** picks the default folder or another drive; **Choose a folder…** picks any
folder (with a controller you type the path). New installations go to a `SafeHouse` folder there, as `sly1`, `sly2` and
so on, with other disc regions beside them (`sly1-europe`). The install page shows the exact destination and its free
space under the disc image list; its **Change…** button opens this setting. Installations elsewhere are remembered, so
games installed before the change stay where they are and keep working; changing the setting never moves or deletes game
files. **Move … to the install folder** under a game moves it, and **Use the default folder** goes back to the profile
folder. Saves, settings and logs stay in the profile folders listed above.

### Can SafeHouse find disc images in my own games folder?

Yes. Choose the folder that holds your own `.iso` or `.chd` files in **Settings > Games > Disc images folder** (desktop
versions; on Android and iOS disc images are picked with the system's file picker). The install page then searches it
and its subfolders (up to two levels deep) before the usual folders, and recognizes the supported games and regions. The
search stops after 200 disc images or 20,000 folder entries. Finding a disc does **not** install it; you choose which
one to install. **Stop searching this folder** goes back to the usual folders only.

## How do I update?

The launcher updates itself. At startup it checks GitHub for the latest release; when there is a newer one it shows
what changed and how old your build is ("Your build is N days old") and offers **Update now**, **Later** or **Skip
this version**. **Update now** downloads the new package and replaces the launcher in place: the Windows setup and
portable installs (no need to run Setup again), the AppImage, the `.tar.gz` folder and the macOS app. Your saves and
installed games are never touched.

Turn the check off with **Settings > Launcher > Check for updates**; **Check for updates now** there checks at any
time. You can also download a package from the [Releases page](https://github.com/FridiNaTor1/SafeHouse/releases)
yourself. Releases are tagged `v0.1.<build number>`.

After an update that changed the installed files, a game's page shows **Update needed**: the game is extracted again
from your disc image, and your saves are kept.

## Steam Deck

Install in Desktop Mode (the AppImage is the simplest), open SafeHouse, install your games, then use **Add to Steam**
on each game's page. Exit Steam first, or restart it afterwards, so it picks up the new shortcuts. Back in Game Mode,
the games are in your library with their artwork. Run the Linux package natively; do not force Proton on it.

## The AppImage does not start

Make it executable (`chmod +x SafeHouse-*.AppImage`, or the file's Properties). Without FUSE, run it with
`--appimage-extract-and-run`, or use the `.tar.gz` package and open **SafeHouse**.

## Windows warns about the program

The packages are not code-signed, so Windows SmartScreen may warn the first time. Choose **More info > Run anyway** if
you downloaded it from this repository's Releases page.

## The game runs slowly

- Lower **Settings > Graphics > Internal resolution** and **MSAA**.
- On weak integrated GPUs, **Fullscreen** usually performs better than **Borderless** or **Windowed**.
- A frame-rate limit equal to your monitor's refresh rate (or half of it) with VSync on gives the smoothest result.
- The games need OpenGL 4.3 (Metal on macOS; OpenGL ES 3.2 on Android). They use Vulkan where the driver offers
  Vulkan 1.1 or newer with dynamic rendering, synchronization2 and extended dynamic state (core in 1.3, extensions on
  older drivers) and OpenGL otherwise; if one renderer runs badly on your GPU, try the other in **Settings > Graphics > Renderer**.

## Sly 2 or Sly 3 uses OpenGL instead of Vulkan

On Windows and Linux the games start on Vulkan and switch to OpenGL by themselves when the graphics driver cannot run
it (no Vulkan 1.1 driver, a missing feature such as dynamic rendering, an error while starting). The game's log says why, in a line that starts
with `Vulkan:` or `Renderer:`. After a Vulkan start that failed (a crash or a driver error while starting), **Auto**
stays on OpenGL until a new version of the game: choose **Vulkan** in **Settings > Graphics > Renderer** to try again,
then **Auto** once it works. Deleting `vulkan-start.txt` from the game's folder in your profile does the same.

## The controller does not work, or shows the wrong buttons

SafeHouse uses SDL's controller support and SDL_GameControllerDB. Steam Input can rename a controller; if the prompts
are wrong, pick a style in **Settings > Launcher > Button prompts**, or turn on **Original PlayStation Icons** in the
controls settings. Bindings for keyboard, mouse and controller are in each game's **Controls** settings.

## Reporting a bug

1. Turn on **Save logs** in **Settings > Advanced**.
2. Reproduce the problem.
3. Open **Log folder** there and attach `launcher.log` to an [issue](https://github.com/FridiNaTor1/SafeHouse/issues),
   with the game, its region and what you were doing.

A game that crashed or stopped responding leaves a report in the log folder even with **Save logs** off: the
launcher shows "closed unexpectedly" with an **Open log folder** button. Attach `last-failure.log` (the game's last
output) and the newest `Sly2-Release-crash-<date>.txt` / `.dmp` (Windows: the crash's stack and a minidump; a game
that stopped responding writes `-hang-` files) to the issue.

Stuck in a job in Sly 2? With **Debug mode** on, **F9** completes the current job (see
[DEBUG-MENU.md](DEBUG-MENU.md#debug-keys)); its log line names the job, which helps the report.
