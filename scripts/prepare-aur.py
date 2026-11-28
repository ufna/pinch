#!/usr/bin/env python3
"""Prepare AUR recipes for a published Pinch release on Arch Linux."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shlex
import shutil
import subprocess
from tempfile import TemporaryDirectory

from arch_recipe import source_recipe


ROOT = Path(__file__).resolve().parents[1]
REPO = "ufna/pinch"
PACKAGES = ("pinch", "pinch-bin", "pinch-git")


def output(*command, cwd=None):
    return subprocess.check_output(command, cwd=cwd, text=True)


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def release_recipes(tag, work):
    version = tag[1:]
    release = json.loads(output("gh", "api", f"repos/{REPO}/releases/tags/{tag}"))
    require(release["tag_name"] == tag and not release["draft"] and not release["prerelease"],
            f"{tag} must be a published stable release")
    pattern = re.compile(rf"pinch-{re.escape(version)}-([0-9]+)-x86_64\.pkg\.tar\.zst")
    assets = {asset["name"]: asset for asset in release["assets"]}
    binaries = [name for name in assets if pattern.fullmatch(name)]
    require(len(binaries) == 1 and "SHA256SUMS" in assets,
            f"{tag} must have one Arch x86_64 package and SHA256SUMS")
    name = binaries[0]
    pkgrel = pattern.fullmatch(name)[1]
    source_archive = f"pinch-{version}.tar.gz"
    download = ["gh", "release", "download", tag, "--repo", REPO, "--dir", str(work),
                "--pattern", name, "--pattern", "SHA256SUMS"]
    if source_archive in assets:
        download += ["--pattern", source_archive]
    subprocess.run(download, check=True)
    checksums = (work / "SHA256SUMS").read_text().splitlines()

    def verified_digest(asset):
        with (work / asset).open("rb") as stream:
            digest = hashlib.file_digest(stream, "sha256").hexdigest()
        listed = [match[1] for line in checksums
                  if (match := re.fullmatch(rf"([a-f0-9]{{64}}) [ *]{re.escape(asset)}", line))]
        require(listed == [digest] and assets[asset]["digest"] == f"sha256:{digest}",
                f"SHA256SUMS or the GitHub asset digest does not match {asset}")
        return digest

    archive = work / name
    digest = verified_digest(name)
    fields = {}
    for line in output("bsdtar", "-xOf", str(archive), ".PKGINFO").splitlines():
        key, separator, value = line.partition(" = ")
        if separator:
            fields.setdefault(key, []).append(value)
    require(fields.get("pkgname") == ["pinch"]
            and fields.get("pkgver") == [f"{version}-{pkgrel}"]
            and fields.get("arch") == ["x86_64"], f"Unexpected metadata in {name}")
    dependencies = fields.get("depend", [])
    require(dependencies, f"No dependencies listed in {name}")
    template = (ROOT / "packaging/aur/PKGBUILD.bin.in").read_text()
    binary = (template.replace("@VERSION@", version).replace("@PKGREL@", pkgrel)
              .replace("@SHA256@", digest).replace("@DEPENDS@", shlex.join(dependencies)))
    if source_archive in assets:
        stable = source_recipe(version, "$url/releases/download/v$pkgver/pinch-$pkgver.tar.gz",
                               verified_digest(source_archive), conflicts=True)
    else:
        require(tag == "v0.1.0", f"{tag} must include {source_archive}")
        stable = (ROOT / "packaging/arch/PKGBUILD").read_text()
        stable = stable.replace("\nsource=", "\nconflicts=('pinch-bin' 'pinch-git')\nsource=", 1)
    stable = re.sub(r"^# Maintainer:.*$", "# Maintainer: Vladimir Alyamkin <ufna@ufna.dev>",
                    stable, count=1, flags=re.MULTILINE)
    return stable, binary


def prepare(tag, destination):
    with TemporaryDirectory(prefix="pinch-aur-") as temp:
        work = Path(temp)
        for package in PACKAGES:
            (work / package).mkdir()
        stable, binary = release_recipes(tag, work)
        (work / "pinch/PKGBUILD").write_text(stable)
        source_info = output("makepkg", "--printsrcinfo", cwd=work / "pinch")
        require(f"\tpkgver = {tag[1:]}\n" in source_info,
                f"Update packaging/arch/PKGBUILD to {tag[1:]} first")
        require(re.search(r"^\s*sha256sums = [a-f0-9]{64}$", source_info, re.MULTILINE),
                "The stable source recipe needs a pinned SHA-256")
        (work / "pinch-bin/PKGBUILD").write_text(binary)
        shutil.copyfile(ROOT / "packaging/aur/PKGBUILD.git", work / "pinch-git/PKGBUILD")

        for package in ("pinch", "pinch-bin"):
            subprocess.run(["makepkg", "--verifysource", "--nodeps"], cwd=work / package, check=True)
        subprocess.run(["makepkg", "--nobuild", "--nodeps"], cwd=work / "pinch-git", check=True)

        # Publish the recipes and their metadata only. Downloads stay in the temporary directory.
        destination.mkdir(parents=True)
        for package in PACKAGES:
            recipe_dir = work / package
            target = destination / package
            target.mkdir()
            shutil.copyfile(recipe_dir / "PKGBUILD", target / "PKGBUILD")
            (target / ".SRCINFO").write_text(output("makepkg", "--printsrcinfo", cwd=recipe_dir))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tag", help="published tag, for example v0.1.0")
    parser.add_argument("destination", type=Path, help="new directory for the generated recipes")
    args = parser.parse_args()
    if not re.fullmatch(r"v[0-9]+\.[0-9]+\.[0-9]+", args.tag):
        parser.error("tag must be vMAJOR.MINOR.PATCH")
    if args.destination.exists():
        parser.error("destination already exists")
    prepare(args.tag, args.destination)


if __name__ == "__main__":
    main()
