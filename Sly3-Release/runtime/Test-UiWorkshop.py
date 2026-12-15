"""Build the SDK's Pulse Workshop twice, then replay both versions on one Sly 3 host.

Python 3.10+ and Pillow. Use local extracted PAL or USA data. Each run creates
a private project, Mods libraries, profiles, logs, captures and a JSON report.
No game installation, shared library or saved game is changed.
"""
import argparse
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

# Left, top, title, first palette color. Only src/main.cpp changes.
STOCK = (40, 100, 'Pulse Workshop', '56e7d7')
EDIT = (220, 120, 'Color Lab', 'fc79ca')
CORAL, GOLD = 'ff846b', 'ffcd56'
PROMPTS = {'auto': 'promptstyle=0', 'original': 'promptstyle=1,alwaysps=1',
           'xbox': 'promptstyle=2', 'nintendo': 'promptstyle=3', 'ps5': 'promptstyle=7'}

# A second, independently compiled mod in the same world. Its switch and the
# first mod's palette must never react to the same Right or Confirm press.
SIGNAL = """#include <sly/sdk.h>
#include <sly/ui.h>
namespace ui = slyforge::ui;
static bool open, preview, saved;
static ui::Canvas c{};
int sly_mod_init() { return SLY_OK; }
void sly_mod_update(float) {
    ui::Input p{};
    if (ui::input(p) != SLY_OK || !p.available || (p.pressed & ui::Back)) open = false;
    else if (p.pressed & ui::Toggle) { open = !open; preview = saved; }
    else if (open && (p.pressed & ui::Right)) preview = !preview;
    else if (open && (p.pressed & ui::Confirm)) { saved = preview; open = false; }
    bool on = open ? preview : saved;
    unsigned ink = on ? 0x8CEB84FFu : 0xFFB358FFu;
    int height = open ? 140 : 64;
    c.reset(open);
    c.rect(396, 100, 208, height, 0x10172BF5u);
    c.rect(396, 100, 5, height, ink);
    c.label(414, 113, 118, 18, "Signal Lab");
    c.label(555, 114, 40, 16, on ? "On" : "Off", ink);
    c.bar(414, 145, 172, 6, on ? 100 : 12, ink);
    if (open) {
        c.label(414, 165, 172, 15, "Right to switch");
        c.button(408, 202, ui::Confirm);
        c.label(450, 204, 50, 14, "Apply");
        c.button(506, 202, ui::Back);
        c.label(548, 204, 50, 14, "Back");
    }
    if (ui::submit(c) != SLY_OK) open = false;
}
void sly_mod_shutdown() { open = false; }
"""


def require(condition, reason):
    if not condition:
        raise RuntimeError(reason)


def refuse(argv, root, name, env, reason):
    try:
        play.execute(argv, root, name, env)
    except RuntimeError as err:
        log = (root / (name + '.log')).read_text(encoding='utf-8', errors='replace')
        require('exited 1,' in str(err) and re.search(reason, log, re.I), f'Unexpected refusal in {name}: {log}')
        return
    raise RuntimeError(f'{name} unexpectedly succeeded')


