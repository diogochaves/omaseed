#!/usr/bin/env bash
set -euo pipefail

# Exercises scripts/release.sh end to end in a throwaway clone, with a synthetic version
# (99.0.0) so the test keeps working after every real release and bump: all of the clone's
# tags are dropped, a CHANGELOG section is added there, and "origin" is a bare repository in
# the scratch directory. `gh` is a stub on PATH that records its arguments and plays GitHub:
# it writes GitHub's tag archive (git archive | gzip -n of the pushed tag) where release.sh
# is told to download it from, and keeps the release's assets. `makepkg` is a stub too: it
# checks the PKGBUILD's checksum against the source it was given and writes a placeholder
# package and -debug package. No network, no compiler, and this checkout's git state is never
# touched.

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/omaseed-release-test.XXXXXX")"
CLONE="$WORK/omaseed"
ORIGIN="$WORK/origin.git"
VERSION=99.0.0
TAG="v$VERSION"

cleanup() {
    rm -rf "$WORK"
}
trap cleanup EXIT

fail() {
    printf 'FAIL: %s\n' "$*" >&2
    exit 1
}

SOURCE_STATUS_BEFORE="$(git -C "$REPO_ROOT" status --porcelain)"
SOURCE_TAGS_BEFORE="$(git -C "$REPO_ROOT" tag -l)"

echo "==> Cloning $REPO_ROOT into $CLONE"
git clone --quiet --no-hardlinks "$REPO_ROOT" "$CLONE"
cd "$CLONE"
git config user.name "omaseed release test"
git config user.email "release-test@invalid"
git config commit.gpgsign false
git config tag.gpgsign false
# release.sh requires main; the checkout may be on a task branch.
[[ "$(git rev-parse --abbrev-ref HEAD)" == main ]] || git branch -m main
git tag -l | xargs -r git tag -d >/dev/null
git init --quiet --bare "$ORIGIN"
git remote set-url origin "$ORIGIN"
git push --quiet origin main

# shellcheck disable=SC2016 # backticks are a Markdown code fence, not command substitution
printf '\n## %s — test\n\nA synthetic release for tests/release/test_release.sh.\n\n- A bullet wrapped\n  over two lines.\n\n```\nkept\nas is\n```\n' \
    "$TAG" >>CHANGELOG.md
git commit --quiet -am "Add a synthetic $TAG changelog section"
git push --quiet origin main

# ---- dry run --------------------------------------------------------------------------------
echo "==> A dry run without --bump refuses the version mismatch"
if bash scripts/release.sh "$VERSION" --dry-run >/dev/null 2>&1; then
    fail "the dry run accepted $VERSION while CMakeLists.txt is at another version"
fi

HEAD_BEFORE="$(git rev-parse HEAD)"
echo "==> scripts/release.sh $VERSION --bump --dry-run"
OUTPUT="$(bash scripts/release.sh "$VERSION" --bump --dry-run)"
echo "$OUTPUT"

TARBALL="$CLONE/dist/omaseed-$VERSION.tar.gz"
SUMS="$CLONE/dist/SHA256SUMS"
NOTES="$CLONE/dist/RELEASE_NOTES.md"
[[ -f "$TARBALL" ]] || fail "tarball not created: $TARBALL"
[[ -f "$SUMS" ]] || fail "SHA256SUMS not created: $SUMS"
[[ -f "$NOTES" ]] || fail "RELEASE_NOTES.md not created: $NOTES"

echo "==> A dry run with a bump still to make builds no package"
compgen -G "$CLONE/dist/*.pkg.tar.zst" >/dev/null && fail "the --bump dry run built a package"
[[ "$(wc -l <"$SUMS")" -eq 1 ]] || fail "the --bump dry run's SHA256SUMS lists more than the tarball"

echo "==> The dry run left git alone: no tag, no commit, a clean tree"
git rev-parse -q --verify "refs/tags/$TAG" >/dev/null && fail "the dry run created $TAG"
[[ "$(git rev-parse HEAD)" == "$HEAD_BEFORE" ]] || fail "the dry run made a commit"
[[ -z "$(git status --porcelain)" ]] || fail "the dry run dirtied the tree: $(git status --porcelain)"

