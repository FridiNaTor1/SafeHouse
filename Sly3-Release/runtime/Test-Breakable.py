"""Replay --smoke-breakable exports using a diagnostic hit or controller actions.

Python 3.10+, Sly3-Release, an extracted PAL or USA installation and the
corresponding SDK smoke folder. Each replay uses an isolated profile.
Both modes position the character near the fixture. The --pad run drives
movement and three Square presses through the game's controller replay.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
from zipfile import ZipFile


def require(condition, reason):
    if not condition:
        raise RuntimeError(reason)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest().upper()


def check_stock(data, expected):
    for name in ('166 o_cave_a/Objects.bin', '161 chair/Objects.bin',
                 '005 o_minecart_hide/Objects.bin', '159 o_table_bar/Objects.bin',
                 'Groups.bin', 'Options.bin'):
        rel = 'Worlds/o_cave_a/World/' + name
        require(digest(data / rel) == expected[rel], 'Mismatched or changed installation ' + rel)


def replay(args, proof, root, name, breaks, loot):
    folder = root / name
    mods = folder / 'profile/Mods'
    mods.mkdir(parents=True)
    package = args.smoke / (name + '.sly3mod')
    overlay = folder / 'level'
    files = ['mod.json', 'files/Worlds/o_cave_a/World/161 chair/Objects.bin',
             'files/Worlds/o_cave_a/World/166 o_cave_a/Objects.bin']
    if name == 'cart-none':
        files.append('files/Worlds/o_cave_a/World/005 o_minecart_hide/Objects.bin')
    with ZipFile(package) as archive:
        require(sorted(archive.namelist()) == sorted(files), 'Unexpected package contents')
        for filename in files:
            dest = overlay / filename
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(archive.read(filename))
    return run_game(args, proof, folder, mods, package, name, breaks, loot)


def run_game(args, proof, folder, mods, package, name, breaks, loot):
    # Reload exactly the prior private profile without the overlay. The original
    # chair uses its template ID for events and its placement ID for draw state.
    stock = package is None
    template = proof['templateId']
    oid = template if stock else proof['uniqueId']
    placement = proof['proxyId'] if stock else oid
    env = {k: v for k, v in os.environ.items()
           if not k.upper().startswith(('SLY2', 'SLY3', 'SLYFORGE', 'SAFEHOUSE'))}
    env.update(SLY2N_BRKDEBUG='1', SLY3_TICKOID=str(placement), SLY2N_FRAMETICK='10',
               SLY2N_PICKUPPRINT='1', SDL_AUDIODRIVER='dummy')
    duration = 480 if args.pad else 145
    if args.pad:
        route = folder / 'attacks.route'
        route.write_text('after-warp 0\nwait 280\naim 8 -3217 -4380 walk SQUARE@4+3\n'
                         'input 170 SQUARE@51+4,SQUARE@110+4\nwait 5\n', encoding='ascii')
        env.update(SLY2N_TELEPORT='-3220 -4540 -620@230,k', SLY2N_ROUTE=str(route))
    else:
        env.update(SLY2N_TELEPORT='-3120 -4560 -636@22,k', SLY3_BRKHIT='65:-3217 -4380 -694')
    overlay_args = [] if stock else ['--mod-package', folder / 'level']
    command = [args.exe, '--data-dir', args.data, '--user-dir', mods.parent, '--mods', mods,
               '--no-mod-packages', *overlay_args, '--world', '11', '--headless',
               '--fixed-dt', '--renderer', 'opengl', '--size', '800x600', '--frames', str(duration)]
    with (folder / 'game.log').open('wb') as stdout, (folder / 'error.log').open('wb') as stderr:
        subprocess.run(command, cwd=folder, env=env, stdout=stdout, stderr=stderr, timeout=135,
                       check=True, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    game = (folder / 'game.log').read_text(errors='replace')
    errors = (folder / 'error.log').read_text(errors='replace')
    require(f'{duration} frames:' in game, 'Missing frames')
    if stock:
        require('mods: package ' not in game and f"breakable {proof['uniqueId']}:" not in game,
                'Prior overlay is still active')
        require(f'breakable {template} hit by 24 (filter 0x2 bytes 0x2), event 0 at (-3217 -4380 -694)' in game,
                'Missing the original chair at the edited placement')
    else:
        require('mods: package world-editor' in game, 'Missing overlay')
    require(f'breakable {template}: 2 triggers, 1 events, first with 4 items, 1 drops' in game and
            re.search(rf'event -1 n 1: .*?\{{1 {template}\}} .*?\{{10 -1\}}', game),
            'Shared chair template no longer has the original action')
    states = re.findall(rf'breakable-run: .*?oid {oid} \w+ current (\d+) of (\d+) \(n ([-\d]+)\) hits (\d+) hitter 24', errors)
    expected = ('1', '1', '-9', '0') if breaks else ('0', '2', '-1', '0')
    if name == 'hits':
        expected = ('0', '2', '2', '1')
    if name == 'cart-none':
        require(f"breakable {proof['secondId']}: " in game and
                f"breakable {proof['uniqueCartId']}: " in game, 'Missing second chair or minecart')
    expected_states = [expected]
    if args.pad:
        require('route: completed at frame 463 ' in game, 'Controller replay incomplete')
        if name == 'hits':
            expected_states.extend([('1', '2', '1', '0'), ('2', '2', '-9', '0')])
            breaks = loot = True
        elif not breaks:
            expected_states *= 3
        contacts = game.count(f'breakable {oid} hit by 24 (filter 0x2 ')
        require(contacts == len(expected_states), f'{name} expected cane contacts, saw {contacts}')
    require(states == expected_states, f'{name} hit states {states}')
    frames = {int(t): int(state) for t, state in re.findall(
        rf'tick f (\d+) .*\ntickoid {placement} .* inworld ([01])', game)}
    before, after = (60, 70)
    if args.pad:
        before, after = (400, 410) if name == 'hits' else (280, 300)
    last = (duration - 1) // 10 * 10
    require(set(frames) == set(range(0, duration, 10)) and
            all(state == 1 for t, state in frames.items() if t <= before) and
            all(state == int(not breaks) for t, state in frames.items() if t >= after),
            f'{name} unexpected presence {frames}')
    drops = game.count(f'breakable {oid}: drops from ')
    require(drops == int(loot), f'{name} unexpected loot events {drops}')
    # A swing can also hit the table and other props. Attribute a pickup
    # request to the chair by both the log owner and the placement origin.
    requested = re.findall(rf'breakable {oid}: drops from [^\n]+\ndrops: (\d+) coins \(counters', game)
    if stock or (name == 'hits' and args.pad):
        require(len(requested) == 1 and int(requested[0]) > 0, 'Missing automatic loot')
    else:
        require(requested == (['5'] if loot else []), f'{name} requested coins {requested}')
    placed = re.findall(r'drops: (\d+) of (\d+) \(cid 0x67\) from \(-3217 -4379 -596\)', game)
    require(placed == [(n, n) for n in requested], f'{name} actual coin placements {placed}')
    print('PASS', name, 'in world after hit', frames[last], 'drop actions', drops, 'coins requested', requested)
    return dict(sha256=None if stock else digest(package), placement=placement,
                frames=frames, hits=states, drops=drops, coins=requested, placed=placed)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('exe', 'data', 'smoke', 'output'):
        parser.add_argument(name, type=lambda s: Path(s).resolve())
    parser.add_argument('--pad', action='store_true', help='Use controller replay for all hits')
    args = parser.parse_args()
    proof = json.loads((args.smoke / 'breakable-pass.json').read_bytes())
    require(proof['Region'] in ('Europe', 'USA') and proof['Code'] == 'o_cave_a', 'Wrong fixture')
    check_stock(args.data, proof['stock'])
    args.output.mkdir(parents=True, exist_ok=True)
    root = Path(tempfile.mkdtemp(prefix='chair-' + proof['Region'] + '-', dir=args.output))
    print(root, flush=True)
    result = dict(edition=proof['Region'], runtime=digest(args.exe), uniqueId=proof['uniqueId'],
                  input='pad' if args.pad else 'diagnostic', positioned=True, cases={})
    try:
        for name, breaks, loot in [('reopened', True, True), ('none', True, False), ('unbreakable', False, False),
                                   ('hits', False, False), ('cart-none', True, True)]:
            result['cases'][name] = replay(args, proof, root, name, breaks, loot)
        if args.pad:
            disabled = root / 'disabled'
            disabled.mkdir()
            mods = root / 'unbreakable/profile/Mods'
            result['cases']['disabled'] = run_game(args, proof, disabled, mods, None, 'disabled', True, True)
    finally:
        check_stock(args.data, proof['stock'])
    require(digest(args.exe) == result['runtime'], 'Game changed during test')
    (root / 'verified.json').write_text(json.dumps(result, indent=2) + '\n')


if __name__ == '__main__':
    main()
