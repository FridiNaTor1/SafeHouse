"""Build the offline SlyForge reference from the Guest Kit, guides and samples."""

import argparse
import json
from pathlib import Path, PurePosixPath
import re

from sdk_examples import examples
from sdk_headers import GROUPS, HEADERS, path
from sdk_symbols import symbols
from sdk_notes import annotate
from sdk_api_nl import DESCRIPTIONS
from sdk_limits_nl import LIMITS, SHARED


SDK_ROOT = 'downloads/slyforge-sdk'
INCLUDE_ROOT = 'tools/SlyForgeSDK/guest/include'


def read(file):
    return file.read_text(encoding='utf-8-sig')


def same_keys(label, expected, actual):
    difference = set(expected) ^ set(actual)
    if difference:
        raise ValueError(f'{label} mismatch: {sorted(difference)}')


def link_declarations(entry, header):
    """Match the shipped callable, not the catalog display name or a call in a body."""
    key = entry['name']
    name = entry['signature'].partition('(')[0].split()[-1]
    matches = [
        s for s in header['symbols']
        if s['kind'] in ('function', 'method') and s['access'] == 'public'
        and (s['qualified'] == name or s['qualified'].endswith('::' + name))
    ]
    # Dot and double-colon catalog keys are distinct for the overloads below.
    if name in ('slyforge::ui::setText', 'slyforge::ui::setValue', 'slyforge::ui::focus'):
        param = 'Lease&' if name.endswith('focus') else 'Ticket&'
        matches = [s for s in matches if (param in entry['signature']) == (param in s['signature'])]
    if name in ('sly::npc::update', 'sly::boss::update'):
        matches = [s for s in matches if 'Host&' not in s['signature']]
    families = {'behavior::readFrame', 'behavior::submitFrame', 'supportsMotion', 'supportsParts'}
    if not matches or (len(matches) > 1 and key not in families):
        raise ValueError(f'{header["path"]} has {len(matches)} candidates for {key} ({name})')
    for symbol in matches:
        if symbol['api']:
            raise ValueError(f'Conflicting API links for {name} in {header["path"]}')
        symbol['api'].append(key)
    header['api'].append(key)
    entry['lines'] = [s['line'] for s in matches]


def load_api(sdk, headers):
    catalog = json.loads(read(sdk / 'guide/API-CATALOG.json'))
    if catalog != json.loads(read(sdk / 'samples/sdk/API-CATALOG.json')):
        raise ValueError('The guide and Guest Kit API catalogs disagree')
    names = [entry['name'] for entry in catalog]
    if len(set(names)) != len(names):
        raise ValueError('Duplicate API keys in the catalog')
    same_keys('Dutch descriptions', names, DESCRIPTIONS)
    same_keys('Dutch constraints', names, set(LIMITS) | set(SHARED))
    english = {e['name']: e['limit'] for e in catalog}
    for entry in catalog:
        key = entry['name']
        origin = SHARED.get(key, key)
        if entry['limit'] != english[origin]:
            raise ValueError(f'Update Dutch constraints for {key} separately from {origin}')
        entry.update(descriptionNl=DESCRIPTIONS[key], limitNl=LIMITS[origin], header='', lines=[])
        if entry['type'] in ('cli', 'ipc'):
            continue
        prefix = 'guest/include/'
        if not entry['source'].startswith(prefix):
            raise ValueError(f'Unexpected declaration source for {key}')
        entry['header'] = entry['source'][len(prefix):]
        link_declarations(entry, headers[entry['header']])
    return catalog


def file_kind(name):
    if name.endswith('.rs'):
        return 'rust'
    if not name.endswith('.h'):
        return 'support'
    return 'detail' if '/detail/' in name else 'public'


def includes(name, source):
    local = PurePosixPath(name).parent
    for quote, operand in re.findall(r'^\s*#include\s*(["<])([^>"]+)[>"]', source, re.M):
        if quote == '"':
            yield (local / operand).as_posix()
        elif operand.startswith('sly/'):
            yield operand


def inventory(root):
    return {f.relative_to(root).as_posix() for f in root.rglob('*') if f.is_file()}