def prepare(args, root, env):
    project = root / 'source/Pulse Workshop.slyn'
    source = project.parent / 'src/main.cpp'
    play.execute([args.cli, 'sample', 'ui-workshop', project], root, 'create', env)

    def library(label, *options):
        return json.loads(play.execute([args.cli, 'library', *options], root, label, env))

    def build(label, title, project):
        source = project.parent / 'src/main.cpp'
        folder = root / label
        folder.mkdir()
        play.execute([args.cli, 'build', project], folder, 'build', env)
        package, = (project.parent / 'dist').glob('*.sly3mod')
        package = Path(shutil.copyfile(package, folder / package.name))
        shutil.copyfile(source, folder / 'main.cpp')
        shutil.copyfile(project.parent / 'build/build-report.json', folder / 'build-report.json')
        report = json.loads((folder / 'build-report.json').read_bytes())
        info = library(label + '-inspect', 'inspect', package)
        require(info['Kind'] == 'hud' and info['Abi'] == '0.1' and info['UiDraw'] and info['UiInput']
                and info['Permissions'] == ['runtime.basic', 'hud.write', 'ui.draw', 'ui.input']
                and sorted(info['Regions']) == ['Europe', 'USA'], f'Unexpected UI package: {info}')
        with ZipFile(package) as archive:
            require(sorted(archive.namelist()) == ['binaries/main.wasm', 'mod.json'], 'Unexpected package content')
            module = archive.read('binaries/main.wasm')
            manifest = archive.read('mod.json')
        require(module.startswith(b'\0asm') and all(s in module for s in (b'sly_ui_submit', b'sly_ui_input', title.encode())),
                f'Missing UI imports or title in {package}')
        require(play.digest(package) == report['sha256'].lower()
                and hashlib.sha256(module).hexdigest() == report['module'].lower()
                and hashlib.sha256(manifest).hexdigest() == report['manifest'].lower()
                and play.digest(source) == report['sources']['src/main.cpp'].lower(), 'Inconsistent build outputs')
        return dict(id=info['Id'], digest=info['Digest'], file=str(package), wasm=report['module'],
                    source=report['sources']['src/main.cpp'], manifest=report['manifest'], inputs=report['inputs'])

    stock = build('stock', STOCK[2], project)
    code = source.read_text(encoding='utf-8')
    for old, new in [('int Left = 40;', 'int Left = 220;'), ('int Top = 100;', 'int Top = 120;'),
                     ('"Pulse Workshop"', '"Color Lab"'), ('0x56E7D7FFu', '0xFC79CAFFu'), ('"Aqua"', '"Rose"')]:
        require(code.count(old) == 1, f'Expected one sample literal {old}')
        code = code.replace(old, new)
    source.write_text(code, encoding='utf-8')
    edited = build('edited', EDIT[2], project)
    require(all(stock[k] == edited[k] for k in ('id', 'manifest', 'inputs'))
            and all(stock[k] != edited[k] for k in ('wasm', 'source', 'digest')),
            'Expected the same manifest and toolchain with distinct source and modules')

    # A module importing input cannot be built as draw-only. Use a fresh
    # project copy so old distribution files cannot mask a failed build.
    negative = root / 'missing-input'
    shutil.copytree(project.parent, negative, ignore=shutil.ignore_patterns('build', 'dist'))
    manifest = negative / 'manifest.json'
    doc = json.loads(manifest.read_bytes())
    doc['permissions'].remove('ui.input')
    manifest.write_text(json.dumps(doc, indent=2), encoding='utf-8')
    refuse([args.cli, 'build', negative / project.name], negative, 'build', env,
           r'sly_ui_input requires ui\.input and ui\.draw')
    require(not list(negative.glob('dist/*.sly3mod')), 'Published a package without its input permission')

    key = stock['id']
    grant = Path('.slyforge/grants') / (key + '.json')
    first = root / 'stock/Mods'
    first.mkdir()
    imported = library('install', 'install', first, stock['file'], stock['digest'])
    require(not imported['Enabled'] and not (first / grant).exists(), 'Implicit approval on install')
    library('enable', 'enable', first, key, stock['digest'])
    current = root / 'edited/Mods'
    shutil.copytree(first, current)
    update = library('update', 'install', current, edited['file'], edited['digest'])
    require(update['CanRollback'] and not update['Enabled'] and not (current / grant).exists(),
            'Updating a module retained its old approval')
    refuse([args.cli, 'library', 'enable', current, key, stock['digest']], root, 'stale-approval', env, 'Package changed')
    require(not (current / grant).exists(), 'Stale approval recreated a grant')
    # Replay an old grant against a new module in a separate private copy.
    # This also exercises the runtime independently from the SDK's checks.
    denied = root / 'denied/Mods'
    shutil.copytree(current, denied)
    (denied / grant).parent.mkdir(exist_ok=True, parents=True)
    shutil.copyfile(first / grant, denied / grant)
    library('approve-update', 'enable', current, key, edited['digest'])
    disabled = root / 'disabled/Mods'
    shutil.copytree(current, disabled)
    library('disable', 'disable', disabled, key)
    require(not (disabled / grant).exists(), 'Disable did not remove the grant')
    for folder in (first, current, denied, disabled):
        item, = library(folder.parent.name + '-list', 'list', folder)
        expected = stock if folder == first else edited
        enabled = folder in (first, current)
        require(item['Id'] == key and item['Digest'] == expected['digest'] and item['Enabled'] == enabled
                and (args.region in item['ActiveRegions']) == enabled, f'Library state mismatch in {folder}')
    packages = dict(stock=stock, edited=edited)
    if args.multiple:
        other = root / 'second/Signal Lab.slyn'
        play.execute([args.cli, 'sample', 'ui-workshop', other], root, 'create-signal', env)
        (other.parent / 'src/main.cpp').write_text(SIGNAL, encoding='utf-8')
        signal = packages['signal'] = build('signal', 'Signal Lab', other)
        pair = root / 'pair/Mods'
        shutil.copytree(first, pair)
        library('pair-install', 'install', pair, signal['file'], signal['digest'])
        library('pair-enable', 'enable', pair, signal['id'], signal['digest'])
        items = library('pair-list', 'list', pair)
        require(sorted(item['Id'] for item in items) == [key, signal['id']] and
                all(item['IndependentUi'] and item['Enabled'] and args.region in item['ActiveRegions']
                    and not item['Diagnostics'] for item in items), 'Independent canvases not approved together')
    return packages

