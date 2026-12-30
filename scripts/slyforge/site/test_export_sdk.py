"""Offline contract checks against the actual Guest Kit, using only the standard library."""

import argparse
from collections import Counter
import json
from pathlib import Path
import re
import unittest
from unittest.mock import patch

from export_sdk import build, check_mirror, encode, read
from sdk_symbols import symbols


# This identifies the snapshot for which the coverage assertions were written.
# Specify --revision when checking the JSON output for another source commit.
REVISION = '7efe07b2c6ee8760a3eb3e0a2af22b30e7129031'
SDK = Path('downloads/slyforge-sdk')
REFERENCE = None
VOYAGE = {'sly/atlas.h', 'sly/plot.h', 'sly/ship.h'}


def numbers(s, dutch):
    """Compare numeric magnitudes including repeat occurrences across locales."""
    sep = r'\.' if dutch else ','
    value = re.sub(r'(?<=\d)' + sep + r'(?=\d{3}(?!\d))', '', s)
    if dutch:
        value = value.replace(',', '.')
    return Counter(re.findall(r'\d+(?:\.\d+)?', value))


def parameters(signature):
    text = signature[signature.index('(')+1:signature.rindex(')')]
    return re.sub(r'\s|(?:\b\w+::)+', '', text)


class ReferenceTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.data = build(SDK, REVISION)
        cls.headers = {item['path']: item for item in cls.data['headers']}
        cls.api = {item['name']: item for item in cls.data['api']}

    def bilingual(self, text):
        self.assertEqual({'en', 'nl'}, set(text))
        for value in text.values():
            self.assertTrue(value.strip())
            self.assertNotIn(';', value)

    def test_counts(self):
        self.assertEqual(self.data['stats'], dict(
            files=38, headers=36, publicHeaders=34, detailHeaders=2,
            symbols=1856, api=238, headerApi=204, examples=49))
        self.assertEqual(44, len({e['code'] for h in self.headers.values() for e in h['examples']}))
        self.assertEqual(Counter(a['type'] for a in self.api.values()),
                         {'helper':180, 'export':5, 'import':19, 'ipc':28, 'cli':6})
        self.assertEqual(218, sum(len(a['lines']) for a in self.api.values()))

    def test_offline_round_trip(self):
        payload = encode(self.data)
        self.assertEqual(self.data, json.loads(payload))
        self.assertEqual(payload, encode(build(SDK, REVISION)))
        self.assertNotIn(b'\r', payload)
        self.assertNotIn(b'\xef\xbb\xbf', payload)
        if REFERENCE is not None:
            self.assertEqual(REFERENCE.read_bytes(), payload, 'Stored reference differs from generator')

    def test_privacy_and_paths(self):
        payload = encode(self.data).decode('utf-8')
        self.assertNotRegex(payload, r'(?i)(?:\b[A-Z]:[/\\]|/Users/|/home/|/mnt/|/tmp/|file://)')
        paths = [self.data['root'], self.data['includeRoot']]
        for h in self.headers.values():
            paths.extend([h['path'], h['guide']] + h['related'] + h['includes'])
            paths.extend(e['path'] for e in h['examples'] if e['path'])
        for name in paths:
            self.assertFalse(Path(name).is_absolute())
            self.assertNotIn('..', Path(name).parts)
            self.assertNotIn('\\', name)
        with self.assertRaises(ValueError):
            encode({'source': 'C:/Users/example/private'})

    def test_sources_and_navigation(self):
        self.assertEqual(1, self.data['schema'])
        self.assertEqual(REVISION, self.data['revision'])
        self.assertEqual('downloads/slyforge-sdk', self.data['root'])
        self.assertEqual('tools/SlyForgeSDK/guest/include', self.data['includeRoot'])
        root = SDK.resolve().parent.parent / self.data['includeRoot']
        actual = {f.relative_to(root).as_posix() for f in root.rglob('*') if f.is_file()}
        self.assertEqual(actual, self.headers.keys())
        groups = {g['id'] for g in self.data['groups']}
        self.assertEqual(len(groups), 7)
        for group in self.data['groups']:
            self.bilingual(group['title'])
            self.bilingual(group['summary'])
        for name, h in self.headers.items():
            with self.subTest(path=name):
                self.assertEqual(read(root / name), h['source'])
                self.assertTrue(h['symbols'])
                self.assertTrue(h['examples'])
                self.assertIn(h['group'], groups)
                self.assertTrue((SDK / h['guide']).is_file())
                self.assertTrue(h['related'])
                self.assertFalse((set(h['related']) | set(h['includes'])) - actual)
                for key in ('title', 'summary', 'usage'):
                    self.bilingual(h[key])
                if 'limits' in h:
                    self.bilingual(h['limits'])
                if h['kind'] == 'public':
                    self.assertEqual(h['include'], f'#include <{name}>')
                elif h['kind'] == 'detail':
                    self.assertNotIn('/detail/', h['include'])
                    self.assertTrue(all(s['access'] == 'internal' for s in h['symbols']))
                else:
                    self.assertFalse(h['include'])

    def test_sample_mirror(self):
        root = SDK.resolve().parent.parent / self.data['includeRoot']
        mirror = SDK / 'samples/sdk/include'
        copies = {p.relative_to(mirror).as_posix() for p in mirror.rglob('*') if p.is_file()}
        self.assertEqual(set(self.headers) - VOYAGE, copies)
        for name in copies:
            with self.subTest(path=name):
                self.assertEqual(read(mirror / name), self.headers[name]['source'])
        with patch('export_sdk.read', side_effect=lambda p: read(p) + (' ' if p == mirror / 'sly/sdk.h' else '')):
            with self.assertRaisesRegex(ValueError, 'sources disagree.*sly/sdk.h'):
                check_mirror(SDK, root, set(self.headers))
        with self.assertRaisesRegex(ValueError, 'missing from the Guest Kit.*sly/sdk.h'):
            check_mirror(SDK, root, set(self.headers) - {'sly/sdk.h'})

    def test_voyage_overloads_and_limits(self):
        expected = {
            'sly/atlas.h': ('world', 135, 10, 10),
            'sly/plot.h': ('ui', 25, 9, 1),
            'sly/ship.h': ('world', 55, 9, 9),
        }
        for name, (group, count, callable_count, guarded) in expected.items():
            h = self.headers[name]
            with self.subTest(path=name):
                self.assertEqual(group, h['group'])
                self.assertEqual('public', h['kind'])
                self.assertEqual(['sly/commands.h'], h['includes'])
                self.assertFalse(h['api'])
                self.assertEqual(count, len(h['symbols']))
                calls = [s for s in h['symbols'] if s['kind'] in ('method', 'function')]
                self.assertEqual(callable_count, len(calls))
                self.assertEqual(guarded, sum(s['condition'] == '__wasm32__' for s in calls))
                for item in [h['limits'], *(s['note'] for s in calls)]:
                    self.bilingual(item)
                    self.assertEqual(numbers(item['en'], False), numbers(item['nl'], True))
                    grants = r'\b[a-z]+\.(?:read|write|draw)\b'
                    self.assertEqual(set(re.findall(grants, item['en'])), set(re.findall(grants, item['nl'])))
        atlas = self.headers['sly/atlas.h']['symbols']
        overloads = [s for s in atlas if s['qualified'] == 'sly::atlas::mount']
        self.assertEqual({'Map', 'Patrol', 'HarbourModels', 'HarbourSurfaces', 'LinkedHarbour', 'Harbour'},
                         {re.search(r'mount\(const (\w+)&', s['signature'])[1] for s in overloads})
        for locale in ('en', 'nl'):
            self.assertEqual(6, len({s['note'][locale] for s in overloads}))
        point = next(s for s in atlas if s['qualified'] == 'sly::atlas::Patrol::points')
        self.assertEqual('struct Point { int x,y; } points[MaxWaypoints]', point['signature'])
        self.assertEqual({'x', 'y'}, {s['name'] for s in atlas
                                     if s['qualified'].startswith('sly::atlas::Patrol::Point::')})

    def test_voyage_example_references(self):
        # Check names and arity against the actual declarations in the kit.
        # This is intentionally a text check, without invoking a compiler.
        index = {}
        for h in self.headers.values():
            for symbol in h['symbols']:
                index.setdefault(symbol['qualified'], []).append(symbol)
        calls = set()
        for name in VOYAGE:
            for example in self.headers[name]['examples']:
                code = example['code']
                self.assertTrue(code.startswith('#include <' + name + '>'))
                self.assertEqual('fragment', example['kind'])
                for key in re.findall(r'\b(?:sly::[\w:]+|SLY_\w+)\b', code):
                    self.assertTrue(key in index, f'{name} example references unknown symbol {key}')
                for key, args in re.findall(r'\b(sly::[\w:]+|plot\.\w+)\(([^()]*)\)', code):
                    key = key.replace('plot.', 'sly::atlas::Plot::')
                    self.assertTrue(key in index, f'{name} example calls unknown helper {key}')
                    calls.add(key)
                    sizes = set()
                    for target in index[key]:
                        self.assertIn(target['kind'], ('function', 'method'))
                        slots = parameters(target['signature'])
                        sizes.add(slots.count(',') + 1 if slots else 0)
                    self.assertIn(args.count(',') + 1 if args else 0, sizes, key)
                if 'state.' in code:
                    scope = 'sly::ship::State::' if name == 'sly/ship.h' else 'sly::atlas::State::'
                    for field in re.findall(r'\bstate\.(\w+)', code):
                        self.assertTrue(scope + field in index, f'{name} example references unknown field {field}')
        self.assertEqual({'sly::atlas::mount', 'sly::command::getResult', 'sly::atlas::inspect',
                          'sly::ship::inspect', 'sly::ship::dock', 'sly::atlas::Plot::line',
                          'sly::atlas::Plot::circle', 'sly::atlas::Plot::submit'}, calls)

    def test_source_spans(self):
        ids = set()
        for h in self.headers.values():
            lines = h['source'].splitlines()
            for s in h['symbols']:
                identity = (h['path'], s['qualified'], s['line'])
                with self.subTest(symbol=identity):
                    self.assertNotIn(identity, ids)
                    ids.add(identity)
                    self.assertTrue(1 <= s['line'] <= s['endLine'] <= len(lines))
                    actual = ' '.join(' '.join(lines[s['line']-1:s['endLine']]).split())
                    self.assertIn(s['signature'], actual)
                    self.assertRegex(s['signature'], rf'\b{re.escape(s["name"])}\b')
                    self.assertIn(s['access'], ('public', 'private', 'internal'))
                    if s['access'] != 'public':
                        self.assertEqual([], s['api'])
                    if s['api']:
                        self.assertNotIn('note', s)

    def test_independent_declaration_scan(self):
        # A second scanner, independent of tokenization and recursion. Count
        # named declarations in this kit, excluding function-local structs.
        cpp = (r'(?m)^[ \t]*(?:template<[^>]+>\s*)?(?:(?:inline|static|constexpr|LOCAL_FALLBACK)\s+)*'
               r'(?:(?:bool|void\*?|int|unsigned|float|char|Watch|Model&|Readout&|GarageResult|Key)\s+'
               r'([A-Za-z_]\w*)|(Document|Catalog))\s*\(')
        for name, h in self.headers.items():
            src = h['source']
            declared = h['symbols']
            with self.subTest(path=name):
                if h['kind'] == 'rust':
                    calls = Counter(re.findall(r'\bfn (\w+)', src))
                else:
                    calls = Counter(a or b for a,b in re.findall(cpp, src))
                    types = Counter(re.findall(r'\bstruct\s+(\w+)\s*\{', src))
                    types.update(re.findall(r'typedef struct \{[^}]+\} (\w+);', src))
                    if name == 'sly/commands.h':
                        types.subtract(['Request', 'Buffer'])
                    if name == 'sly/actor.h':
                        types.subtract(['Request'])
                    self.assertEqual(+types, Counter(s['name'] for s in declared if s['kind'] == 'struct'))
                    for kind, pattern in [('macro', r'(?m)^#define (\w+)'),
                                          ('enum', r'\benum\s+(?:class\s+)?(\w+)\s*[{:]+')]:
                        self.assertEqual(Counter(re.findall(pattern, src)),
                                         Counter(s['name'] for s in declared if s['kind'] == kind))
                self.assertEqual(calls, Counter(s['name'] for s in declared
                                                if s['kind'] in ('method', 'constructor', 'function')))

    def test_catalog_matches_without_rewriting(self):
        published = json.loads(read(SDK / 'guide/API-CATALOG.json'))
        self.assertEqual(len(published), len(self.api))
        for record in published:
            entry = self.api[record['name']]
            self.assertEqual(record, {k: entry[k] for k in record})
            for field in ('description', 'limit', 'abi', 'permission', 'example', 'proof',
                          'status', 'source', 'signature', 'descriptionNl', 'limitNl'):
                self.assertTrue(entry[field].strip())
            self.assertNotIn(';', entry['descriptionNl'] + entry['limitNl'])

    def test_numeric_limits_and_identifiers(self):
        pattern = (r'\b(?:SLY[_A-Z]+|[a-z]+::\w+|dev-\w+|[a-z]{2,}\.[a-z]+|'
                   r'(?:input|camera|assets|world|entity|events|save|audio|animation|mesh|'
                   r'vehicle|hud|ui|player|equipment)\.\w+)\b')
        for entry in self.api.values():
            en, nl = entry['limit'], entry['limitNl']
            with self.subTest(api=entry['name']):
                self.assertEqual(numbers(en, False), numbers(nl, True))
                self.assertEqual(set(re.findall(pattern, en)), set(re.findall(pattern, nl)))

    def test_catalog_targets_actual_source_signatures(self):
        for key, entry in self.api.items():
            if entry['type'] in ('cli', 'ipc'):
                self.assertFalse(entry['header'] or entry['lines'])
                continue
            with self.subTest(key=key):
                self.assertEqual('guest/include/' + entry['header'], entry['source'])
                header = self.headers[entry['header']]
                self.assertIn(key, header['api'])
                linked = [s for s in header['symbols'] if key in s['api']]
                self.assertTrue(linked)
                self.assertEqual(entry['lines'], [s['line'] for s in linked])
                for s in linked:
                    self.assertIn(s['name'] + '(', entry['signature'])
                    self.assertEqual(s['access'], 'public')
                    if len(linked) == 1:
                        expected = parameters(entry['signature'])
                        if key in ('StyleResult::polygon', 'GarageResult::polygon'):
                            # Catalog shows IconPoint while the source template accepts Points.
                            expected = expected.replace('IconPoint...', 'Points...')
                        self.assertEqual(expected, parameters(s['signature']))
        self.assertEqual(len(self.api['behavior::readFrame']['lines']), 3)
        self.assertEqual(len(self.api['behavior::submitFrame']['lines']), 11)
        for key in ('focus', 'setText', 'setValue'):
            self.assertNotEqual(self.api['ui.' + key]['lines'], self.api['ui::' + key]['lines'])
        self.assertNotEqual(self.api['camera.acquire']['header'], self.api['camera::acquire']['header'])

    def test_source_only_notes(self):
        count = 0
        for h in self.headers.values():
            for s in h['symbols']:
                if (s['kind'] in ('function', 'method', 'constructor')
                        and s['access'] == 'public' and not s['api']):
                    self.bilingual(s['note'])
                    count += 1
                else:
                    self.assertNotIn('note', s)
        self.assertEqual(66, count)

    def test_verbatim_examples(self):
        kinds = Counter()
        for h in self.headers.values():
            for e in h['examples']:
                self.bilingual(e['title'])
                self.assertTrue(e['code'])
                kinds.update([e['kind']])
                if e['kind'] == 'fragment':
                    self.assertEqual(('', 0, 0), (e['path'], e['line'], e['endLine']))
                else:
                    self.assertTrue(e['line'] > 0)
                    lines = read(SDK / e['path']).splitlines()
                    self.assertEqual(e['code'], '\n'.join(lines[e['line']-1:e['endLine']]))
        self.assertEqual(dict(sample=18, guide=22, fragment=9), kinds)

    def test_preprocessor_and_visibility(self):
        sdk = self.headers['sly/sdk.h']['symbols']
        self.assertEqual({'__cplusplus', '!__cplusplus'},
                         {s['condition'] for s in sdk if s['name'] == 'SLY_EVENT'})
        canvas = self.headers['sly/ui.h']['symbols']
        self.assertEqual('private', next(s['access'] for s in canvas if s['name'] == 'write'))
        self.assertEqual(6, len(self.headers['sly/detail/garage_icons.h']['symbols']))
        self.assertEqual('camera::release', next(s['qualified'] for s in self.headers['sly/sdk.rs']['symbols']
                                                if s['name'] == 'release'))

    def test_fail_closed_on_drift(self):
        with self.assertRaises(ValueError):
            build(SDK, 'not-a-revision')
        with self.assertRaises(ValueError):
            symbols('sly/broken.h', 'namespace a { struct B { int c; };')
        with patch('export_sdk.HEADERS', {}), self.assertRaisesRegex(ValueError, 'Shipped include files'):
            build(SDK, REVISION)
        with patch('export_sdk.DESCRIPTIONS', {}), self.assertRaisesRegex(ValueError, 'Dutch descriptions'):
            build(SDK, REVISION)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('sdk', type=Path, help='Input directory downloads/slyforge-sdk')
    parser.add_argument('--revision', default=REVISION)
    parser.add_argument('--reference', type=Path, help='Compare the generated JSON to an on-disk copy')
    args = parser.parse_args()
    SDK, REVISION, REFERENCE = args.sdk, args.revision, args.reference
    unittest.main(argv=['test_export_sdk.py'], verbosity=2)