def check_mirror(sdk, include, files):
    """The samples carry a subset. Never merge a different version into the kit."""
    mirror = sdk / 'samples/sdk/include'
    copies = inventory(mirror)
    if not copies:
        raise ValueError(f'Missing sample headers in {SDK_ROOT}/samples/sdk/include')
    if copies - files:
        raise ValueError(f'Sample files missing from the Guest Kit: {sorted(copies - files)}')
    changed = [name for name in sorted(copies) if read(mirror / name) != read(include / name)]
    if changed:
        raise ValueError(f'Sample and Guest Kit sources disagree: {changed}')


def build(sdk, revision):
    if not re.fullmatch('[a-f0-9]{7,40}', revision):
        raise ValueError('Supply the hexadecimal Git revision of the checked-out sources')
    include = sdk.resolve().parent.parent / INCLUDE_ROOT
    files = inventory(include)
    same_keys('Shipped include files and header notes', files, map(path, HEADERS))
    check_mirror(sdk, include, files)
    cards = examples(sdk)
    same_keys('Examples', cards, HEADERS)
    same_keys('Group IDs', (v['group'] for v in HEADERS.values()), (g['id'] for g in GROUPS))
    headers = {}
    detail_entry_points = {'detail/debug_sample': 'debug', 'detail/garage_icons': 'garage'}
    for key, metadata in HEADERS.items():
        name = path(key)
        source = read(include / name)
        kind = file_kind(name)
        entry_point = path(detail_entry_points.get(key, key))
        directive = f'#include <{entry_point}>' if entry_point.endswith('.h') else ''
        deps = list(includes(name, source))
        if not (sdk / metadata['guide']).is_file():
            raise ValueError(f'Missing guide for {name}')
        for other in deps + metadata['related']:
            if other not in files or other == name:
                raise ValueError(f'Invalid related header {other} on {name}')
        headers[name] = dict(path=name, kind=kind, **metadata, include=directive, includes=deps,
                             source=source, symbols=symbols(name, source), api=[], examples=cards[key])
    api = load_api(sdk, headers)
    entries = list(headers.values())
    annotate(entries)
    stats = dict(files=len(entries), headers=sum(h['path'].endswith('.h') for h in entries),
                 publicHeaders=sum(h['kind'] == 'public' for h in entries),
                 detailHeaders=sum(h['kind'] == 'detail' for h in entries),
                 symbols=sum(len(h['symbols']) for h in entries),
                 api=len(api), headerApi=sum(bool(entry['header']) for entry in api),
                 examples=sum(len(h['examples']) for h in entries))
    return dict(schema=1, revision=revision, root=SDK_ROOT, includeRoot=INCLUDE_ROOT, stats=stats,
                groups=GROUPS, headers=entries, api=api)


def encode(data):
    content = json.dumps(data, ensure_ascii=False, separators=(',', ':'), allow_nan=False)
    if re.search(r'(?i)(?:[a-z]:[/\\](?:users|slyforge|ps4)|/(?:home|Users)/[^/]+/)', content):
        raise ValueError('Unexpected machine-local path in the reference')
    return (content + '\n').encode('utf-8')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('sdk', type=Path, help='Input directory downloads/slyforge-sdk')
    parser.add_argument('--revision', required=True, help='Git commit of the input tree')
    parser.add_argument('-o', '--output', type=Path, required=True, help='JSON destination')
    parser.add_argument('--check', action='store_true', help='Compare existing output without writing')
    args = parser.parse_args()
    data = build(args.sdk, args.revision)
    payload = encode(data)
    if args.check:
        if not args.output.is_file() or args.output.read_bytes() != payload:
            parser.error('Reference is missing or out of date')
    else:
        roots = (args.sdk.resolve(), args.sdk.resolve().parent.parent / INCLUDE_ROOT)
        if args.output.suffix.lower() != '.json' or any(p in args.output.resolve().parents for p in roots):
            parser.error('Choose an output JSON outside the input SDK and Guest Kit headers')
        args.output.write_bytes(payload)
    print(json.dumps(data['stats']))


if __name__ == '__main__':
    main()