# Frame, button, expected pressed bits, and modal state before the press.
# Releasing the controls between presses also detects repeated held input.
STEPS = ((128, 'L3+L1', 256, 0), (144, 'LX=255', 8, 1), (160, 'DOWN', 2, 1),
         (176, 'R1', 128, 1), (192, 'L1', 64, 1), (208, 'UP', 1, 1), (224, 'CIRCLE', 32, 1),
         (240, 'L3+L1', 256, 0), (256, 'UP', 1, 1), (272, 'RIGHT', 8, 1), (288, 'DOWN', 2, 1),
         (304, 'LEFT', 4, 1), (320, 'CROSS', 16, 1), (336, 'L3+L1', 256, 0), (352, 'CIRCLE', 32, 1),
         (368, 'LX=255', 8, 0))

# Capture name, highlighted row (None for the passive HUD), color override.
SHOTS = {
    84: ('hud', None, None), 116: ('pulse', None, None), 136: ('menu', 0, None),
    152: ('preview', 0, CORAL), 168: ('tempo', 1, CORAL), 184: ('quick', 1, CORAL),
    200: ('calm', 1, CORAL), 232: ('cancel', None, None), 248: ('reset', 0, None),
    264: ('wrap', 2, None), 280: ('mini', 2, None), 312: ('gold', 0, GOLD),
    328: ('apply', None, GOLD), 344: ('retained', 0, GOLD), 360: ('back', None, GOLD),
}


