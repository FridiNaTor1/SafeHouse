"""Replay a three-package vehicle chooser in the PAL or USA Test World.

Python 3.10+ and Pillow. Pass the original local v1 Canal Coupe .sly3mod for
the same region as the extraction. Bikes is a menu grouping in this fixture.
All three copies keep the original coupe model and physics.
"""
import argparse
from collections import Counter
import hashlib
import importlib.util
import json
import math
import os
from pathlib import Path
import re
import shutil
import tempfile
from zipfile import ZipFile

from PIL import Image

spec = importlib.util.spec_from_file_location('play', Path(__file__).with_name('Test-BehaviorFailures.py'))
play = importlib.util.module_from_spec(spec)
spec.loader.exec_module(play)

# Give each guest a distinct visual card and an independently measurable
# placement clearance. All vehicles have identical body dimensions.
CARDS = {
    'amber':  ('Cars', 'Amber Roadster', 'ffbd3e', 'e37728'),
    'cobalt': ('Cars', 'Cobalt GT', '55e5ff', '3577ed'),
    'zephyr': ('Bikes', 'Zephyr Sport', 'f998c7', 'ab59d8'),
}
CLEARANCE = {'amber': 115, 'cobalt': 155, 'zephyr': 225}
# Process-local headless test options from pcinput.cpp. These select the
# displayed icons only. The replay still uses the same logical buttons.
PROMPTS = {'auto': 'promptstyle=0', 'original': 'promptstyle=1,alwaysps=1',
           'xbox': 'promptstyle=2', 'nintendo': 'promptstyle=3', 'ps5': 'promptstyle=7'}


def require(condition, reason):
    if not condition:
        raise RuntimeError(reason)


def build(args, folder, env):
    sample = folder / 'coupe.sly3mod'
    shutil.copyfile(args.sample, sample)
    with ZipFile(sample) as archive:
        model = archive.read('files/assets/models/vehicles/rc-custom.glb')
    packages = {}
    for key, (category, title, accent, paint) in CARDS.items():
        project = folder / key / (key.title() + '.slyn')
        shape = 'bike' if category == 'Bikes' else 'car'
        play.execute([args.cli, 'new', 'vehicle', sample, project, '--icon', shape, '--category', category],
                     folder, key + '-new', env)
        source = project.parent / 'src/main.cpp'
        code = source.read_text(encoding='utf-8')
        starter = f'"{category}", "{key.title()}", 0xf3bd59ff)'
        require(code.count(starter) == 1 and 'DefineGarage' in code and
                ('garage::Shape::Bike' in code) == (shape == 'bike'), f'Wrong generated card for {key}')
        edited = code.replace(starter, f'"{category}", "{title}", 0x{accent}ff, 0x{paint}ff)')
        anchor = 'out.clearanceCm = 115.f;'
        require(edited.count(anchor) == 1, 'Expected one vehicle placement policy')
        source.write_text(edited.replace(anchor, f'out.clearanceCm = {CLEARANCE[key]}.f;'), encoding='utf-8')
        play.execute([args.cli, 'build', project], folder, key + '-build', env)
        package, = (project.parent / 'dist').glob('*.sly3mod')
        detail = json.loads(play.execute([args.cli, 'library', 'inspect', package], folder, key + '-inspect', env))
        require(detail['Id'] == key and detail['Abi'] == 'behavior.2' and detail['Regions'] == [args.region]
                and detail['UsesMenu'] and not detail['Dependencies'], f'Unexpected identity or region: {detail}')
        with ZipFile(package) as archive:
            doc = json.loads(archive.read('mod.json'))
            require(doc['format_version'] == 3 and doc['runtime']['behavior'] == 'vehicle'
                    and doc['runtime']['key'] == key and 'ui.menu' in doc['permissions'], 'Invalid vehicle ABI')
            vehicle, = json.loads(archive.read('files/vehicles.json'))['vehicles']
            require(vehicle['id'] == key and archive.read('files/' + vehicle['model']) == model, 'Changed vehicle asset')
            wasm = archive.read('binaries/main.wasm')
            require(wasm.startswith(b'\0asm') and title.encode() in wasm, 'Missing guest card in compiled module')
        packages[key] = dict(path=str(package), digest=detail['Digest'], sha256=play.digest(package),
                             wasm=hashlib.sha256(wasm).hexdigest(), title=title, category=category)
    require(len({item['wasm'] for item in packages.values()}) == 3, 'Expected independent vehicle modules')
    return packages


