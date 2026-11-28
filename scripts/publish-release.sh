#!/usr/bin/env bash
set -euo pipefail

version=$(PYTHONPATH=scripts python3 -c 'from arch_recipe import project_version; print(project_version())')
tag="v$version"
source="pinch-$version.tar.gz"
archive="pinch-$version-1-x86_64.pkg.tar.zst"
ubuntu24="pinch_${version}_ubuntu24.04_amd64.deb"
ubuntu26="pinch_${version}_ubuntu26.04_amd64.deb"
assets=("$source" "$archive" "$ubuntu24" "$ubuntu26")

cd dist
test "$(find . -maxdepth 1 -type f | wc -l)" -eq "${#assets[@]}"
sha256sum "${assets[@]}" >SHA256SUMS
commit=$(gzip -dc "$source" | { git get-tar-commit-id; cat >/dev/null; })
test "$commit" = "$GITHUB_SHA"
arch_info=$(tar --zstd -xOf "$archive" .PKGINFO)
grep -Fxq 'pkgname = pinch' <<<"$arch_info"
grep -Fxq "pkgver = $version-1" <<<"$arch_info"
grep -Fxq 'arch = x86_64' <<<"$arch_info"
for package in "$ubuntu24" "$ubuntu26"; do
    test "$(dpkg-deb --field "$package" Package)" = pinch
    test "$(dpkg-deb --field "$package" Version)" = "$version"
    test "$(dpkg-deb --field "$package" Architecture)" = amd64
done

notes="$RUNNER_TEMP/pinch-release-notes.md"
printf '%s\n\nBuilt from commit `%s`. Verify downloads with `SHA256SUMS`.\n' "$RELEASE_NOTES" "$GITHUB_SHA" >"$notes"
if gh release view "$tag" --json isDraft,targetCommitish >"$RUNNER_TEMP/pinch-release.json"; then
    jq -e --arg commit "$GITHUB_SHA" '.isDraft and .targetCommitish == $commit' "$RUNNER_TEMP/pinch-release.json" >/dev/null
    gh release upload "$tag" "${assets[@]}" SHA256SUMS --clobber
    gh release edit "$tag" --notes-file "$notes"
else
    gh release create "$tag" "${assets[@]}" SHA256SUMS --draft --target "$GITHUB_SHA" \
        --title "Pinch $version" --notes-file "$notes"
fi

verification="$RUNNER_TEMP/pinch-release-downloads"
gh release download "$tag" --pattern '*' --dir "$verification"
test "$(find "$verification" -maxdepth 1 -type f | wc -l)" -eq "$((${#assets[@]} + 1))"
cmp SHA256SUMS "$verification/SHA256SUMS"
(cd "$verification" && sha256sum --check SHA256SUMS)
gh release edit "$tag" --draft=false --latest
test "$(gh api "repos/$GITHUB_REPOSITORY/commits/$tag" --jq .sha)" = "$GITHUB_SHA"
echo "tag=$tag" >>"$GITHUB_OUTPUT"
