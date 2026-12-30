"""Compile the offline Windows setup from an already installed CMake payload."""
from pathlib import Path
import os
import re
import shutil
import subprocess
import sys


def nsis_string(value):
    value = str(value)
    if '\n' in value or '\r' in value:
        raise ValueError('Newline in installer path')
    return value.replace('$', '$$').replace('"', '$\\"')


def wizard_defines(source, generated):
    """Compile the resource-only dialog templates consumed by ChangeUI at build time.

    studio.nsi needs them; SafeHouse's own setup uses them only with SAFEHOUSE_SETUP_WIZARD=1 (docs/PACKAGING.md), so
    that the release setup does not depend on which tools the build machine happens to have.
    """
    templates = source / 'scripts/windows/wizard'
    # MSVC Developer Prompt or a native/cross MinGW toolchain. The template is
    # read at compile time only. No DLL is distributed with the application.
    rc, link = shutil.which('rc.exe'), shutil.which('link.exe')
    windres = (shutil.which('i686-w64-mingw32-windres') or
               shutil.which('x86_64-w64-mingw32-windres') or shutil.which('windres'))
    linker = shutil.which('ld.lld')
    resource = templates / 'wizard.rc'
    output = generated / 'wizard-layout.dll'
    if not resource.is_file():
        return {}
    if os.name == 'nt' and rc and link and os.environ.get('VCToolsInstallDir'):
        obj = generated / 'wizard.res'
        commands = ([rc, '/nologo', '/fo', str(obj), str(resource)],
                    [link, '/nologo', '/dll', '/noentry', '/machine:x86', '/out:' + str(output), str(obj)])
    elif windres:
        obj = generated / 'wizard.o'
        triple = Path(windres).stem.split('windres')[0]
        gnu = shutil.which(triple + 'ld')
        if linker and (triple.startswith('i686') or os.name == 'nt' or not gnu):
            machine = 'x86' if triple.startswith('i686') else 'x64'
            build = [linker, '-flavor', 'link', '/dll', '/noentry', '/machine:' + machine,
                     '/out:' + str(output), str(obj)]
        elif gnu:
            build = [gnu, '-shared', '-e', '0', '-o', str(output), str(obj)]
        else:
            return {}
        commands = ([windres, '-i', str(resource), '-o', str(obj), '-O', 'coff'], build)
    else:
        return {}
    for command in commands:
        subprocess.run(command, check=True)
    return dict(WIZARD_LAYOUT=nsis_string(output), WIZARD_ART=nsis_string(templates / 'harbor.bmp'))