def capture(path, layout, row, override, paired_frame=None):
    result = dict(file=path.name, sha256=play.digest(path))
    with Image.open(path) as image:
        require(image.size == (1280, 720), f'Wrong image size in {path}')
        rgb = image.convert('RGB')
    # The 640 x 448 HUD occupies a centered 4:3 viewport on widescreen.
    def box(x, y, w, h):
        sx, sy = rgb.height / 480, rgb.height / 448
        l = rgb.width / 2 + (x-320) * sx
        return rgb.crop((round(l), round(y*sy), round(l+w*sx), round((y+h)*sy)))

    def count(region, color):
        r, g, b = bytes.fromhex(color)
        return sum(abs(a-r) <= 3 and abs(d-g) <= 3 and abs(e-b) <= 3 for a, d, e in region.getdata())

    if paired_frame is not None:
        # The second toggle opens Signal Lab, the third returns to Workshop.
        # The first Right must leave the switch off. The second changes it.
        opened = 240 <= paired_frame < 320
        lit = paired_frame >= 272
        color = '8ceb84' if lit else 'ffb358'
        upper = count(box(393, 104, 12, 54), color)
        lower = count(box(393, 172, 12, 60), color)
        require(upper > 350 and (lower > 350 if opened else lower < 20), f'Wrong Signal Lab state in {path}')
        result.update(signalOpen=opened, signalOn=lit)
        if paired_frame >= 240:
            row, override = (0 if 336 <= paired_frame < 352 else None), None

    if not layout:
        for x, y, _, color in (STOCK, EDIT):
            require(count(box(x-24, y+5, 54, 280), color) < 20, f'Unapproved drawing in {path}')
        return result

    x, y, _, accent = layout
    color = override or accent
    # The stripe is present along the entire left edge. Only an interactive
    # frame extends beyond the 64-unit passive badge.
    stripe = count(box(x-3, y+4, 12, 54), color)
    lower = count(box(x-3, y+72, 12, 212), color)
    require(stripe > 350 and (lower > 1550 if row is not None else lower < 20),
            f'Wrong position, color or menu state in {path}: {stripe}/{lower}')
    title = box(x+15, y+7, 165, 34)
    ink = sum(min(pixel) > 210 for pixel in title.getdata())
    require(ink > 140, f'No visible title in {path}')
    result.update(stripePixels=stripe, titlePixels=ink)
    if row is not None:
        fills = [count(box(x+50, y+71+i*41, 90, 25), color) for i in range(3)]
        require([i for i, n in enumerate(fills) if n > 2500] == [row], f'Wrong selected row in {path}: {fills}')
        # Some regional fonts have no angle brackets. Verify both visible
        # indicators on the active row, independent of the installed font.
        markers = [count(box(x+dx, y+74+row*41, 17, 22), '10172b') for dx in (162, 290)]
        require(min(markers) > 85, f'Missing value arrows in {path}: {markers}')
        # Compare only the value cell. The pulse above it animates independently.
        cell = box(x+188, y+70+row*41, 98, 28)
        result.update(row=row, markers=markers, value=hashlib.sha256(cell.tobytes()).hexdigest())
    else:
        meter = box(x+13, y+42, 278, 12)
        width = count(meter, color) + count(meter, '33405e')
        require((1300 < width < 2850 if override else width > 3200), f'Wrong badge width in {path}: {width}')
        result.update(meterPixels=count(meter, color), trackPixels=width)
    return result


