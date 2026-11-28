#!/usr/bin/env python3
"""Build Arch x86_64 release assets from the checked-out Git commit."""
import argparse
import hashlib
from pathlib import Path
import shutil
import subprocess
from tempfile import TemporaryDirectory

from arch_recipe import ROOT, project_version, source_recipe


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", type=Path, help="directory for the Arch package and source archive")
    args = parser.parse_args()
    destination = args.destination.resolve()
    version = project_version()
    with TemporaryDirectory(prefix="pinch-arch-") as tmp:
        work = Path(tmp)
        archive = work / f"pinch-{version}.tar.gz"
        subprocess.run(["git", "archive", "--format=tar.gz", f"--prefix=pinch-{version}/",
                        "-o", str(archive), "HEAD"], cwd=ROOT, check=True)
        with archive.open("rb") as stream:
            digest = hashlib.file_digest(stream, "sha256").hexdigest()
        (work / "PKGBUILD").write_text(source_recipe(version, archive.name, digest))
        subprocess.run(["dbus-run-session", "--", "makepkg", "--syncdeps", "--noconfirm"],
                       cwd=work, check=True)
        package = work / f"pinch-{version}-1-x86_64.pkg.tar.zst"
        destination.mkdir(parents=True, exist_ok=True)
        for asset in (archive, package):
            shutil.copyfile(asset, destination / asset.name)


if __name__ == "__main__":
    main()
