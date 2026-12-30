"""Exercise ui.menu through ordinary inputs in the PAL or USA Test World.

Python 3.10+ and Pillow. Use trusted local samples and your own extracted game.
Each replay has a private copy of the project, a CLI build and a fresh profile.
"""
import argparse
import importlib.util
import json
import math
import os
from pathlib import Path
import re
import shutil
import tempfile

from PIL import Image

spec = importlib.util.spec_from_file_location('play', Path(__file__).with_name('Test-BehaviorFailures.py'))
play = importlib.util.module_from_spec(spec)
spec.loader.exec_module(play)

OPEN = 'L3@460+3,R3@460+3'
APPROACH = OPEN + ',CROSS@470+2,LX=255@515+39,LY=201@515+24'
CANCEL = 'L3@430+3,R3@430+3,CIRCLE@442+2,'
REOPEN = ',L3@830+3,R3@830+3'
CASES = {
    'visible': (495, OPEN + ',LX=255@469+24'),
    'roundtrip': (875, CANCEL + APPROACH + ',TRIANGLE@571+2,TRIANGLE@655+2,TRIANGLE@730+2' + REOPEN + ',DOWN@840+2,CROSS@850+2'),
    'reverse': (875, APPROACH + ',SQUARE@571+2,SQUARE@655+2,SQUARE@730+2' + REOPEN + ',CROSS@850+2'),
    'veto': (510, OPEN + ',CROSS@488+10'),
    'no-grant': (550, OPEN + ',CROSS@488+10'),
    'malformed': (510, OPEN + ',CROSS@488+10'),
}
MUTATIONS = {
    'reverse': '''menu.doorButton = InteractSquare;
        if (menu.count == 2) {
            const auto first = menu.rows[0];
            menu.rows[0] = menu.rows[1];
            menu.rows[1] = first;
        }''',
    'veto': 'menu.count = 0;',
    # Force a fault only after the menu has acquired input focus.
    'malformed': 'if (in.flags & MenuOpen) menu.count = 9;',
}


def require(condition, reason):
    if not condition:
        raise RuntimeError(reason)


def build(args, folder, case, env):
    project = folder / 'source'
    shutil.copytree(args.samples / 'coupe', project, ignore=shutil.ignore_patterns('build', 'dist'))
    source = project / 'src/main.cpp'
    code = source.read_text(encoding='utf-8')
    anchor = 'sly_mod_submit_frame(&menu, sizeof menu);'
    require(code.count(anchor) == 1, 'Expected exactly one guest menu submission')
    mutation = 'veto' if case == 'no-grant' else case
    if case == 'no-grant':
        manifest = project / 'manifest.json'
        doc = json.loads(manifest.read_text(encoding='utf-8'))
        doc['permissions'].remove('ui.menu')
        manifest.write_text(json.dumps(doc, indent=2), encoding='utf-8')
    if case == "tuned":
        anchor_approach = "setApproach(in, out, 43.f, .55f, 2.f)"
        require(code.count(anchor_approach) == 1, "Missing approach policy in project")
        source.write_text(code.replace(anchor_approach, "setApproach(in, out, 62.f, .72f, 1.8f)"), encoding="utf-8")
    if mutation in MUTATIONS:
        source.write_text(code.replace(anchor, MUTATIONS[mutation] + '\n        ' + anchor), encoding='utf-8')
    stage = folder / 'stage'
    play.execute([args.cli, 'build', project / 'coupe.slyn', '--stage-test', stage], folder, 'build', env)
    for manifest in (stage / 'mod.json', stage / 'Overlay/mod.json'):
        doc = json.loads(manifest.read_text(encoding='utf-8'))
        require(doc['regions'] == [args.region], 'Staged region mismatch')
    granted = 'ui.menu' in json.loads((stage / 'mod.json').read_text(encoding='utf-8'))['permissions']
    require(granted == (case != 'no-grant'), 'Unexpected staged menu permission')
    return stage


