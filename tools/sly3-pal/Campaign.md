# Campaign regression checks

Run these commands from the repository root with a local Windows build and
an extracted Europe v1.00 installation. Each invocation uses a fresh temporary
profile. The examples below assume the portable directory layout.

```powershell
$root = 'E:\SafeHouse'
$game = Join-Path $root 'bin\Sly3-Release.exe'
$pal = Join-Path $root 'data\installations\sly3-pal'
python -B tools/sly3-pal/verify_campaign.py $game $pal new-game-interpol
python -B tools/sly3-pal/verify_campaign.py $game $pal new-game-canal
python -B tools/sly3-kaine/verify-kaine.py $game $pal credits
```

## New Game through Interpol

The first command starts at boot, selects New Game in slot zero, finishes
the prologue and both training jobs, enters Venice, completes job 2085 and
waits for the return to the safe house. It uses Dutch dialogue timing,
fixed simulation steps and recorded controls. It skips movies. No existing
save, character placement or mission selection is supplied.

The check requires live task transitions in order. A timeout, unexpected
world change, retry or save load fails the run. The scripted return after
2085 is accepted only after job completion and the final task transition.

## New Game through the canal chase

The second command includes the full Interpol route. Run this one alone
to cover both jobs in a single session. It continues with Bentley, checks
the three boats and the end of the chase, returns to Venice at point
51595 and requires job 2329 to finish. It never loads an intermediate save.

## Final boss through the credits

The credits command starts separately at checkpoint 39:1848. It verifies
Sly's attacks, the change to Carmelita, the last hit, the ending movie,
the credits and the return to the menu. It needs a working graphics driver
even though the window stays hidden. Allow several minutes for playback.
Use a build with the headless movie context fix. The shorter `boss`
scenario explicitly expects both movies to be skipped.

These are separate checks. Passing them leaves the route from Venice to
the final confrontation unverified as a continuous playthrough.

## Faster PAL checkpoint checks

Use the same `$game` and `$pal` paths as above. Pick specific replays or use
`all` for the batch. Each verifier starts its own game with a temporary
profile. The default runs two at a time. Use `--workers 1` on a busy machine
or `--workers 3` if there is enough free memory.

```powershell
python -B tools/sly3-pal/verify_parallel.py $game $pal pirates/duel venice-photo-retry kaine/shark-third outback-fall
python -B tools/sly3-pal/verify_parallel.py $game $pal all
```

The batch prints the executable hash and the time and result of each replay.
If a verifier fails, the other checks continue. The command exits with an
error and lists the failed case names. Put those names in place of `all`
to repeat just those checks. A failed recording needs investigation because
a missed input can also stop a mission.

Use the separate commands above for New Game and the ending movies. The
batch excludes scenarios requiring personal saves and does not measure
continuity between checkpoints.
