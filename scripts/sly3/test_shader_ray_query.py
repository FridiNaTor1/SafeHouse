#!/usr/bin/env python3
"""Exercise the optional Win64 Vulkan query path using the same closed room.

Run with --exe ... --out <new-folder>. No disc, mod approval or user profile.
Start with "probe" on a new driver. Run "matrix" only on a capable device.
Use "fallback" on a capable target to test optional feature failure handling.
"unsupported" requires a successfully rendered room via software traversal.
No GPU is needed for --selftest (this only checks the assertion logic).
"""
from pathlib import Path
import argparse
import hashlib
import json
import re

import numpy as np

from run_shader_studio import batch, expect, invoke, json_write
import test_studio_world as world

FAILURES = {
    'raydevice': 'unsupported', 'rayentry': 'unsupported',
    'raylayout': 'unsupported', 'raypipeline': 'pipeline',
    'raybuffer': 'scene-rejected', 'rayscene': 'scene-rejected'
}


def reports(text, cases, path):
    expect('studio-test: passed' in text and 'applied studio-look (Vulkan)' in text,
           f'Not a finished Vulkan run at {path}')
    expect(not re.search(r'(?i)VUID-|validation error|device (?:was )?lost|VK_ERROR_DEVICE_LOST|frame bypassed', text),
           f'GPU error or bypass at {path}')
    records = [json.loads(s) for s in re.findall(r'^studio-test: ray (\{[^\n]*\})$', text, flags=re.M)]
    active = [(name, 18 if v['room'] == 2 else 16) for name, v in cases.items() if v.get('strength', 1)]
    expect(len(records) == len(active), f'Missing or duplicate query results in {path}')
    for (name, count), record in zip(active, records):
        for key in ('triangles', 'queryDraws', 'softwareDraws'):
            expect(type(record.get(key)) is int and record[key] >= 0, f'{path}/{name}: malformed {key}')
        if record.get('active') is True:
            expect(record.get('state') == 'bound' and record['triangles'] == count and
                   record['queryDraws'] > 0 and record['softwareDraws'] == 0,
                   f'{path}/{name}: query did not process the expected room')
        else:
            expect(record.get('active') is False and record.get('state') not in ('bound', 'ready', None) and
                   record['triangles'] == record['queryDraws'] == 0 and record['softwareDraws'] > 0,
                   f'{path}/{name}: incomplete fallback')
    return records


def render(host, root, key, view, capture, *, ray=False, serial=False, failure=None, validate=False):
    cases, graph = world.recipe(view)
    selection = {'SLYFORGE_VK_RAY_QUERY': '1' if ray else '0'}
    if failure:
        selection['SLY2N_VKFAIL'] = failure
    if serial:
        selection['SLY2N_VKTHREAD'] = '0'
    if validate:
        selection['SLY2N_VKVALIDATE'] = '1'

    def launch(cmd, env, cwd, name):
        env.update(selection)
        json_write(cwd/'selection.json', selection)
        capture(cmd, env, cwd, name)

    images = batch(host, root, 'vk', key, 'room', cases, document=graph, capture=launch)
    location = root/'sessions'/'vk'/key
    text = (location/'native.log').read_text('utf-8', errors='replace')
    expect('failed edit and restore passed' in text, 'Rollback not covered')
    if validate:
        expect('the validation layer is not installed' not in text and 'Vulkan validation:' not in text,
               f'Validation unavailable or warning present at {location}')
    if ray:
        observed = reports(text, cases, location)
    else:
        expect('studio-test: ray ' not in text and 'Vulkan post ray query: queued' not in text
               and not re.search(r'VUID-|[Vv]alidation [Ee]rror', text), f'Bad baseline {location}')
        observed = []
    data = {name:world.rgb(image).astype(np.int16) for name, image in images.items()}
    for name in ('blocked', 'card'):
        if (name == 'blocked' and view == 'reflection') or (name == 'card' and view == 'diffuse') or view == 'budget':
            continue
        if view == 'reflection' or (name == 'blocked' and view in ('diffuse','final','hybrid')):
            expect(np.any(data[name] != data['open']), f'{key}: {name} has no visible effect')
    expect(np.array_equal(data['open'], data['restored']), f'{key}: stale geometry')
    return observed, data


def parity(result, ref, max_error):
    expect(ref.keys() == result.keys(), 'Different room sequences')
    rows = {}
    for key in result:
        error = np.abs(result[key]-ref[key]).max(axis=2)
        rows[key] = dict(peak=int(error.max()),changed=int((error>0).sum()),
                         above=int((error>max_error).sum()),limit=max_error)
    return rows