TAR_LISTING="$(tar tf "$TARBALL")"
echo "==> The tarball's prefix"
FIRST_ENTRY="${TAR_LISTING%%$'\n'*}" # no pipe: head exiting early SIGPIPEs printf under pipefail
[[ "$FIRST_ENTRY" == "omaseed-$VERSION/"* ]] || fail "tarball's first entry is not prefixed omaseed-$VERSION/: $FIRST_ENTRY"

echo "==> No build output in the tarball"
if grep -qE "^omaseed-$VERSION/(build|dist/)" <<<"$TAR_LISTING"; then
    fail "build*/ or dist/ leaked into the tarball"
fi
grep -qx "omaseed-$VERSION/CMakeLists.txt" <<<"$TAR_LISTING" || fail "CMakeLists.txt is missing from the tarball"

echo "==> SHA256SUMS"
grep -qE "^[0-9a-f]{64}  omaseed-${VERSION//./\\.}\.tar\.gz$" "$SUMS" || fail "SHA256SUMS has the wrong line format"
(cd "$CLONE/dist" && sha256sum --check --status SHA256SUMS) || fail "SHA256SUMS does not verify against the tarball"
head -n1 "$NOTES" | grep -xF "# omaseed $TAG" >/dev/null || fail "RELEASE_NOTES.md title is wrong: $(head -n1 "$NOTES")"
grep -qxF -- "- A bullet wrapped over two lines." "$NOTES" || fail "RELEASE_NOTES.md did not unwrap the changelog's lines"
grep -A1 -xF "kept" "$NOTES" | grep -xF "as is" >/dev/null || fail "RELEASE_NOTES.md unwrapped a code block"
echo "$OUTPUT" | grep -F \
    "gh release create $TAG dist/omaseed-$VERSION.tar.gz dist/SHA256SUMS --title $TAG --notes-file dist/RELEASE_NOTES.md" >/dev/null ||
    fail "did not print the expected gh release create command"

# ---- publish --------------------------------------------------------------------------------
mkdir "$WORK/bin" "$WORK/assets"
cat >"$WORK/bin/gh" <<EOF
#!/usr/bin/env bash
set -euo pipefail
printf '%s\n' "\$*" >>"$WORK/gh.log"
case "\$1 \$2" in
# GitHub: the tag's archive, as served at /archive/refs/tags/<tag>.tar.gz, and the assets.
"release create")
    git -C "$ORIGIN" archive --format=tar --prefix="omaseed-\${3#v}/" "\$3" | gzip -n >"$WORK/github-archive.tar.gz"
    for a in "\${@:4}"; do [[ -f "\$a" ]] && cp "\$a" "$WORK/assets/"; done
    ;;
"release view") ls "$WORK/assets" ;;
"release download") cat "$WORK/assets/SHA256SUMS" ;;
"release upload") for a in "\${@:3}"; do [[ -f "\$a" ]] && cp "\$a" "$WORK/assets/"; done ;;
esac
exit 0
EOF
cat >"$WORK/bin/makepkg" <<EOF
#!/usr/bin/env bash
set -euo pipefail
printf '%s\n' "\$*" >>"$WORK/makepkg.log"
. ./PKGBUILD
src="\$SRCDEST/\$pkgname-\$pkgver.tar.gz"
[[ "\$(sha256sum "\$src" | cut -d' ' -f1)" == "\${sha256sums[0]}" ]] || { echo "makepkg stub: checksum" >&2; exit 1; }
# As makepkg: an install= file must be beside the PKGBUILD.
[[ -z "\${install:-}" || -f "\$install" ]] || { echo "makepkg stub: no \$install" >&2; exit 1; }
cp PKGBUILD "$WORK/makepkg-PKGBUILD"
cp "\$src" "$WORK/makepkg-source.tar.gz"
printf '%s\n' "\$SOURCE_DATE_EPOCH" >"$WORK/makepkg-epoch"
mkdir -p "\$PKGDEST"
printf 'package %s\n' "\$pkgver-\$pkgrel" >"\$PKGDEST/\$pkgname-\$pkgver-\$pkgrel-x86_64.pkg.tar.zst"
printf 'debug\n' >"\$PKGDEST/\$pkgname-debug-\$pkgver-\$pkgrel-x86_64.pkg.tar.zst"
EOF
chmod +x "$WORK/bin/gh" "$WORK/bin/makepkg"
PKG="omaseed-$VERSION-1-x86_64.pkg.tar.zst"
LATEST="omaseed-x86_64.pkg.tar.zst"