def build_setup(source, payload, build, output, compiler=None, arch='x86_64'):
    compiler = str(compiler) if compiler else shutil.which('makensis')
    if not compiler and os.name == 'nt':
        for env in ('ProgramFiles(x86)', 'ProgramFiles'):
            candidate = Path(os.environ.get(env, '')) / 'NSIS/makensis.exe'
            if candidate.is_file():
                compiler = str(candidate)
                break
    if not compiler:
        raise RuntimeError('NSIS is required to create Windows setup. Install NSIS 3 '
                           '(Windows: choco install nsis; Ubuntu: apt install nsis), '
                           'or pass --makensis /path/to/makensis. '
                           'Use --windows-package portable to create only the ZIP.')
    cache = (build / 'CMakeCache.txt').read_text(encoding='utf-8')
    # The release version CI embeds (SAFEHOUSE_VERSION, also shown in Apps & features and kept current by the
    # launcher's updater); without it the CMake project version.
    version = (re.search(r'^SAFEHOUSE_VERSION:STRING=(\d+\.\d+\.\d+)$', cache, re.M)
               or re.search(r'^CMAKE_PROJECT_VERSION:STATIC=(\d+\.\d+\.\d+)$', cache, re.M))
    if not version:
        raise RuntimeError('Missing three-part version (CMake project ProjectCane) in CMake cache')
    generated = build / 'windows-installer'
    generated.mkdir(parents=True, exist_ok=True)
    files = sorted(p for p in payload.rglob('*') if p.is_file())
    install, uninstall, checks = ['ClearErrors'], [], []
    directories = set()
    for n, file in enumerate(files):
        rel = file.relative_to(payload)
        relative = nsis_string(str(rel).replace('/', '\\'))
        parent = nsis_string(str(rel.parent).replace('/', '\\'))
        install += [f'SetOutPath "$INSTDIR\\{parent}"',
                    f'File "{nsis_string(file)}"', 'IfErrors install_failed']
        uninstall.append(f'Delete "$INSTDIR\\{relative}"')
        directories.update(p for p in rel.parents if str(p) != '.')
        if file.suffix.lower() in ('.exe', '.dll'):
            checks += [f'IfFileExists "$INSTDIR\\{relative}" 0 unlocked_{n}',
                       'ClearErrors', f'FileOpen $0 "$INSTDIR\\{relative}" a',
                       'IfErrors files_locked', 'FileClose $0', f'unlocked_{n}:']
    checks += ['Goto files_unlocked', 'files_locked:',
               'MessageBox MB_OK|MB_ICONSTOP "Close SafeHouse and the game before updating or uninstalling the launcher." /SD IDOK',
               'SetErrorLevel 2', 'Quit', 'files_unlocked:']
    uninstall.extend(f'RMDir "$INSTDIR\\{nsis_string(str(p).replace(chr(47), chr(92)))}"'
                     for p in sorted(directories, key=lambda p: (-len(p.parts), str(p))))
    defines = {}
    for key, lines in [('PAYLOAD_FILES', install), ('UNINSTALL_FILES', uninstall),
                       ('CHECK_LOCKS', checks)]:
        path = generated / (key.lower() + '.nsh')
        path.write_text('\n'.join(lines) + '\n', encoding='utf-8')
        defines[key] = nsis_string(path)
    if os.environ.get('SAFEHOUSE_SETUP_WIZARD') == '1':
        wizard = wizard_defines(source, generated)
        if not wizard:
            raise RuntimeError('SAFEHOUSE_SETUP_WIZARD=1 needs a Windows resource compiler (windres or rc.exe)')
        defines.update(wizard)
    target = output / f'SafeHouse-Launcher-Windows-{arch}-Setup.exe'
    temporary = target.with_suffix('.exe.building')
    temporary.unlink(missing_ok=True)
    defines.update(VERSION=version[1], OUTPUT_EXE=nsis_string(temporary), ARCH=arch,
                   APP_ICON=nsis_string(source / 'launcher/assets/safehouse.ico'))
    # Authenticode for the uninstaller and the setup (scripts/windows/sign.py) when a certificate is configured
    if os.environ.get('SAFEHOUSE_WINDOWS_SIGN_PFX') or os.environ.get('SAFEHOUSE_WINDOWS_SIGN_THUMBPRINT'):
        sign = source / 'scripts/windows/sign.py'
        if any(c in str(p) for p in (sys.executable, sign) for c in '"$\'\n'):
            raise RuntimeError('The Python or sign.py path cannot be passed to NSIS: ' + sys.executable)
        defines['SIGN_COMMAND'] = f'"{sys.executable}" "{sign}"'
    prefix = '/' if os.name == 'nt' else '-'
    env = dict(os.environ)
    # A relocated NSIS (for example an extracted Debian package: <root>/bin/makensis, <root>/share/nsis) needs NSISDIR.
    bundled = Path(compiler).resolve().parent.parent / 'share/nsis'
    if 'NSISDIR' not in env and (bundled / 'Stubs').is_dir():
        env['NSISDIR'] = str(bundled)
    subprocess.run([compiler, prefix + 'V2', prefix + 'INPUTCHARSET', 'UTF8',
                    *[prefix + 'D' + key + '=' + value for key, value in defines.items()],
                    str(source / 'scripts/windows/setup.nsi')], check=True, env=env)
    temporary.replace(target)
    return target