def stage(args, root, packages, env):
    mods = root / 'Library/Mods'
    mods.mkdir(parents=True)
    cli = [args.cli, 'library']

    def library(label, *options):
        return json.loads(play.execute([*cli, *options], root, label, env))

    # Import in reverse order to expose a dependency on directory enumeration.
    for key, entry in reversed(packages.items()):
        digest = entry['digest']
        imported = library(key + '-install', 'install', mods, entry['path'], digest)
        require(not imported['Enabled'], f'Unapproved package enabled on import: {key}')
        library(key + '-enable', 'enable', mods, key, digest)

    # Single-project testing must remain isolated from independent approvals.
    single = root / 'single'
    item = packages['amber']
    library('stage-single', 'stage-test', mods, item['path'], item['digest'], args.region, single)
    require([p.name for p in (single / 'Packages').iterdir()] == ['amber'], 'Unrelated guest entered a single-project test')

    def snapshot(label, expected):
        target = root / label / 'Mods'
        library(label + '-stage', 'stage-enabled', mods, args.region, target)
        entries = library(label + '-list', 'list', target)
        require(sorted(row['Id'] for row in entries) == expected, f'{label} stage has unexpected packages')
        for row in entries:
            require(row['Enabled'] and row['Digest'] == packages[row['Id']]['digest']
                    and row['ActiveRegions'] == [args.region] and not row['Diagnostics'], f'Invalid approval: {row}')
        return target

    full = snapshot('full', sorted(packages))
    library('cobalt-disable', 'disable', mods, 'cobalt')
    reduced = snapshot('reduced', ['amber', 'zephyr'])
    return full, reduced


# Frame, physical button(s), expected vehicle when focus is established or changes.
# Move through both ends of Cars, swap categories, and cancel before placing.
OPEN = 'L3+R3'
FULL = (
    (430, OPEN, 'amber'), (445, 'CIRCLE', None),
    (460, OPEN, 'amber'), (475, 'LEFT', 'cobalt'), (490, 'RIGHT', 'amber'),
    (505, 'RIGHT', 'cobalt'), (520, 'LEFT', 'amber'),
    (535, 'L1', 'zephyr'), (550, 'R1', 'amber'), (565, 'RIGHT', 'cobalt'),
    (580, 'CROSS', None),
    # A different card cannot remove Cobalt. Cross must return to the owner
    # for explicit confirmation. Cancel and reopen to check it stayed parked.
    (650, OPEN, 'cobalt'), (665, 'LEFT', 'amber'), (680, 'CROSS', 'cobalt'), (695, 'CIRCLE', None),
    (710, OPEN, 'cobalt'), (725, 'DOWN', None), (740, 'CROSS', None),
    (775, OPEN, 'cobalt'), (790, 'R1', 'zephyr'),
    (805, 'CROSS', None), (875, OPEN, 'zephyr'), (890, 'DOWN', None), (905, 'CROSS', None),
    (940, OPEN, 'zephyr'), (955, 'L1', 'amber'),
    (970, 'CROSS', None), (1040, OPEN, 'amber'), (1055, 'DOWN', None), (1070, 'CROSS', None),
)
REDUCED = ((430, OPEN, 'amber'), (445, 'R1', 'zephyr'), (460, 'L1', 'amber'), (475, 'CIRCLE', None))
SHOTS = {
    'full': {438: 'amber', 453: 'cancel', 483: 'cobalt', 498: 'wrapped', 543: 'zephyr',
             630: 'parked', 673: 'other', 688: 'owner', 733: 'remove', 765: 'removed',
             855: 'bike-group', 1020: 'car-group'},
    'reduced': {438: 'amber', 453: 'zephyr'},
}


