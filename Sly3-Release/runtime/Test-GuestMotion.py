"""Replay the scoped motion profile on a PAL or USA Test World (Python 3.10+, Pillow).

Use trusted local projects. Each run changes only a private guest source copy.
Compare the camera trace and pixels at the same actor position, and measure
door travel independently of camera changes using the renderer's hinge trace.
Use --moving-exit to check the rolling handoff with the current vehicle sample.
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

from PIL import Image, ImageChops

spec = importlib.util.spec_from_file_location('play', Path(__file__).with_name('Test-BehaviorFailures.py'))
play = importlib.util.module_from_spec(spec)
spec.loader.exec_module(play)

# Separate the camera change from the door change. Keep reach and seat clips
# identical, and drive only after the longest closing clip has finished.
ENTER = ('L3@460+3,R3@460+3,CROSS@470+2,LX=255@515+39,LY=201@515+24,'
         'TRIANGLE@571+2')
DRIVE = ENTER + ',CROSS@760+98'
EXIT_CASES = {'forward': 'CROSS', 'reverse': 'SQUARE', 'gentle-coast': 'CROSS'}
EXIT_FRAMES = 1370   # let even the lower rolling-resistance variant settle
CASES = {
    'jetpack': {
        'sample': '',
        'compatibility': 'compatibility',
        'camera': 'motion.lowerCm = 0.f; motion.upperCm = 0.f; motion.followSeconds = .04f;',
        'invalid': 'motion.followSeconds = 0.f;',
    },
    'coupe': {
        'sample': '',
        'compatibility': 'compatibility',
        'neutral': 'motion.pitchDeltaDegrees = 0.f;',
        'camera': 'motion.pitchDeltaDegrees = 10.f; motion.distanceMultiplier = 1.4f;',
        'door': 'motion.openSeconds = .3f; motion.closeSeconds = .4f; motion.swing = .6f;',
        'invalid': 'motion.swing = 2.f;',
    },
}


def require(ok, reason):
    if not ok:
        raise RuntimeError(reason)


def build(args, folder, kind, edit, env, gentle_coast=False):
    source = folder / 'source'
    sample = args.samples / kind
    edition = 'PAL' if args.region == 'Europe' else 'USA'
    expanded = args.samples / ('canal-coupe' if kind == 'coupe' else kind) / edition
    if not (sample / (kind + '.slyn')).is_file() and expanded.is_dir():
        sample = expanded
    shutil.copytree(sample, source, ignore=shutil.ignore_patterns('build', 'dist'))
    main = source / 'src/main.cpp'
    code = main.read_text(encoding='utf-8')
    anchor = 'sly_mod_submit_frame(&motion, sizeof motion);'
    if edit == 'compatibility':
        require(code.count('supportsMotion(in)') == 1, 'Expected one motion capability check')
        main.write_text(code.replace('supportsMotion(in)', 'false'), encoding='utf-8')
    elif edit:
        require(code.count(anchor) == 1, f'Missing or ambiguous motion submission in {main}')
        main.write_text(code.replace(anchor, edit + '\n        ' + anchor), encoding='utf-8')
    if gentle_coast:
        # Only the guest owns rolling resistance. Keep all physical assets
        # and the service brake identical in both forward runs.
        knob = 'constexpr float rollingBrake = 1.7f;'
        require(code.count(knob) == 1, 'Expected one Coupe rolling resistance setting')
        main.write_text(code.replace(knob, 'constexpr float rollingBrake = 1.25f;'), encoding='utf-8')
    stage = folder / 'stage'
    project, = source.glob('*.slyn')
    play.execute([args.cli, 'build', project, '--stage-test', stage], folder, 'build', env)
    for manifest in (stage / 'mod.json', stage / 'Overlay/mod.json'):
        doc = json.loads(manifest.read_text(encoding='utf-8'))
        require(doc['regions'] == [args.region], 'Staged region mismatch')
    return stage


def trace(path):
    cameras = {}
    tick = -1
    for line in path.read_text(encoding='ascii').splitlines():
        fields = line.split()
        if fields and fields[0] == 'F':
            tick = int(fields[1])
        elif fields and fields[0] == 'C':
            values = tuple(map(float, fields[1:]))
            require(len(values) == 7 and all(map(math.isfinite, values)), 'Invalid camera sample')
            cameras[tick] = values
    return cameras


def check_exit(case, log, dump, car, cameras):
    require(log.count('ignored exit during entry') == 1 and log.count('clip=6482 ') == 1
            and log.count('exited oid=38546, restored=24, parked=1') == 1, 'Entry or exit clip missing')
    driver = play.movement(dump, 24, 850)
    control = {int(f): int(oid) for f, oid in re.findall(r'cmtick f (\d+) .*? po (\d+) pos ', log)}
    pressed = 860
    require(control[pressed] == 38546, 'Driver was not controlling the vehicle')
    handoff = next(f for f in sorted(control) if f > pressed and control[f] == 24)
    require(pressed + 51 <= handoff < pressed + 100, 'Missing door/stand-up overlap')
    sign = -1 if case == 'reverse' else 1
    before = sign * (car[pressed][0] - car[pressed-1][0])
    after = sign * (car[pressed+1][0] - car[pressed][0])
    coast = sign * (car[handoff][0] - car[pressed][0])
    require(before > 5 and .8 * before < after <= before + .01 and coast > 40,
            f'Exit lost momentum: {before=} {after=} {coast=}')
    require(math.dist(car[EXIT_FRAMES-30][:2], car[EXIT_FRAMES-1][:2]) < 2, 'Vehicle failed to settle')
    # Compare the rendered driver to the moving chassis, including the first
    # tick under on-foot control. A stale world-space target fails this check.
    relative = [tuple(a-b for a, b in zip(driver[f], car[f])) for f in range(pressed, handoff+1)]
    require(max(map(math.dist, relative, relative[1:])) < 8 and math.dist(relative[0], relative[-1]) > 75,
            'Driver jumped or failed to pass through the door')
    require(abs(driver[handoff][2] - driver[handoff-1][2]) < 2, 'Driver height jumped on handoff')
    require(sign * (car[handoff+1][0] - car[handoff][0]) > .5
            and sign * (driver[handoff+1][0] - driver[handoff][0]) > .5,
            'Remaining motion was lost at ground contact')
    after_contact = sign * (car[handoff+15][0] - car[handoff][0])
    require(after_contact > 20, 'Vehicle stopped immediately after handoff')
    from vehicle_pose_test import check_blends
    blends = check_blends(log)
    pitches = [math.degrees(math.asin(cameras[f][5])) for f in range(800, handoff)]
    require(max(pitches) - min(pitches) < 1 and -27 < min(pitches) < -25, 'Unstable or steep chase view')
    require(math.dist(cameras[handoff][:3], cameras[handoff+1][:3]) < 15
            and math.dist(cameras[handoff][3:6], cameras[handoff+1][3:6]) < .02
            and cameras[1039][5] > -.3, 'Camera cut or failed to return to the on-foot view')
    return dict(handoff=handoff, first_step_cm=round(after, 2), coast_cm=round(coast, 2),
                after_contact_cm=round(after_contact, 2), blends=blends,
                pitch_degrees=round(pitches[0], 2), landing_z_cm=driver[handoff][2])


def hinge(log):
    samples = {}
    for match in re.finditer(r'vehicle door: frame (\d+) oid 38546 hinge left_door_hinge phase (\S+), '
                             r'(\d+) batches, pivot drift (\S+), mesh movement (\S+)', log):
        tick, phase, batches, drift, movement = match.groups()
        p, d, m = map(float, (phase, drift, movement))
        require(int(batches) > 0 and 0 < p <= 1 and 0 <= d < .01 and 0 <= m < 1e5,
                f'Invalid door transform at {tick}')
        samples[int(tick)] = (p, d, m)
    require(len(samples) > 10, 'Missing driver door animation')
    peak = max(p for p, _, _ in samples.values())
    start, end = min(samples), max(samples)
    full = [f for f, (p, _, _) in samples.items() if p == peak]
    require(samples[start][0] < .1 and samples[end][0] < .1 and end < 760,
            'Door did not complete its open/close cycle before driving')
    return dict(peak=peak, opening_frames=min(full)-start+1, closing_frames=end-max(full),
                max_pivot_drift=max(d for _, d, _ in samples.values()),
                max_mesh_movement=max(m for _, _, m in samples.values()))


def replay(args, folder, kind, case, edit):
    folder.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(('SLY2', 'SLY3'))}
    env.update(TEMP=str(folder), TMP=str(folder), SDL_AUDIODRIVER='dummy')
    stage = build(args, folder, kind, edit, env, case == 'gentle-coast')
    wasm = stage / 'binaries/main.wasm'
    result = dict(wasm=play.digest(wasm), assets={p.relative_to(stage).as_posix(): play.digest(p)
                  for p in stage.rglob('*') if p.is_file() and p != wasm})
    mods = folder / 'Profile/Mods'
    mods.mkdir(parents=True)
    env.update(SLY3_RUNTIME_TEST_BEHAVIOR=str(stage), SLY3_DUMPOIDS=',24,38546,',
               SLY2N_GADGETPRINT='1', SLY2N_RENDERALL='1', SLY3_VEHICLE_DOOR_TRACE='1')
    flight = kind == 'jetpack'
    frames, buttons, oid, first = (109, 'L1@66+43', 24, 66) if flight else (870, DRIVE, 38546, 760)
    if args.moving_exit:
        env.update(SLY3_VEHICLE_SPAWN_TRACE='1', SLY3_VEHICLE_POSE_TRACE='1', SLY3_CMTICK='1')
        frames = EXIT_FRAMES
        buttons = ENTER + f',TRIANGLE@655+2,{EXIT_CASES[case]}@760+115,TRIANGLE@860+2'
    image = folder / 'screen.png'
    argv = [args.runtime, '--data-dir', args.data, '--user-dir', mods.parent, '--mods', mods,
            '--mod-test-world', '--no-mod-packages', '--mod-package', stage / 'Overlay', '--headless',
            '--fixed-dt', '--renderer', 'opengl', '--size', '1280x720', '--screenshot', image,
            '--frame-dump', 'frames.txt', '--frames', str(frames), '--press', buttons]
    if not flight:
        env['SLY2N_SHOTAT'] = '859,885,910,928,936,950,980' if args.moving_exit else '610,655,710'
        argv.append('--vehicle-spawn-playtest')
    result.update(frames=frames, buttons=buttons)
    if case == 'invalid':
        try:
            play.execute(argv, folder, 'game', env)
        except RuntimeError as err:
            require('exited 1,' in str(err), f'Unexpected failure: {err}')
        else:
            raise RuntimeError('Invalid motion profile accepted')
        text = (folder / 'game.log').read_text(encoding='utf-8', errors='replace')
        require('registration declined or invalid' in text and 'out-of-range behavior response' in text
                and 'guest initialized' not in text and 'equipped on' not in text and ' parked oid=' not in text,
                'Invalid profile failed for a different reason or reached activation')
        result['refused'] = True
        return result

    log = play.execute(argv, folder, 'game', env)
    require(log.count(f'{play.ROLE[kind]} guest initialized, world 4') == 1 and 'native test floor ready' in log
            and 'quarantined' not in log and 'guest stopped, HUD 0 bytes' in log
            and f'{frames} frames: update ' in log, 'Replay did not complete cleanly')
    require(('jetpack: start ' if flight else 'entered oid=38546, driver=24') in log, 'Missing activation')
    dump = folder / 'frames.txt'
    actor = play.movement(dump, oid, first)
    require(len(actor) == frames - first, 'Missing movement samples')
    pos = actor[frames-1]
    travel = pos[2] - actor[first][2] if flight else math.dist(pos[:2], actor[first][:2])
    require(travel > 100, 'Missing actor travel')
    cameras = trace(dump)
    result.update(image=play.digest(image), position=pos, travel_cm=round(travel, 2), camera=cameras[frames-1])
    if args.moving_exit:
        result['exit'] = check_exit(case, log, dump, actor, cameras)
    elif not flight:
        result['hinge'] = hinge(log)
    return result


def compare(folder, results, kind):
    stock, camera = results['sample'], results['camera']
    require(len({case['wasm'] for case in results.values()}) == len(results), 'Missing guest mutation')
    require(all(case['assets'] == stock['assets'] for case in results.values()), 'Non-WASM payload changed')
    legacy = results['compatibility']
    neutral = results.get('neutral', stock)
    require(legacy['camera'] == neutral['camera'] and legacy['image'] == neutral['image'],
            'Neutral guest camera or image differs from compatibility behavior')
    shift = math.dist(stock['camera'][:3], camera['camera'][:3])
    require(math.dist(stock['position'], camera['position']) < .1, 'Actor moved between camera captures')
    with Image.open(folder/'sample/screen.png') as before, Image.open(folder/'camera/screen.png') as after:
        require(before.size == after.size == (1280, 720), 'Unexpected capture dimensions')
        # Exclude HUD corners and low-amplitude texture noise.
        crop = (220, 100, 1060, 565)
        diff = ImageChops.difference(before.convert('RGB').crop(crop), after.convert('RGB').crop(crop))
        changed = sum(diff.convert('L').histogram()[12:])
    camera.update(camera_shift_cm=round(shift, 2), changed_pixels=changed)
    require(shift > 1 and changed > 1000, f'No visible {kind} camera change: {shift=} {changed=}')
    if kind == 'coupe':
        lift = math.degrees(math.asin(stock['camera'][5]) - math.asin(neutral['camera'][5]))
        require(abs(lift - 4) < .05 and stock['image'] != neutral['image']
                and math.dist(stock['position'], neutral['position']) < .1,
                f'Expected four degrees more forward visibility without changing the route, got {lift=}')
        stock['forward_lift_degrees'] = round(lift, 2)
        a, b = stock['hinge'], results['door']['hinge']
        require(abs(a['peak'] - 1) < .001 and abs(b['peak'] - .6) < .001
                and a['opening_frames'] > b['opening_frames'] + 10
                and a['closing_frames'] > b['closing_frames'] + 10
                and a['max_mesh_movement'] > b['max_mesh_movement'] > 0,
                f'Door response did not follow guest timing or swing: {a} {b}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--moving-exit', action='store_true', help='Test forward, reverse and low-drag exits')
    for name in ('runtime', 'cli', 'data', 'samples', 'evidence'):
        parser.add_argument(name, type=lambda s: Path(s).resolve())
    args = parser.parse_args()
    require(not any(args.evidence.is_relative_to(p) for p in (args.data, args.samples)), 'Separate evidence required')
    game = json.loads((args.data/'extraction_manifest.json').read_text(encoding='utf-8'))
    args.region = game['region']
    require({'Europe':'SCES-53409', 'USA':'SCUS-97464'}[args.region] in game['disc'], 'Invalid game serial')
    args.evidence.mkdir(exist_ok=True, parents=True)
    root = Path(tempfile.mkdtemp(prefix='guest-motion-', dir=args.evidence))
    print(root, flush=True)
    report = dict(disc=game['disc'], host=play.digest(args.runtime), cli=play.digest(args.cli), cases={})
    cases = {'coupe': dict.fromkeys(EXIT_CASES, '')} if args.moving_exit else CASES
    for kind, mutations in cases.items():
        folder = root / kind
        folder.mkdir()
        results = report['cases'][kind] = {}
        for case, edit in mutations.items():
            results[case] = replay(args, folder / case, kind, case, edit)
            require(play.digest(args.runtime) == report['host'] and play.digest(args.cli) == report['cli'],
                    'Runtime or CLI changed during replay')
            (root/'report.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
            print('replayed', kind, case, flush=True)
        if args.moving_exit:
            forward, reverse, gentle = (results[name] for name in EXIT_CASES)
            require(forward['wasm'] == reverse['wasm'] != gentle['wasm'],
                    'Only the low-drag case should change the guest')
            require(forward['assets'] == reverse['assets'] == gentle['assets'], 'Non-WASM payload changed')
            require(gentle['exit']['coast_cm'] > forward['exit']['coast_cm'] + 10,
                    'Guest rolling resistance was ignored during exit')
            print('PASS', {key: value['exit'] for key, value in results.items()}, flush=True)
            continue
        compare(folder, results, kind)
        (root/'report.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
        print('PASS', kind, results['camera']['camera_shift_cm'], 'cm',
              results['camera']['changed_pixels'], 'pixels', flush=True)


if __name__ == '__main__':
    main()