def check_capture(path, visible):
    # 1280x720, 640x448 logical canvas. Check for both a highlighted row
    # and actual text inside it, independently of the active game language.
    with Image.open(path) as capture:
        require(capture.size == (1280, 720), 'Unexpected output size')
        rgb = capture.convert('RGB')
        # The centered 4:3 canvas is pillarboxed inside the 16:9 capture.
        pixels = list(rgb.crop((440, 435, 839, 471)).getdata())
        art = list(rgb.crop((550, 227, 730, 353)).getdata())
    highlight = sum(60 < r < 114 and 30 < g < 84 and 110 < b < 165 for r, g, b in pixels)
    letters = sum(min(p) > 176 for p in pixels)
    require((highlight > 8000) == visible, 'Unexpected menu highlight visibility')
    if visible:
        require(letters > 50, 'Menu selection has no visible text')
        require(sum(b > 115 and g > 95 and r < 80 for r,g,b in art) > 160,
                'Missing guest vehicle icon inside the selected card')
    return dict(highlight=highlight, letters=letters, sha256=play.digest(path))


def replay(args, folder, case):
    folder.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(('SLY2', 'SLY3'))}
    env.update(TEMP=str(folder), TMP=str(folder), SDL_AUDIODRIVER='dummy')
    stage = build(args, folder, case, env)
    mods = folder / 'Profile/Mods'
    mods.mkdir(parents=True)
    env.update(SLY3_RUNTIME_TEST_BEHAVIOR=str(stage), SLY3_VEHICLE_SPAWN_TRACE='1',
               SLY2N_RENDERALL='1', SLY3_DUMPOIDS=',24,38546,')
    if case in ('roundtrip', 'reverse', 'tuned'):
        env['SLY2N_SHOTAT'] = '655,715'
    frames, buttons = CASES[case]
    png = folder / 'screen.png'
    argv = [args.runtime, '--data-dir', args.data, '--user-dir', mods.parent, '--mods', mods,
            '--mod-test-world', '--no-mod-packages', '--mod-package', stage / 'Overlay',
            '--vehicle-spawn-playtest', '--headless', '--fixed-dt', '--renderer', 'opengl',
            '--size', '1280x720', '--screenshot', png, '--frame-dump', 'frames.txt',
            '--frames', str(frames), '--press', buttons]
    log = play.execute(argv, folder, 'game', env)
    events, done, _ = log.partition(f'{frames} frames: update ')
    require(done, 'Replay did not reach requested frame')
    if args.region == 'USA':
        require('disc: Europe' not in events, 'PAL loaded for USA replay')
    else:
        require(args.disc in events, 'Incorrect PAL disc')
    require(events.count('vehicle guest initialized, world 4') == 1, 'Guest did not initialize exactly once')
    require('native test floor ready' in events, 'Missing Test World')
    invalid = case == 'malformed'
    require(log.count('quarantined behavior:') == int(invalid) and
            log.count('sly-runtime: revoked vehicle') == int(invalid), 'Unexpected quarantine or revocation')
    if not invalid:
        require('guest stopped, HUD 0 bytes' in log and 'quarantined' not in log, 'Guest did not stop cleanly')
    result = dict(wasm=play.digest(stage / 'binaries/main.wasm'), frames=frames, buttons=buttons,
                  image=check_capture(png, case == 'visible'))
    menu = re.findall(r'guest menu: (opened rows=\d+|selected \w+|closed)', events)
    result['menu'] = menu
    actions = [item for item in menu if item != 'closed']
    opened = 'opened rows=1'
    if case in ('roundtrip', 'reverse', 'tuned'):
        require(events.count("ignored exit during entry") == 1, "Early exit was not suppressed")
        expected = [opened, 'selected place', 'opened rows=2', 'selected remove']
        if case in ('roundtrip', 'tuned'):
            require(menu[:3] == [opened, 'closed', opened], f'Cancel and reopen failed: {menu}')
            expected.insert(0, opened)
        require(actions == expected, f'Unexpected action order: {menu}')
        # A second despawn can be logged during shutdown. Only count live actions.
        sequence = ('guest menu: selected place', ' parked oid=38546 ', 'entered oid=38546, driver=24',
                    'exited oid=38546, restored=24, parked=1', 'guest menu: opened rows=2',
                    'guest menu: selected remove', 'despawned oid=38546, walking=24, in_world=0')
        positions = [events.find(item) for item in sequence]
        require(all(events.count(item) == 1 for item in sequence) and positions == sorted(positions),
                'Unexpected spawn, entry, exit or removal before teardown')
        player = play.movement(folder / 'frames.txt', 24, 515)
        result['approach_cm'] = round(math.dist(player[515][:2], player[570][:2]), 2)
        require(result['approach_cm'] > 100, 'Missing on-foot approach to the driver door')
    elif case == 'no-grant':
        # The identical veto code must no longer disable legacy actions.
        require(events.count(' parked oid=38546 ') == 1, 'Expected legacy placement without ui.menu')
    else:
        require(' parked oid=' not in log and 'entered oid=' not in log, 'Unexpected vehicle placement')
        require(actions == ([] if case == 'veto' else [opened]), f'Unexpected menu activity: {menu}')
        player = play.movement(folder / 'frames.txt', 24, 460)
        if case == 'visible':
            result['movement_cm'] = round(math.dist(player[469][:2], player[494][:2]), 2)
            require(result['movement_cm'] < 1, 'Player moved with menu open')
        else:
            if invalid:
                require('quarantined behavior: out-of-range behavior response' in events and
                        'sly-runtime: revoked vehicle' in events, 'Invalid guest remained active')
            # Cross normally jumps. A stale input owner can consume it after
            # refusing or losing the menu, even if the overlay disappeared.
            result['jump_cm'] = round(player[509][2] - player[488][2], 2)
            require(result['jump_cm'] > 100, 'Cross did not reach the player after losing menu focus')
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('runtime', 'cli', 'data', 'samples', 'evidence'):
        parser.add_argument(name, type=Path)
    parser.add_argument("--approach", action="store_true", help="Compare two guest door approaches with identical input")
    args = parser.parse_args()
    approach = vars(args).pop("approach")
    for name in vars(args):
        setattr(args, name, getattr(args, name).resolve())
    require(not any(args.evidence.is_relative_to(p) for p in (args.data, args.samples)), 'Separate evidence required')
    game = json.loads((args.data / 'extraction_manifest.json').read_text(encoding='utf-8'))
    args.region = game['region']
    args.disc = {'Europe':'SCES-53409', 'USA':'SCUS-97464'}[args.region]
    require(args.disc in game['disc'], 'Game serial and edition disagree')
    args.evidence.mkdir(exist_ok=True, parents=True)
    root = Path(tempfile.mkdtemp(prefix='guest-menu-', dir=args.evidence))
    print(root, flush=True)
    report = dict(disc=args.disc, host=play.digest(args.runtime), cli=play.digest(args.cli), cases={})
    results = report['cases']
    cases = dict(CASES)
    if approach:
        CASES["tuned"] = CASES["roundtrip"]
        cases = {"roundtrip": CASES["roundtrip"], "tuned": CASES["tuned"]}
    for case in cases:
        results[case] = replay(args, root / case, case)
        require(play.digest(args.runtime) == report['host'], 'Runtime changed')
        (root / 'report.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
        print('PASS', case, results[case]['menu'], flush=True)
    if approach:
        require(results["roundtrip"]["wasm"] != results["tuned"]["wasm"], "No guest change")
        paths = []
        for name, expected in (("roundtrip", "43.0 speed=0.55 timeout=2.00"), ("tuned", "62.0 speed=0.72 timeout=1.80")):
            events = (root/name/"game.log").read_text(encoding="utf-8", errors="replace")
            require("approach reach=" + expected in events, "Host ignored guest settings")
            paths.append(play.movement(root/name/"frames.txt", 24, 515))
        a, b = paths
        require(a[570] == b[570], "Different initial player positions")
        delta = max(math.dist(a[i], b[i]) for i in a.keys() & b.keys() if 571 <= i < 625)
        require(delta > 1, "No measurable change in approach")
        report["maxDifferenceCm"] = delta
        (root / "report.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
        print("PASS approach", delta, flush=True)
        return
    require(results['visible']['wasm'] == results['roundtrip']['wasm'], 'Stock builds differed')
    require(results['veto']['wasm'] == results['no-grant']['wasm'], 'Permission control changed guest code')
    require(len({case['wasm'] for case in results.values()}) == 4, 'Guest mutation missing')


if __name__ == '__main__':
    main()
