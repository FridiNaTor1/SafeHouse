#!/usr/bin/env python3
"""The Wii U package: a zip that is unpacked onto the SD card of a Wii U with Aroma.

  wiiu/package.py --wuhb wiiu/out/sly2.wuhb --compiler glslcompiler.rpl --version 0.6.532 --output dist/SafeHouse-WiiU-Sly2.zip

--compiler: CafeGLSL's glslcompiler.rpl (https://github.com/Exzap/CafeGLSL/releases), which the program loads from the
card. The game's files are not in it: the player copies them from an installation (the README in the zip says how).
"""
import argparse
import pathlib
import zipfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
README = '''Sly 2: Band of Thieves for the Wii U, from SafeHouse {version}
https://github.com/FridiNaTor1/SafeHouse

You need a Wii U with Aroma (https://aroma.foryour.cafe) and your own disc of Sly 2. The game is not included.

1. Unpack this zip onto the SD card, so that its "wiiu" folder joins the one that is there.
2. Install Sly 2 from your disc image with SafeHouse on a computer.
3. Copy everything in that installation's folder (SafeHouse's "installations/sly2") into "wiiu/sly2/data" on the SD card.
   It takes about 4 GB.
4. Start "Sly 2" from the Wii U Menu.

Saves and settings are in "wiiu/sly2/user", the log is "wiiu/sly2/log.txt". Please send it with a report if something goes wrong:
https://github.com/FridiNaTor1/SafeHouse/issues

The Wii U version is by Bachel0r. It was played with the European disc, version 2.01; please report how others do.
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--wuhb', type=pathlib.Path, required=True)
    parser.add_argument('--compiler', type=pathlib.Path, required=True)
    parser.add_argument('--version', required=True)
    parser.add_argument('--output', type=pathlib.Path, required=True)
    args = parser.parse_args()
    wuhb, compiler = args.wuhb.read_bytes(), args.compiler.read_bytes()
    if wuhb[:4] != b'WUHB':
        raise SystemExit(f'{args.wuhb} is not a .wuhb')
    if compiler[:4] != b'\x7fELF' or compiler[7:9] != b'\xca\xfe':
        raise SystemExit(f'{args.compiler} is not a Wii U library (.rpl)')
    licenses = [ROOT / 'licenses' / name for name in (
        'cafeglsl.txt', 'glad.txt', 'glm.txt', 'lz4.txt', 'miniz.txt', 'nlohmann-json.txt',
        'sdl-gamecontrollerdb', 'kenney-input-prompts', 'ffmpeg/COPYING.LGPLv2.1', 'ffmpeg/BUILD-CONFIGURATION-WIIU.txt')]
    licenses.append(ROOT / 'platform/wiiu/gx2/LICENSE.gx2gl')
    files = {
        'wiiu/apps/sly2.wuhb': wuhb,
        'wiiu/libs/glslcompiler.rpl': compiler,
        'wiiu/sly2/README.txt': README.format(version=args.version).replace('\n', '\r\n').encode(),
        'wiiu/sly2/licenses/THIRD_PARTY_NOTICES.md': (ROOT / 'THIRD_PARTY_NOTICES.md').read_bytes(),
    }
    files['wiiu/sly2/licenses/libchdr.txt'] = (ROOT / 'Libraries/libchdr/LICENSE.txt').read_bytes()
    for item in licenses:
        for path in [item] if item.is_file() else sorted(p for p in item.rglob('*') if p.is_file()):
            base = ROOT / 'licenses'
            name = path.relative_to(base).as_posix() if path.is_relative_to(base) else path.name
            files['wiiu/sly2/licenses/' + name] = path.read_bytes()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(args.output, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for name, data in files.items():
            info = zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            archive.writestr(info, data)
    print(f'{args.output}: {len(files)} files, {args.output.stat().st_size >> 10} kB')


if __name__ == '__main__':
    main()
