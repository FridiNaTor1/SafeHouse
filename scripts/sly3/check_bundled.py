"""Exercise the sample compiled into the launcher with a fresh, disposable mod library."""
from pathlib import Path
import subprocess
import sys
import tempfile

from embed_jetpack import universal
from test_jetpack_classic import verify_package


def check(executable: Path):
    samples = Path(__file__).resolve().parents[2] / "downloads/slyforge-sdk/samples/astra-jetpack-pro"
    with tempfile.TemporaryDirectory(prefix="sly3-library-") as directory:
        root = Path(directory)
        guest = root / "guest.sly3mod"
        guest.write_bytes(universal(samples))
        classic = root / "classic.sly3mod"
        verify_package(guest, classic)
        subprocess.run([executable, root / "profile", classic, guest], cwd=root, check=True)


if __name__ == "__main__":
    check(Path(sys.argv[1]).resolve(strict=True))