def capture(path, label, owners):
    # Keep the large icon separate from its neighbour. A two-card row is
    # balanced around the middle, while a single card stays centered.
    expected = {'wrapped': 'amber', 'other': 'amber', 'owner': 'cobalt', 'remove': 'cobalt'}.get(label, label)
    center = 638
    if expected in CARDS:
        group = [key for key in owners if CARDS[key][0] == CARDS[expected][0]]
        if len(group) == 2:
            center = (552, 724)[group.index(expected)]
    with Image.open(path) as image:
        require(image.size == (1280, 720), f'Unexpected capture size in {path}')
        rgb = image.convert('RGB')
        low, high = rgb.convert('L').crop((320, 90, 960, 630)).getextrema()
        require(high - low > 80, f'Empty center capture in {path}')
        box = (center-80, 222, center+80, 355) if expected in CARDS else (380, 222, 900, 355)
        colors = Counter(rgb.crop(box).getdata())
        ink = sum(min(pixel) > 210 for pixel in rgb.crop((465, 370, 812, 410)).getdata())
    for key, (_, _, accent, paint) in CARDS.items():
        for color in (accent, paint):
            target = bytes.fromhex(color)
            count = sum(n for pixel, n in colors.items() if all(abs(a-b) <= 3 for a, b in zip(pixel, target)))
            require((count > 600) == (key == expected), f'{label} unexpected card color for {key} in {path}')
    if expected in CARDS:
        require(ink > 300, f'Missing vehicle name in {path}')
    return dict(file=path.name, sha256=play.digest(path), titlePixels=ink)


