# Features

[Back to the README](../README.md)

SafeHouse plays the games as the PlayStation 2 originals did, and adds options a PC player expects. Every addition
can be turned off where it changes how the game looks or plays.

## The launcher

- **One window for every game:** Sly 1, Sly 2, Sly 3 and Bentley's Hackpack (Thieves in Time is in development and has
  nothing to play yet). Mouse, keyboard and controller navigation, with on-screen keyboard and button prompts for the controller in
  use.
- **Install from your disc image:** pick or drag in an `.iso`. The launcher identifies the game and the region, checks
  the free space and that the image is complete, then installs and verifies it. An image of another game is refused
  with an explanation.
- **Several regions:** Sly 1 from the USA, Europe, Japan and Korea; Sly 2 from the USA, Europe (v1.00 and v2.01),
  Japan and Korea; Sly 3 from the USA, Europe and Korea. With more than one region installed you choose which one
  **Play** starts; saves are shared.
- **Languages:** the European discs' languages are offered in the game's own options. Sly 2 and Sly 3 share every
  language between their regions: import another region's text, voices and cutscene sound from its disc image, choose
  the language on the title screen, or remove it again (**Settings > Games > Languages**).
- **Add to Steam:** adds a shortcut that starts the game directly, with library artwork, to every Steam account on the
  computer (exit Steam first, or restart it afterwards). **Add desktop shortcut** does the same on the desktop.
- **Settings for each game:** display, graphics, audio, controls and more, edited while the game is closed.
- **Collection Style Launcher:** if you own *The Sly Collection* (PS3), import its own game-select menu from your
  disc (Settings > Launcher: the disc image, a `.zip` of it, or the extracted disc) and start the games from it: its
  scene, logos, sounds and music, with the games you installed. Quitting a game brings you back to it. Nothing of
  that menu comes with SafeHouse, so the style is only there once you imported it.
- **Automatic updates:** the launcher checks for new versions and updates itself.
- **Your files stay put:** installed games, saves and settings live in your profile folder and survive updates and
  re-installs ([where](FAQ.md#where-are-my-files)).

## Display and performance

- **Widescreen and super ultrawide:** any aspect ratio up to 32:9. The 3D picture widens; menus and other 2D screens
  stay at 4:3 in the middle, as the originals drew them.
- **Frame rate:** 30, 60, 90, 120 or 240 FPS, or the monitor's maximum refresh rate. The game runs at the same speed
  at every setting. VSync, MSAA and the internal resolution are options too.
- **Draw distance (Sly 2):** an option to draw distant objects further than the original.
- **Long shadows (Sly 2):** characters' shadows from low lights (the title screen's window, some interiors) reach the
  floor in full instead of ending in a straight cut, which shows most at wide aspect ratios.
  **Settings > Graphics > Long shadows**; off gives the original's shadows exactly.
- **Low-end GPUs:** weak integrated graphics start at a lower internal resolution on first launch.
- **Vulkan (Sly 2, Sly 3):** on Windows and Linux (Steam Deck included) the games render with Vulkan, and switch to
  OpenGL by themselves when the graphics driver cannot run Vulkan. **Settings > Graphics > Renderer** offers Auto,
  Vulkan and OpenGL. macOS renders through Metal, the Switch through deko3d.
- **Wii U (Sly 2 only):** a zip for the SD card of a console with Aroma, or [from source](BUILDING.md#wii-u); tried with the European 2.01 disc on one console.

## Controls

- **Remappable keyboard, mouse and controller** bindings, in the launcher's settings and in Sly 2's own Controls page.
- **Advanced Input Mapping (Sly 2)** is an optional mode for binding keyboard, mouse and controller inputs to
  individual actions, including character moves, gadgets, vehicles and minigames.
- **Mouse camera and aim** with their own sensitivities.
- **Per-view invert options (Sly 2):** invert the camera, the binocucom and the turrets separately, for the controller
  and for the mouse.
- **Controller prompts:** PlayStation (PS2 / PS4 / PS5), Xbox, Nintendo, Steam Deck, Steam Controller and keyboard
  icons, following the device you use, or the games' original PS2 icons on every device.
- **Controller vibration** with the original rumble patterns, on Xbox, PlayStation, Steam Deck and other SDL
  controllers. **Settings > Controls > Controller vibration** turns it off for every game.
- **Menus with the mouse (Sly 2):** hover and click in the gadget grid, Job Help and the episode menus.

## Gameplay additions (Sly 2)

- **Replay Jobs:** replay any finished job from the episode menu. Multi-part **operations** are listed as a whole and
  play their parts in sequence, as in the story; each part can also be played alone. The prologue, Cairo Museum Break-in,
  is the first job of episode 1's list.
- **30 save slots:** ten pages of three.
- **Skippable cutscenes** where the original paused the game for a scene.

## Gameplay additions (Sly 1)

- **Play Paris again:** in the Hideout, Bentley's list of films also starts the Interpol headquarters anew (Square). The
  pause menu there has **Exit to Hideout**; nothing of your progress is lost.

## Mods

- **A Mods folder** for Sly 1 and Sly 2 that replaces textures, music, dialog, text and movies without changing the
  installed game.
- **Texture packs** and **the PS3 HD textures:** import the redrawn textures of *The Sly Collection* (PS3) from your
  own copy, then turn them on or off in the settings.
- **Texture dump at install** (Sly 2) so you have every original texture to start from.

The guide: [MODDING.md](MODDING.md).

## The debug menu and Extras

With **Settings > Advanced > Debug mode** on, Sly 2 has a debug menu (F10, or R1 + Select): warps to every world,
character switching, noclip, teleports, job tools, game speed, a free camera and a frame-rate display. Its **Extras**
let you play as **Carmelita** (with her own moves), as the game's **guards and bosses**, or fly **Bentley's RC chopper**
in any world. Sly 1 has its own debug window (F3).

Details and controls: [DEBUG-MENU.md](DEBUG-MENU.md).
