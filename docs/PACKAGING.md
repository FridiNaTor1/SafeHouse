# Packaging and code signing

The release packages are built by `.github/workflows/build.yml` (see the comment at its top) with
`scripts/package.py`. This page covers how the Windows packages are signed.

## Windows setup screens

SafeHouse and SlyForge Studio share the Dutch and English setup screens in [scripts/windows/wizard](../scripts/windows/wizard). The title, version, destination and options are native Windows controls. The skyline is a static background. Keyboard navigation, the folder picker, available disk space and the file log use NSIS. Selecting **Open after installation** only affects an interactive installation. Silent updates leave both applications closed.

The build uses NSIS 3 and a Windows resource compiler. Use a Visual Studio Developer Prompt with the Windows SDK, or MinGW windres and a matching linker. The build reads the dialog resources from a temporary, resource-only library. Users do not install this library. SafeHouse falls back to the standard NSIS layout when a resource compiler is unavailable. Studio release builds require the layout tools.

### Studio release packaging

Start with the reviewed self-contained Windows publish tree, a ZIP whose only top-level folder is `Toolchain`, and the reviewed JSON inventory. The inventory maps every relative file path, using forward slashes, to its SHA-256 digest. Include the individual compiler files in the inventory. Keep local settings, private keys, debugging artifacts and previous uninstallers outside it.

```powershell
python scripts/windows/package_studio.py --stage .\publish --inventory .\payload-sha256.json --toolchain-zip .\toolchain.zip --version 1.0.0 --output .\dist\studio
python -m unittest discover -s scripts/windows -p "test_*.py"
```

The packager verifies the published files and compiler archive against the inventory, creates the install and removal lists and writes an unsigned installer. Sign and verify the final installer before publishing its SHA-256 value. The release installer uses [studio.nsi](../scripts/windows/studio.nsi). The earlier desktop project in this repository has a separate build process.

For an isolated test, pass `/S /PORTABLE /D=<absolute empty folder>` with the directory argument last. Check the editor, runtime support flags, sample project and compiler. Change a sample and create a separate project before running the test copy's uninstaller. Both files should survive. A normal installation should appear once in Windows Apps and use its registered location on updates. Check both languages, the optional desktop link, free-space text, progress and uninstall confirmation on a scaled display.

## Windows code signing

For the December 2026 Windows release of this fork, see the [Mr-Shakos installer checks](../downloads/slyforge-sdk/Windows-signatures.md). The two setup files were signed separately from the programs they install. The workflow below describes the automated build options.

The Windows packages (`SafeHouse-Launcher-Windows-<arch>-Setup.exe` and `-Portable.zip`, x86_64 and arm64) can
use SignPath or a PKCS#12 certificate in CI. On a Windows build machine you can also use a signing key in the current user's certificate store. The build remains unsigned when no signing method is selected.

### 1. SignPath (preferred when configured)

