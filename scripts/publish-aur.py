#!/usr/bin/env python3
"""Push prepared Pinch recipes to AUR. Run on Arch Linux for vercmp."""
import argparse
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
from tempfile import TemporaryDirectory
from urllib.parse import urlencode
from urllib.request import urlopen


PACKAGES = ("pinch", "pinch-bin", "pinch-git")
RECIPE_FILES = ("PKGBUILD", ".SRCINFO")
HOST = "aur@aur.archlinux.org"
HOSTS = Path(__file__).resolve().parents[1] / "packaging/aur/known_hosts"


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def version(directory):
    fields = {}
    for line in (directory / ".SRCINFO").read_text().splitlines():
        name, sep, value = line.strip().partition(" = ")
        if sep:
            fields[name] = value
    require(fields.get("pkgname") == fields.get("pkgbase") == directory.name,
            f"Unexpected package name in {directory / '.SRCINFO'}")
    epoch = f"{fields['epoch']}:" if "epoch" in fields else ""
    return f"{epoch}{fields['pkgver']}-{fields['pkgrel']}"


def publish(recipes, workspace, identity, dry_run):
    ssh = ["ssh", "-F", "/dev/null", "-i", str(identity), "-o", "IdentitiesOnly=yes",
           "-o", "BatchMode=yes", "-o", "StrictHostKeyChecking=yes",
           "-o", "HostKeyAlgorithms=ssh-ed25519", "-o", "GlobalKnownHostsFile=/dev/null",
           "-o", f"UserKnownHostsFile={HOSTS}", "-o", "ConnectTimeout=10"]
    env = dict(os.environ, GIT_SSH_COMMAND=shlex.join(ssh))
    owned = {name.lstrip("*") for name in
             subprocess.check_output([*ssh, HOST, "list-repos"], text=True).split()}
    query = urlencode([("arg[]", package) for package in PACKAGES])
    with urlopen(f"https://aur.archlinux.org/rpc/v5/info?{query}", timeout=30) as response:
        existing = json.load(response)["results"]
    for entry in existing:
        require(entry["Name"] == entry["PackageBase"] and entry["PackageBase"] in owned,
                f"AUR name is already in use: {entry['Name']}")

    def git(directory, *args):
        return subprocess.check_output(["git", "-C", str(directory), *args], env=env, text=True).strip()

    updates = []
    for package in PACKAGES:
        recipe = recipes / package
        new_version = version(recipe)
        checkout = workspace / package
        git(workspace, "-c", "init.defaultBranch=master", "clone", "--quiet",
            f"ssh://{HOST}/{package}.git", package)
        tracked = set(git(checkout, "ls-files").splitlines())
        require(tracked in (set(), set(RECIPE_FILES)), f"Unexpected files in the AUR repo: {package}")
        if tracked:
            if all((checkout / name).read_bytes() == (recipe / name).read_bytes() for name in RECIPE_FILES):
                print(f"{package}: already up to date")
                continue
            old_version = version(checkout)
            comparison = int(subprocess.check_output(["vercmp", new_version, old_version], text=True))
            require(comparison >= 0, f"{package}: {new_version} would replace newer {old_version}")
            require(comparison > 0 or package == "pinch-git",
                    f"{package}: bump pkgrel or pkgver when changing a published recipe")
        for name in RECIPE_FILES:
            shutil.copyfile(recipe / name, checkout / name)
        git(checkout, "add", "--", *RECIPE_FILES)
        git(checkout, "diff", "--cached", "--check")
        git(checkout, "-c", "user.name=Vladimir Alyamkin", "-c", "user.email=ufna@ufna.dev",
            "-c", "commit.gpgsign=false", "commit", "--quiet", "-m", f"Update {package} to {new_version}")
        git(checkout, "push", "--dry-run", "origin", "HEAD:master")
        updates.append(checkout)
    if not dry_run:
        for checkout in updates:
            git(checkout, "push", "origin", "HEAD:master")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recipes", type=Path, help="directory produced by prepare-aur.py")
    parser.add_argument("--dry-run", action="store_true", help="check AUR access and pushes")
    args = parser.parse_args()
    private_key = os.environ.pop("AUR_SSH_PRIVATE_KEY", "")
    require(private_key, "Configure the release environment secret AUR_SSH_PRIVATE_KEY")
    with TemporaryDirectory(prefix="pinch-aur-publish-") as temp:
        workspace = Path(temp)
        identity = workspace / "identity"
        identity.touch(mode=0o600)
        identity.write_text(private_key.rstrip() + "\n")
        publish(args.recipes.resolve(), workspace, identity, args.dry_run)


if __name__ == "__main__":
    main()