def replay(args, root, env, name, packages):
    folder = root / name
    profile = folder / 'profile'
    profile.mkdir()
    layout = {'stock': STOCK, 'edited': EDIT, 'pair': STOCK}.get(name)
    key = packages['stock']['id']
    owners = [key] if layout else []
    if name == 'pair':
        owners.append(packages['signal']['id'])
    frames = 404 if layout else 158
    steps = [step for step in STEPS if step[0] < frames]
    shots = {frame: value for frame, value in SHOTS.items() if frame < frames}
    # First open by holding L3, tapping L1 and releasing L3 first. Reopen
    # with a simultaneous chord. Hold confirm past closing to catch jumps.
    buttons = ['L3@125+6', 'L1@128+7']
    for frame, action, _, _ in steps[1:]:
        duration = {144: 9, 320: 10, 368: 28}.get(frame, 3)
        buttons.extend(f'{button}@{frame}+{duration}' for button in action.split('+'))
    game_env = dict(env, SLY3_UI_TRACE='1', SLY2N_SHOTAT=','.join(map(str, shots)),
                    SLY3_DUMPOIDS=',24,', SLY2N_PCOPT=PROMPTS[args.prompt_style])
    command = [args.runtime, '--data-dir', args.data, '--user-dir', profile, '--mods', folder / 'Mods',
               '--mod-test-world', '--headless', '--fixed-dt', '--renderer', 'opengl', '--size', '1280x720',
               '--screenshot', 'final.png', '--frame-dump', 'frames.txt', '--frames', str(frames),
               '--press', ','.join(buttons)]
    (folder / 'command.json').write_text(json.dumps(list(map(str, command)), indent=2), encoding='utf-8')
    log = play.execute(command, folder, 'game', game_env)
    live, done, _ = log.partition(f'{frames} frames: update ')
    require(done and 'native test floor ready' in live, f'Incomplete replay in {folder}')
    require(('disc: Europe' in live) == (args.region == 'Europe'), 'Wrong edition')
    require(not re.search(r'quarantined|guest rejected|guest shutdown failed|sly-runtime: (revoked|unable to start|skipped)', log),
            f'Unexpected guest failure in {folder}')
    active = re.findall(r'sly-runtime: active (\S+) ', live)
    released = re.findall(r'sly-runtime: released (\S+)', log)
    require(active == sorted(released) == owners
            and live.count('guest initialized, world 4') == log.count('guest stopped, HUD 0 bytes') == len(owners),
            f'Guest lifecycle mismatch in {folder}: {active}, {released}')
    rejected = re.findall(r'sly-runtime: rejected ([^\r\n]+)', log)
    require(rejected == ([f'{key}: grant mismatch, review this package again'] if name == 'denied' else []),
            f'Unexpected refusal in {folder}: {rejected}')
    trace = re.findall(r'guest ui: frame=(\d+) modal=(\d+) pressed=(\d+) held=(\d+)', live)
    observed = [(int(pressed), int(modal)) for _, modal, pressed, _ in trace]
    require(observed == ([(bits, modal) for _, _, bits, modal in steps] if layout else []),
            f'Unexpected UI input in {folder}: {trace}')
    images = {}
    for frame, (label, row, color) in shots.items():
        path, = folder.glob(f'frame_{frame:06d}_t*.png')
        images[label] = capture(path, layout, row, color, frame if name == 'pair' else None)
    movement = {}
    if layout:
        require(abs(images['pulse']['meterPixels'] - images['hud']['meterPixels']) > 80, 'Passive meter frozen')
        require(images['tempo']['value'] == images['calm']['value'] != images['quick']['value'], 'Tempo did not cycle')
        if name != 'pair':
            require(images['wrap']['value'] != images['mini']['value'], 'Badge did not change')
        positions = play.movement(folder / 'frames.txt', 24, 128)
        require(len(positions) == frames-128, 'Incomplete player tracking')
        drift = max(math.dist(positions[128], positions[f]) for f in range(128, 367))
        travel = math.dist(positions[368][:2], positions[395][:2])
        require(drift < 1 and travel > 25, f'Menu movement leak or no control after close: {drift}, {travel}')
        movement.update(driftCm=drift, travelCm=travel)
    return dict(frames=frames, active=active, rejected=rejected, controls=observed, captures=images, movement=movement)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    paths = ('runtime', 'cli', 'data', 'evidence')
    for name in paths:
        parser.add_argument(name, type=Path)
    parser.add_argument('--prompt-style', choices=PROMPTS, default='auto')
    parser.add_argument('--multiple', action='store_true', help='Also exercise focus across two independent menus')
    args = parser.parse_args()
    for name in paths:
        setattr(args, name, getattr(args, name).resolve(strict=name != 'evidence'))
    require(not any(args.evidence.is_relative_to(p) for p in (args.data, args.runtime.parent, args.cli.parent)),
            'Use a separate evidence folder')
    edition = json.loads((args.data / 'extraction_manifest.json').read_bytes())
    args.region = edition['region']
    require(edition['game'] == 'sly3' and args.region in ('Europe', 'USA'), 'Use extracted PAL or USA data')
    args.evidence.mkdir(exist_ok=True, parents=True)
    root = Path(tempfile.mkdtemp(prefix=f'ui-{args.region}-', dir=args.evidence))
    print(root, flush=True)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(('SLY2', 'SLY3', 'SLYFORGE', 'SAFEHOUSE'))}
    env.update(TEMP=str(root), TMP=str(root), SDL_AUDIODRIVER='dummy')
    inputs = dict(runtime=args.runtime, cli=args.cli)
    if args.cli.with_suffix('.dll').is_file():
        inputs['cliAssembly'] = args.cli.with_suffix('.dll')
    before = {name: play.digest(path) for name, path in inputs.items()}
    packages = prepare(args, root, env)
    cases = {}
    report = dict(region=args.region, promptStyle=args.prompt_style, inputs=before, packages=packages, cases=cases)
    runs = ['stock', 'edited', 'denied', 'disabled']
    if args.multiple:
        runs.insert(2, 'pair')
    for name in runs:
        cases[name] = replay(args, root, env, name, packages)
        require({k: play.digest(v) for k, v in inputs.items()} == before, 'Host or SDK changed during test')
        (root / 'report.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
        print('PASS', name, flush=True)
    require(cases['denied']['captures'] == cases['disabled']['captures'], 'Denied and disabled pictures differ')
    print('PASS', args.region, 'UI Workshop', flush=True)


if __name__ == '__main__':
    main()
