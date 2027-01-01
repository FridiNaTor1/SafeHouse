This update goes through the problems players reported on GitHub and Discord. Thank you to everyone who wrote one!

## Sly 1
- The camera no longer sees through walls and door frames with the Vulkan renderer, or in very wide pictures
- After walking with the D-pad, the stick's diagonals run at full speed again
- **Android:** the game checks at its first start whether your phone draws the picture correctly and uses a safer way if it does not. This is meant for the phones with Mali graphics that showed a black picture with sound
- Skipping a talk no longer presses the same button in the game when both share one
- The prologue at Interpol can be played again from the hideout
- Import your saves from PlayStation 2 memory cards, as in Sly 2 and Sly 3
- Translated discs can be installed, with a note that they are changed
- Sounds that started out of earshot are heard when you come closer

## Sly 2
- Searchlights light what they hit
- Nobody jumps back into a lit TNT barrel, and the chute always drops the next one
- The Binocucom's portraits no longer stay empty after a talk was cut short
- The museum is the first of episode 1's Replay Jobs
- Scripts reach the guards, rain and camera zones they change, the Contessa fight follows the original more closely, and the ballroom's guests no longer clap in step

## Sly 3
- Beams light what they hit, and the Binocucom's portraits are repaired as in Sly 2
- The camera pulls back when the quarry truck's tires give up

## Bentley's Hackpack
- Spark Runner: the spark no longer falls at the end of a rail when the frame rate is low
- A precaution against the broken sky on Intel HD 600 graphics

## Older graphics chips
- Vulkan now also works on chips and drivers that only know Vulkan 1.1, and Mesa drivers with OpenGL 4.0 to 4.2 are tried as well. If neither can run a game, the launcher says so

## Wii U
- **Sly 2 runs on the Wii U, by Bachel0r.** You need a console with Aroma: unzip `SafeHouse-WiiU-Sly2.zip` onto the SD card and follow its `README.txt`. This build has not been played on a console yet, so please report how it goes

## Linux
- No more crash on Wayland without a keyboard when a menu shows a key's name