echo "==> scripts/release.sh $VERSION --bump --publish (stub gh, local origin)"
PATH="$WORK/bin:$PATH" OMASEED_RELEASE_ARCHIVE_URL="file://$WORK/github-archive.tar.gz" \
    OMASEED_RELEASE_MAKEPKG="$WORK/bin/makepkg" bash scripts/release.sh "$VERSION" --bump --publish

echo "==> The tag, on origin, carries the bumped versions and no checksum"
git -C "$ORIGIN" rev-parse -q --verify "refs/tags/$TAG" >/dev/null || fail "$TAG was not pushed"
git -C "$ORIGIN" show "$TAG:CMakeLists.txt" | grep -E "^[[:space:]]*VERSION[[:space:]]+$VERSION\$" >/dev/null ||
    fail "the tagged CMakeLists.txt is not at $VERSION"
TAGGED_PKGBUILD="$(git -C "$ORIGIN" show "$TAG:packaging/arch/PKGBUILD")"
grep -qx "pkgver=$VERSION" <<<"$TAGGED_PKGBUILD" || fail "the tagged PKGBUILD is not at pkgver=$VERSION"
grep -qx "pkgrel=1" <<<"$TAGGED_PKGBUILD" || fail "the tagged PKGBUILD is not at pkgrel=1"
grep -qx "sha256sums=('SKIP')" <<<"$TAGGED_PKGBUILD" || fail "the tagged PKGBUILD carries a checksum"
git -C "$ORIGIN" show "$TAG:packaging/arch/PKGBUILD.local" | grep -x "pkgver=$VERSION" >/dev/null ||
    fail "the tagged PKGBUILD.local is not at pkgver=$VERSION"
git -C "$ORIGIN" show "$TAG:plugin/manifest.json" | grep -E "\"version\": \"$VERSION\"" >/dev/null ||
    fail "the tagged plugin manifest is not at $VERSION"

echo "==> main, on origin, has GitHub's archive checksum in the PKGBUILD, after the tag"
ARCHIVE_SHA="$(sha256sum "$WORK/github-archive.tar.gz" | cut -d' ' -f1)"
git -C "$ORIGIN" show "main:packaging/arch/PKGBUILD" | grep -x "sha256sums=('$ARCHIVE_SHA')" >/dev/null ||
    fail "origin's main PKGBUILD does not carry the archive checksum $ARCHIVE_SHA"
[[ "$(git -C "$ORIGIN" rev-parse "main^")" == "$(git -C "$ORIGIN" rev-parse "$TAG^{commit}")" ]] ||
    fail "the checksum commit is not the one right after the tag"
[[ "$(git rev-parse HEAD)" == "$(git -C "$ORIGIN" rev-parse main)" ]] || fail "local main and origin differ"

echo "==> The local tarball is GitHub's archive, byte for byte"
[[ "$(sha256sum "$TARBALL" | cut -d' ' -f1)" == "$ARCHIVE_SHA" ]] || fail "dist/ tarball and GitHub's archive differ"

echo "==> The package was built from the tag's PKGBUILD and the tag's archive"
[[ "$(wc -l <"$WORK/makepkg.log")" -eq 1 ]] || fail "makepkg ran $(wc -l <"$WORK/makepkg.log") times"
diff <(git -C "$ORIGIN" show "$TAG:packaging/arch/PKGBUILD" | grep -v '^sha256sums=') \
    <(grep -v '^sha256sums=' "$WORK/makepkg-PKGBUILD") >/dev/null || fail "makepkg did not get the tagged PKGBUILD"
cmp -s "$WORK/makepkg-source.tar.gz" "$WORK/github-archive.tar.gz" || fail "makepkg did not build GitHub's archive of $TAG"
[[ "$(cat "$WORK/makepkg-epoch")" == "$(git -C "$ORIGIN" log -1 --format=%ct "$TAG")" ]] ||
    fail "the build is not dated at the tag's commit"