def check(exe, base, mode, capture=invoke, validate=False):
    exe, base = Path(exe).resolve(), Path(base).resolve()
    expect(exe.is_file(), f'Host missing: {exe}')
    expect(mode in ('matrix','probe','unsupported','fallback'), 'Invalid selection')
    base.mkdir(exist_ok=False, parents=True)
    with exe.open('rb') as binary:
        result = dict(sha256=hashlib.file_digest(binary,'sha256').hexdigest(),
                      request=mode,validationRequested=validate,views={})
    json_write(base/'request.json',result)
    worlds = {}
    for view in (world.VIEWS if mode=='matrix' else ('final',)):
        _, ref = render(exe,base,'reference-'+view,view,capture,validate=validate)
        runs = ['query']
        if mode=='matrix' and view == 'final':
            runs += ['serial']
        if mode=='fallback':
            runs.extend(FAILURES)
        for key in runs:
            location = key+'-'+view
            evidence, frames = render(exe,base,location,view,capture,ray=True,serial=key=='serial',
                                      failure=key if key in FAILURES else None,validate=validate)
            active = all(row['active'] for row in evidence)
            expect(all(row['active']==active for row in evidence), 'Unstable query availability')
            # The fully covered room has no coplanar objects of different
            # materials. The GPU triangle traversal may round barycentrics
            # differently. A failed enablement must be identical to baseline.
            pairs = parity(frames,ref,1 if active else 0)
            result['views'][location] = dict(rows=evidence, checks=pairs, active=active)
            json_write(base/'observed.json',result)
            print(location, 'query' if active else 'fallback', evidence[0]['state'],
                  'peak',max(r['peak'] for r in pairs.values()),flush=True)
            expect(all(v['above']==0 for v in pairs.values()), f'{location}: image mismatch')
            if mode != 'probe':
                expect(active == (mode!='unsupported' and key not in FAILURES),
                       f"{location}: observed {evidence[0]['state']}")
            if key in FAILURES:
                expect(all(item['state']==FAILURES[key] for item in evidence),
                       f"{location}: wrong fallback {evidence[0]['state']}")
            if key=='query':
                worlds[view]=frames
    if mode=='matrix':
        result['visible']=world.check_images(worlds)
        expect(not result['visible']['failed'], 'One or more visibility checks failed')
    result['passed']=True
    json_write(base/'passed.json',result)


def selftest():
    cases={'open':{'room':1}, 'bypass':{'room':1,'strength':0}, 'blocked':{'room':2}}
    row=dict(active=True,state='bound',triangles=16,queryDraws=2,softwareDraws=0)
    miss=dict(active=False,state='unsupported',triangles=0,queryDraws=0,softwareDraws=2)
    def log(*rows):
        return ('applied studio-look (Vulkan)\n' + ''.join('studio-test: ray '+json.dumps(v)+'\n' for v in rows)
                + 'studio-test: passed\n')
    reports(log(row, dict(row,triangles=18)), cases, '.')
    reports(log(miss, miss), cases, '.')
    for bad in (log(), log(row,row),log(miss), log(dict(miss,queryDraws=1),miss),
                log(dict(miss,softwareDraws=0),miss),log(miss,miss)+'VUID-example',
                log(miss,miss)+'Vulkan: the GPU device was lost (a command faulted)'):
        try:
            reports(bad,cases,'.')
        except (RuntimeError, ValueError, AssertionError):
            continue
        raise AssertionError('Accepted malformed or stale diagnostics')
    p = {'a':np.zeros((2,2,3),dtype=np.int16)}
    q = {'a':np.ones_like(p['a'])}
    expect(parity(p,q,0)['a']['above']==4 and parity(p,q,1)['a']['above']==0,'Tolerance')
    print('Ray result reader, error paths and RGB bounds passed')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe',type=Path)
    parser.add_argument('--out',type=Path)
    parser.add_argument('--case',choices=('matrix','probe','unsupported','fallback'),default='probe')
    parser.add_argument('--validate',action='store_true',help='Require installed Khronos validation layers')
    parser.add_argument('--selftest',action='store_true')
    args=parser.parse_args()
    if args.selftest:
        selftest()
    else:
        if not args.exe or not args.out:
            parser.error('--exe and --out are required')
        check(args.exe,args.out,args.case,validate=args.validate)
