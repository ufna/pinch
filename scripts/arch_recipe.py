"""Generate the Arch source recipe used by the release build and AUR."""
from pathlib import Path
import re


ROOT = Path(__file__).resolve().parents[1]


def project_version():
    match = re.search(r"^project\(pinch VERSION (\d+\.\d+\.\d+) ", (ROOT / "CMakeLists.txt").read_text(), re.MULTILINE)
    if not match:
        raise SystemExit("Could not read the Pinch version from CMakeLists.txt")
    return match[1]


def source_recipe(version, source, digest, conflicts=False):
    recipe = (ROOT / "packaging/arch/PKGBUILD").read_text()
    # The tracked v0.1.0 recipe also serves as the base for newer source releases.
    recipe = re.sub(r"^pkgver=.*$", f"pkgver={version}", recipe, flags=re.MULTILINE)
    recipe = re.sub(r"^source=.*$", lambda _: f'source=("{source}")', recipe, flags=re.MULTILINE)
    recipe = re.sub(r"^sha256sums=.*$", f"sha256sums=('{digest}')", recipe, flags=re.MULTILINE)
    recipe = recipe.replace("'wayland' 'noto-fonts'", "'wayland' 'kstatusnotifieritem' 'noto-fonts'")
    recipe = recipe.replace("\nsource=", "\noptions=('!debug')\nsource=", 1)
    if conflicts:
        recipe = recipe.replace("\nsource=", "\nconflicts=('pinch-bin' 'pinch-git')\nsource=", 1)
    return recipe
