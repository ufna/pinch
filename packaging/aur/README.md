# Pinch on AUR

| Package | Source |
| --- | --- |
| `pinch` | Stable tag compiled locally |
| `pinch-bin` | Prebuilt Arch x86_64 package from GitHub Releases |
| `pinch-git` | Current GitHub `main` compiled locally |

Install a variant with `yay -S pinch-bin`, `yay -S pinch` or `yay -S pinch-git`.
The variants conflict because they install the same files.

## Prepare a release

Set the version in `CMakeLists.txt` and run the **Release** workflow from
`main`. It builds both `pinch-VERSION.tar.gz` and
`pinch-VERSION-1-x86_64.pkg.tar.zst` from the same Git commit and publishes
them with `SHA256SUMS`. The AUR preparation step verifies both downloads and
generates `.SRCINFO` with `makepkg`. AUR Git receives the recipes and metadata.
GitHub hosts the archives.

Run the **AUR** workflow with the tag and leave **Push the checked recipes to
AUR** unchecked to generate the recipes for review. To prepare the same recipes
locally on Arch, use an authenticated GitHub CLI and run
`python scripts/prepare-aur.py v0.2.0 /path/to/new/recipe-directory`.

## Publish

Register a dedicated SSH public key on the `ufna` AUR account and add its private
key as `AUR_SSH_PRIVATE_KEY` in the GitHub `release` environment. The
**Release** workflow updates AUR by default. To update it independently for a
published stable tag, run **AUR** from `main` with **Push the checked recipes
to AUR** checked.

The publisher checks AUR ownership and dry-runs all changed pushes before
sending fast-forward updates to `master`. Stable recipe changes require a
version or package release bump. On Arch, `python scripts/publish-aur.py
/path/to/recipes --dry-run` checks write access with the same key supplied via
`AUR_SSH_PRIVATE_KEY`.