echo "==> The package, twice, in dist/ and SHA256SUMS; no -debug package"
cmp -s "$CLONE/dist/$PKG" "$CLONE/dist/$LATEST" || fail "dist/$LATEST is not dist/$PKG"
grep -qx "package $VERSION-1" "$CLONE/dist/$PKG" || fail "dist/$PKG is not the package makepkg made"
compgen -G "$CLONE/dist/*debug*" >/dev/null && fail "the -debug package reached dist/"
[[ "$(cut -d' ' -f3 "$SUMS" | tr '\n' ' ')" == "omaseed-$VERSION.tar.gz $PKG $LATEST " ]] ||
    fail "SHA256SUMS does not list the tarball and both packages: $(cat "$SUMS")"
(cd "$CLONE/dist" && sha256sum --check --status SHA256SUMS) || fail "SHA256SUMS does not verify"
grep -qF "releases/download/$TAG/$PKG" "$NOTES" || fail "the release notes do not give the package's URL"

echo "==> gh was asked for the release, with both packages"
grep -qxF "release create $TAG dist/omaseed-$VERSION.tar.gz dist/$PKG dist/$LATEST dist/SHA256SUMS --title $TAG --notes-file dist/RELEASE_NOTES.md" "$WORK/gh.log" ||
    fail "gh was not called as expected: $(cat "$WORK/gh.log")"
[[ -z "$(git status --porcelain)" ]] || fail "publish left the tree dirty: $(git status --porcelain)"

echo "==> A second publish of the same version is refused"
if PATH="$WORK/bin:$PATH" bash scripts/release.sh "$VERSION" --publish >/dev/null 2>&1; then
    fail "a second publish of $TAG went through"
fi

# ---- add-package ----------------------------------------------------------------------------
echo "==> --add-package refuses a release that already has a package"
if PATH="$WORK/bin:$PATH" OMASEED_RELEASE_MAKEPKG="$WORK/bin/makepkg" \
    bash scripts/release.sh "$VERSION" --add-package >/dev/null 2>&1; then
    fail "--add-package went through on a release with a package"
fi

echo "==> --add-package on a release made before packages: builds from the tag, uploads both and SHA256SUMS"
rm "$WORK/assets/$PKG" "$WORK/assets/$LATEST"
(cd "$WORK/assets" && sha256sum "omaseed-$VERSION.tar.gz" >SHA256SUMS)
rm -rf "$CLONE/dist"
: >"$WORK/gh.log"
: >"$WORK/makepkg.log"
# The tag decides what is built, not the branch or the working tree.
git checkout --quiet -b elsewhere
echo "not in the tag" >>packaging/arch/PKGBUILD
PATH="$WORK/bin:$PATH" OMASEED_RELEASE_MAKEPKG="$WORK/bin/makepkg" bash scripts/release.sh "$VERSION" --add-package
grep -q "not in the tag" "$WORK/makepkg-PKGBUILD" && fail "--add-package built the working tree's PKGBUILD"
cmp -s "$WORK/makepkg-source.tar.gz" "$WORK/github-archive.tar.gz" || fail "--add-package did not build the tag's archive"
cmp -s "$WORK/assets/$PKG" "$WORK/assets/$LATEST" || fail "--add-package did not upload the package twice"
(cd "$WORK/assets" && sha256sum --check --status SHA256SUMS) || fail "the uploaded SHA256SUMS does not verify"
[[ "$(wc -l <"$WORK/assets/SHA256SUMS")" -eq 3 ]] || fail "the uploaded SHA256SUMS does not list three files"
grep -qxF "release upload $TAG --repo diogochaves/omaseed --clobber dist/SHA256SUMS" "$WORK/gh.log" ||
    fail "SHA256SUMS was not replaced: $(cat "$WORK/gh.log")"
grep -q "release upload .*--clobber.*pkg\.tar\.zst" "$WORK/gh.log" && fail "--add-package overwrote a package"
git checkout --quiet -- packaging/arch/PKGBUILD
git checkout --quiet main

