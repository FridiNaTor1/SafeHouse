"""Windows isolated test. Pass the game compiler, CMake build directory and scratch root.
Build only in scratch. Use the actual host, mixer, FAudio and SDL disk device.
No game data, controllers, installation or speaker output are needed.
"""
from pathlib import Path
import array
import os
import shutil
import subprocess
import sys
import tempfile

compiler, build, parent = (Path(arg).resolve(strict=True) for arg in sys.argv[1:])
runtime = Path(__file__).resolve().parents[1]
work = Path(tempfile.mkdtemp(prefix="story-", dir=parent))
print(work, flush=True)
env = dict(os.environ, SDL_AUDIODRIVER="disk", SDL_DISKAUDIOFILE="mix.raw",
           PATH=os.pathsep.join([str(build / "bin"), str(compiler.parent),
                str(compiler.parents[1] / "x86_64-w64-mingw32/bin"),
                str(runtime.parents[1] / "Libraries/ffmpeg/ffmpeg-master-latest-win64-lgpl-shared/bin"),
                os.environ["PATH"]]))

# Verify the real session interface before isolating the asset and animation fixtures.
subprocess.run([compiler, "-std=c++20", "-fsyntax-only", "-I", runtime.parents[1] / "Libraries/include",
                runtime / "story_api.cpp"], cwd=work, env=env, check=True)
shutil.copyfile(runtime / "story_api.cpp", work / "story_api.cpp")
shutil.copyfile(runtime / "tests/story_test.cpp", work / "test.cpp")
(work / "command_session.h").write_text(r"""
#pragma once
#include "story_api.h"
#include "command_rights.h"
namespace slyforge::commands {
struct Session {
    Host* host{};
    Context who{};
    unsigned base{}, rights{};
    struct {
        std::vector<uint8_t> bytes;
        const std::vector<uint8_t>* wave(uint64_t h) const { return h == 42 ? &bytes : nullptr; }
    } assets;
    struct {
        float at{-1.f};
        Status seek(const Session&, uint64_t handle, float t, bool drive) {
            if (handle != 71) return Status::Stale;
            at = drive ? t : -1.f;
            return Status::Ok;
        }
    } animation;
    storyApi::Store story;
};
}
""", encoding="ascii")
exe = work / "story-test.exe"
subprocess.run([compiler, "-std=c++20", "-Wall", "-Wextra", "-I", runtime, "test.cpp", "story_api.cpp",
                runtime / "host.cpp", build / "Sly3-Release/CMakeFiles/Sly3-Release.dir/audio.cpp.obj",
                build / "_deps/faudio-build/libFAudio.a", build / "_deps/sdl2-build/libSDL2.dll.a",
                build / "Sly3-Release/CMakeFiles/Sly3-Release.dir/controller_speaker.cpp.obj",
                build / "Sly3-Release/CMakeFiles/Sly3-Release.dir/controller_bt.cpp.obj",
                "-L", runtime.parents[1] / "Libraries/ffmpeg/ffmpeg-master-latest-win64-lgpl-shared/lib",
                "-lavcodec", "-lavutil", "-lcfgmgr32", "-lole32", "-lwinmm", "-o", exe], cwd=work, env=env, check=True)
subprocess.run([exe], cwd=work, env=env, check=True, timeout=30)
samples = array.array("f", (work / "mix.raw").read_bytes())
left, right = (max(map(abs, samples[i::2])) for i in range(2))
print(f"SDL disk output {len(samples)//2} stereo frames, peaks L={left:.4f}, R={right:.4f}")
assert right > 0.02 and left < right / 4, "Expected the right-panned loop on the game mix"