[SignPath](https://signpath.io) signs on its own service: the certificate never leaves SignPath, and every signing
request of a release is approved by hand in SignPath. CI uses SignPath's official GitHub Action,
`signpath/github-action-submit-signing-request` (pinned by commit, v3.0).

Repository settings (Settings > Secrets and variables > Actions):

| Kind | Name | Value |
|---|---|---|
| Secret | `SIGNPATH_API_TOKEN` | API token of a SignPath CI user that may submit to the project |
| Variable | `SIGNPATH_ORGANIZATION_ID` | the organization ID (SignPath: Organization > Settings) |
| Variable | `SIGNPATH_PROJECT_SLUG` | the project's slug, for example `SafeHouse` |
| Variable | `SIGNPATH_SIGNING_POLICY_SLUG` | `release-signing` (or `test-signing` while trying it out) |
| Variable (optional) | `SIGNPATH_ARTIFACT_CONFIGURATION_SLUG` | the artifact configuration below, when it is not the project's default |
| Variable (optional) | `SIGNPATH_WAIT_SECONDS` | how long each request waits for its approval (default 3600) |

SignPath is used only for releases (pushes to `main` of FridiNaTor1/SafeHouse), and only when the secret and the
three required variables are all set; pull requests and forks build as before. When SignPath is configured, the
certificate secrets below are ignored.

What a release does then:

1. The `windows` job (per architecture) builds and stops after the package folder
   (`scripts/package.py --windows-stage only`), and uploads it with its CMake cache (`windows-<arch>-stage`).
2. The `windows-sign` job collects every `.exe` of both package folders and submits them as one signing request
   (artifact `windows-unsigned-programs`). After the approval, the signed programs replace the unsigned ones.
3. It makes the portable zips and the setups from the signed folders (`scripts/package.py --windows-stage reuse`)
   and submits both setups as a second signing request (artifact `windows-unsigned-setups`).
4. The signed setups and the zips become the `windows-<arch>-release` artifacts. `windows-smoke` tests them and the
   release publishes them, as it does unsigned packages.

So every release needs two approvals in SignPath (programs, then setups). Until both are approved the run waits
(at most `SIGNPATH_WAIT_SECONDS` per request), and later pushes to `main` queue behind it. If a request is denied
or times out, the release is not published; run the workflow again (or push again) to retry.

Not signed: the uninstaller inside the setup (NSIS writes it while it compiles the setup, so it cannot be sent to
SignPath on its own; the setup installs for the current user, no administrator prompt) and the libraries from other
projects (SDL2, FFmpeg, the OpenXR loader, the LLVM/MinGW runtime, XAudio2), which are not ours to sign.

#### SignPath project setup

Artifact configuration (both requests use it: their zips hold the programs one or two folders deep):

```xml
<?xml version="1.0" encoding="utf-8"?>
<artifact-configuration xmlns="http://signpath.io/artifact-configuration/v1">
  <parameters>
    <parameter name="version" />
  </parameters>
  <zip-file>
    <pe-file-set>
      <include path="**/*.exe" max-matches="unbounded" product-name="SafeHouse" product-version="${version}" />
      <for-each>
        <authenticode-sign />
      </for-each>
    </pe-file-set>
  </zip-file>
</artifact-configuration>
```

The workflow passes the release version (`x.y.z`) as the `version` parameter. The product name / version
restrictions check the file properties: the programs get them from `cmake/windows-version.rc.in`
(`cane_windows_resources` in `CMakeLists.txt`), the setup from `scripts/windows/setup.nsi`. Every program in the
package needs them, or the request is rejected (every program has them, `Sly3-Release.exe` included: its file
properties, the UTF-8 manifest and, since 2026-11-17, its window / shortcut icon).

Signing policy `release-signing`: approval required for every request, the GitHub trusted build system linked to the
FridiNaTor1/SafeHouse repository, and the source branch restricted to `main`. Try the whole flow first with a
`test-signing` policy (SignPath's test certificate): set `SIGNPATH_SIGNING_POLICY_SLUG` to `test-signing`, push,
approve, check the run, then switch the variable to `release-signing`.

### 2. A certificate of your own (PKCS#12)

Secrets `WINDOWS_SIGNING_CERT_BASE64` (the `.pfx` file, base64) and `WINDOWS_SIGNING_CERT_PASSWORD`. The `windows`
job decodes the certificate and `scripts/windows/sign.py` signs with osslsigncode while packaging: every program
of the package, the uninstaller (`!uninstfinalize`) and the setup (`!finalize`). The same works locally:

```sh
SAFEHOUSE_WINDOWS_SIGN_PFX=/path/to/cert.pfx SAFEHOUSE_WINDOWS_SIGN_PASSWORD=... \
  python3 scripts/package.py --build build/windows-cross --output dist --windows
```

### 3. Local Windows certificate store

With the Windows SDK on PATH, select a code-signing certificate in the current user's Personal store. Set only one key source per build. The Windows thumbprint selects the key by its SHA-1 identifier. SignTool uses SHA-256 for the file and RFC 3161 timestamp. The private key stays in the Windows key store.

Run this example in a dedicated PowerShell session on a fresh copy of the installer. Signing changes the file, so prepare the public checksums afterwards.

```powershell
Get-ChildItem Cert:\CurrentUser\My -CodeSigningCert | Select-Object Subject, Thumbprint, NotAfter
$env:SAFEHOUSE_WINDOWS_SIGN_THUMBPRINT = Read-Host 'Certificate thumbprint'
if ($env:SAFEHOUSE_WINDOWS_SIGN_THUMBPRINT -notmatch '^[0-9A-Fa-f]{40}$') { throw 'Check the certificate thumbprint.' }
$env:SAFEHOUSE_WINDOWS_SIGN_NAME = 'SafeHouse Setup'
python scripts/windows/sign.py .\SafeHouse-Launcher-Windows-x86_64-Setup.exe
if ($LASTEXITCODE) { throw 'Signing failed.' }
```

For a full package build, omit the optional description override and set the thumbprint before invoking `scripts/package.py`. The packaging hooks sign the Windows programs and NSIS setup and uninstaller. A self-signed certificate identifies a particular key. Windows requires a trusted issuer to verify the publisher on other machines.

## scripts/package.py, Windows options

- `--windows-package both|portable|setup`: which packages to make (default both).
- `--windows-stage full|only|reuse`: `full` (default) installs the build into the package folder and packs it;
  `only` stops after the package folder; `reuse` packs an existing package folder (for example after its programs
  were signed elsewhere) without installing again. `--build` must still point at a folder with the build's
  `CMakeCache.txt` (the setup's version).

## Sly 3 on every platform

Sly 3 (`Sly3-Release`) is built and packaged wherever Sly 2 is (`CANE_BUILD_SLY3`, on by default everywhere):

| Platform | How Sly 3 is packaged | Built by |
| --- | --- | --- |
| Linux x86_64 / aarch64 | `bin/Sly3-Release` in the AppImage and the tar.gz | build.yml (`scripts/package.py`) |
| Windows x64 / ARM64 | `bin/Sly3-Release.exe` in the zip and the setup (file properties, icon) | build.yml (LLVM/MinGW cross build) |
| macOS | `Contents/MacOS/Sly3-Release` in SafeHouse.app (OpenGL calls on Metal, `platform/metal`) | macos.yml |
| Android (phones, Meta Quest) | `libSly3-Release.so` in the same APK; `FlatGameActivity` (a flat window, also a 2D panel on the Quest: no VR mode yet) | build.yml (`scripts/android/build-package.py`) |
| iOS / iPadOS | `Sly3Release.framework` and its tools copy `Sly3Tools.framework` in SafeHouse.app (Metal) | ios.yml (`scripts/ios/package.py`) |
| Switch / Switch 2 | linked into SafeHouse.nro / SafeHouse-NX2.nro (`cane_game_sly3`, `cmake/Switch.cmake`) | build.yml |

The launcher verifies the user's USA (`SCUS-97464`), Europe v1.00 (`SCES-53409`) or Korea (`SCKA-20063`) retail disc. On Windows the
extractor installs indexed game files, and the launcher runs `Sly3-Release --convert-worlds` to unpack the moddable
world parts. Once installed, the game reads the extracted files directly. The Switch installation keeps a local
disc image, split when required for FAT32. On Windows and Linux, builds with `glslang` (or `glslangValidator`) and
Python 3 include Vulkan and fall back to OpenGL. SafeHouse also supports OpenGL ES on Android, Metal on Apple and
deko3d on Switch.