def replay(args, mods, steps, owners, placements, env):
    folder = mods.parent
    profile = folder / 'profile'
    profile.mkdir()
    shots = SHOTS[folder.name]
    frames = steps[-1][0] + 30
    buttons = ','.join(f'{button}@{frame}+3' for frame, action, _ in steps for button in action.split('+'))
    game_env = dict(env, SLY3_VEHICLE_SPAWN_TRACE='1', SLY2N_SHOTAT=','.join(map(str, shots)))
    command = [args.runtime, '--data-dir', args.data, '--user-dir', profile, '--mods', mods,
               '--mod-test-world', '--headless', '--fixed-dt', '--renderer', 'opengl',
               '--size', '1280x720', '--screenshot', 'final.png', '--frames', str(frames), '--press', buttons]
    (folder / 'command.json').write_text(json.dumps(list(map(str, command)), indent=2), encoding='utf-8')
    log = play.execute(command, folder, 'game', game_env)
    live, done, _ = log.partition(f'{frames} frames: update ')
    require(done and 'native test floor ready' in live, f'Missing Test World or incomplete replay in {folder}')
    require(('disc: Europe' in live) == (args.region == 'Europe'), 'Wrong installed region')
    require(not re.search(r'quarantined|guest rejected|guest shutdown failed|sly-runtime: revoked|grant mismatch', log),
            f'Guest error in {folder}')
    active = re.findall(r'sly-runtime: active (\S+) ', live)
    initialized = re.findall(r'vehicle guest initialized, world 4, key (\S+)', live)
    released = re.findall(r'sly-runtime: released (\S+)', log)
    require(sorted(active) == sorted(initialized) == sorted(released) == owners
            and log.count('guest stopped, HUD 0 bytes') == len(owners),
            f'Guest lifecycle mismatch: {active}, {initialized}, {released}')

    expected = [focus for _, _, focus in steps if focus]
    trace = re.findall(r'guest garage: focus id=(\S+) index=(\d+) total=(\d+)', live)
    focus = [key for key, _, _ in trace]
    require(focus == expected, f'Unexpected garage navigation: {focus}, expected {expected}')
    order = sorted(owners, key=lambda key: (CARDS[key][0], key))
    for key, index, total in trace:
        require(int(total) == len(order) and int(index) == order.index(key)+1, f'Wrong garage index: {trace}')
    rows = re.findall(r'guest menu: opened rows=(\d+)', live)
    require(rows == (list('11221212') if placements else ['1']) and live.count('guest menu: closed') == len(rows),
            f'Cancel, reopen or parked options failed: {rows}')
    choices = re.findall(r'guest menu: selected (\w+)', live)
    require(choices == ['place', 'remove'] * len(placements), f'Unexpected choices: {choices}')
    # Only live removals count. Teardown can log another cleanup after the frame summary.
    spawned = re.findall(r'vehicle spawn: (\S+) (parked|despawned) oid=(\d+)([^\r\n]*)', live)
    events = [(key, action) for key, action, _, _ in spawned]
    require(events == [(key, action) for key in placements for action in ('parked', 'despawned')],
            f'Wrong vehicle placed or removed: {events}')
    positions = {}
    for index in range(0, len(spawned), 2):
        parked, removed = spawned[index:index + 2]
        require(parked[2] == removed[2] and 'walking=24' in parked[3] and 'walking=24, in_world=0' in removed[3],
                f'Failed to remove {parked[0]} while keeping player control')
        # With a stationary player, differences in distances correspond exactly
        # to each selected module's clearance. A stale policy cannot pass.
        xy = tuple(map(float, parked[3].split(' at ')[1].split()[:2]))
        for key, other in positions.items():
            require(abs(math.dist(other, xy) - abs(CLEARANCE[key] - CLEARANCE[parked[0]])) <= .2,
                    f'Wrong placement policy for {parked[0]} after {key}')
        positions[parked[0]] = xy
    require('entered oid=' not in live, 'Unexpected vehicle entry')

    images = {'final': capture(folder / 'final.png', 'final', owners)}
    for frame, label in shots.items():
        path, = folder.glob(f'frame_{frame:06d}_t*.png')
        images[label] = capture(path, label, owners)
    return dict(frames=frames, vehicles=active, focus=focus, choices=choices, events=events, parkedXYCm=positions, captures=images)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    paths = ('runtime', 'cli', 'data', 'sample', 'evidence')
    for name in paths:
        parser.add_argument(name, type=Path)
    parser.add_argument('--prompt-style', choices=PROMPTS, help='Force a button icon style in the two test profiles')
    args = parser.parse_args()
    for name in paths:
        setattr(args, name, getattr(args, name).resolve(strict=name != 'evidence'))
    require(not any(args.evidence.is_relative_to(p) for p in (args.data, args.runtime.parent, args.cli.parent)),
            'Use a separate evidence folder')
    edition = json.loads((args.data / 'extraction_manifest.json').read_bytes())
    args.region = edition['region']
    require(edition['game'] == 'sly3' and args.region in ('Europe', 'USA'), 'Use extracted PAL or USA data')
    args.evidence.mkdir(exist_ok=True, parents=True)
    root = Path(tempfile.mkdtemp(prefix=f'garage-{args.region}-', dir=args.evidence))
    print(root, flush=True)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(('SLY2', 'SLY3', 'SLYFORGE', 'SAFEHOUSE'))}
    env.update(TEMP=str(root), TMP=str(root), SDL_AUDIODRIVER='dummy')
    inputs = dict(runtime=args.runtime, cli=args.cli, sample=args.sample)
    if args.cli.with_suffix('.dll').is_file():
        inputs['cliAssembly'] = args.cli.with_suffix('.dll')
    before = {name: play.digest(path) for name, path in inputs.items()}
    report = dict(region=args.region, inputs=before)
    try:
        packages = report['packages'] = build(args, root, env)
        full, reduced = stage(args, root, packages, env)
        if args.prompt_style:
            report['promptStyle'] = args.prompt_style
            env['SLY2N_PCOPT'] = PROMPTS[args.prompt_style]
        report['full'] = replay(args, full, FULL, sorted(CARDS), ['cobalt', 'zephyr', 'amber'], env)
        report['reduced'] = replay(args, reduced, REDUCED, ['amber', 'zephyr'], [], env)
    finally:
        require({name: play.digest(path) for name, path in inputs.items()} == before, 'An input changed during replay')
    (root / 'report.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
    print('PASS', args.region, report['full']['events'], 'and disabled Cobalt', flush=True)


if __name__ == '__main__':
    main()