# ---- a maintenance release ------------------------------------------------------------------
# A patch to the 99.0 line from release/99.0, cut from its tag, while main moves on.
MAINT=99.0.1
MAINT_TAG="v$MAINT"
MAIN_ON_ORIGIN="$(git -C "$ORIGIN" rev-parse main)"
git checkout --quiet -b release/99.0 "$TAG"
# shellcheck disable=SC2016 # backticks are a Markdown code fence, not command substitution
printf '\n## %s — test\n\nA synthetic patch.\n' "$MAINT_TAG" >>CHANGELOG.md
git commit --quiet -am "Add a synthetic $MAINT_TAG changelog section"

echo "==> A maintenance branch releases only its own line"
if bash scripts/release.sh 99.1.0 --bump --dry-run >/dev/null 2>&1; then
    fail "release/99.0 accepted 99.1.0"
fi
git checkout --quiet -b feature/elsewhere
if bash scripts/release.sh "$MAINT" --bump --dry-run >/dev/null 2>&1; then
    fail "a branch that is neither main nor release/X.Y was accepted"
fi
git checkout --quiet release/99.0
git branch --quiet -D feature/elsewhere

echo "==> scripts/release.sh $MAINT --bump --dry-run on release/99.0"
bash scripts/release.sh "$MAINT" --bump --dry-run >/dev/null
[[ -z "$(git status --porcelain)" ]] || fail "the maintenance dry run dirtied the tree"

echo "==> scripts/release.sh $MAINT --bump --publish on release/99.0, a newer v100.0.0 tagged"
git tag v100.0.0 main
: >"$WORK/gh.log"
PATH="$WORK/bin:$PATH" OMASEED_RELEASE_ARCHIVE_URL="file://$WORK/github-archive.tar.gz" \
    OMASEED_RELEASE_MAKEPKG="$WORK/bin/makepkg" bash scripts/release.sh "$MAINT" --bump --publish
git tag -d v100.0.0 >/dev/null

echo "==> The tag and the branch are on origin; the checksum commit is on the branch, main untouched"
git -C "$ORIGIN" rev-parse -q --verify "refs/tags/$MAINT_TAG" >/dev/null || fail "$MAINT_TAG was not pushed"
[[ "$(git -C "$ORIGIN" rev-parse main)" == "$MAIN_ON_ORIGIN" ]] || fail "the maintenance release moved origin's main"
MAINT_SHA="$(sha256sum "$WORK/github-archive.tar.gz" | cut -d' ' -f1)"
git -C "$ORIGIN" show "release/99.0:packaging/arch/PKGBUILD" | grep -x "sha256sums=('$MAINT_SHA')" >/dev/null ||
    fail "origin's release/99.0 PKGBUILD does not carry the archive checksum"
[[ "$(git -C "$ORIGIN" rev-parse "release/99.0^")" == "$(git -C "$ORIGIN" rev-parse "$MAINT_TAG^{commit}")" ]] ||
    fail "the checksum commit is not the one right after $MAINT_TAG"
git -C "$ORIGIN" show "$MAINT_TAG:CMakeLists.txt" | grep -E "^[[:space:]]*VERSION[[:space:]]+$MAINT\$" >/dev/null ||
    fail "the tagged CMakeLists.txt is not at $MAINT"
[[ "$(git -C "$ORIGIN" log -1 --format=%s "release/99.0")" == "Set the $MAINT_TAG checksum in PKGBUILD" ]] ||
    fail "the branch's last commit is not the checksum's"

echo "==> Not GitHub's latest, since v100.0.0 is newer"
grep -q "^release create $MAINT_TAG .* --latest=false\$" "$WORK/gh.log" ||
    fail "gh release create was not told --latest=false: $(cat "$WORK/gh.log")"
git checkout --quiet main

echo "==> This checkout is untouched"
[[ "$(git -C "$REPO_ROOT" status --porcelain)" == "$SOURCE_STATUS_BEFORE" ]] || fail "the source repo's working tree changed"
[[ "$(git -C "$REPO_ROOT" tag -l)" == "$SOURCE_TAGS_BEFORE" ]] || fail "the source repo's tags changed"

echo "ALL CHECKS PASSED"
