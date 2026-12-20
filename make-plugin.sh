#!/usr/bin/env bash
# Builds the plugin and assembles Markdown.tc4lplugin, the bundle you install
# with Configuration ▸ Plugins ▸ Install… in tc4linux.
#
#   ./make-plugin.sh                  release build (what you would ship)
#   ./make-plugin.sh debug            faster build, for iterating
#   ./make-plugin.sh release -D…      extra arguments go to CMake, e.g.
#       -DFETCHCONTENT_SOURCE_DIR_TC4PLUGINSDK=/path/to/tc4linux-plugin-sdk  (offline)
#
# Environment:
#   OUT_DIR              where the finished bundle is copied
#                        (default: $HOME/Developer/tc4/tc4linux-plugins-uat)
#   BUILD_DIR            CMake build directory (default: build/<config>)
#   MINISIGN_SECRET_KEY  minisign secret key: seal the bundle (Contents/CHECKSUMS
#                        + Contents/CHECKSUMS.minisig) so tc4linux can verify it
#   MINISIGN_PUBLIC_KEY  matching public key: verify the seal after signing
set -euo pipefail

usage() {
  echo "usage: $0 [release|debug] [extra cmake arguments...]" >&2
  exit 2
}

config="${1:-release}"
if [ "$#" -gt 0 ]; then
  shift
fi
cmake_args=("$@")

case "$config" in
  release) build_type=Release ;;
  debug) build_type=Debug ;;
  *) usage ;;
esac

cd "$(dirname "$0")"
repo_real="$(pwd -P)"

BUILD_DIR="${BUILD_DIR:-build/$config}"
OUT_DIR="${OUT_DIR:-$HOME/Developer/tc4/tc4linux-plugins-uat}"
BUNDLE_NAME="Markdown.tc4lplugin"
PLUGIN_ID="com.tc4linux.sample.markdown"

die() {
  echo "error: $*" >&2
  exit 1
}

for tool in cmake ninja pkg-config python3; do
  command -v "$tool" >/dev/null 2>&1 || die "$tool is not installed"
done
if ! pkg-config --exists 'libcmark >= 0.30'; then
  die "libcmark (>= 0.30) is missing: sudo apt install libcmark-dev (Debian/Ubuntu) or sudo dnf install cmark-devel (Fedora)"
fi

# Regular files and directories only, exactly the expected files, an
# executable ELF binary at mode 0755 and a manifest that names it.
verify_bundle() {
  local bundle="$1"
  local sealed="$2"
  if [ ! -d "$bundle" ] || [ -L "$bundle" ]; then
    die "$bundle is not a directory"
  fi
  if [ -n "$(find "$bundle" -type l)" ]; then
    die "$bundle contains a symbolic link"
  fi
  if [ -n "$(find "$bundle" ! -type f ! -type d)" ]; then
    die "$bundle contains a special file"
  fi
  local expected="Contents/Linux/Markdown
Contents/Resources/manifest.json"
  if [ "$sealed" = yes ]; then
    expected="Contents/CHECKSUMS
Contents/CHECKSUMS.minisig
$expected"
  fi
  local actual
  actual="$(cd "$bundle" && find . -type f | sed 's|^\./||' | LC_ALL=C sort)"
  [ "$actual" = "$expected" ] || die "unexpected files in $bundle:
$actual"
  local exe="$bundle/Contents/Linux/Markdown"
  [ "$(stat -c %a "$exe")" = 755 ] || die "$exe is not mode 0755"
  [ "$(head -c 4 "$exe" | od -An -c | tr -d ' ')" = '177ELF' ] || die "$exe is not an ELF executable"
  python3 -I - "$bundle/Contents/Resources/manifest.json" "$PLUGIN_ID" <<'PY' || die "invalid manifest in $bundle"
import json, sys
manifest = json.load(open(sys.argv[1], encoding="utf-8"))
assert manifest["id"] == sys.argv[2], manifest["id"]
assert manifest["executable"] == "Markdown", manifest.get("executable")
assert manifest["types"] == ["viewer"], manifest["types"]
PY
}

echo "building $config into $BUILD_DIR" >&2
cmake -S . -B "$BUILD_DIR" -G Ninja -DCMAKE_BUILD_TYPE="$build_type" -DMARKDOWN_BUILD_TESTS=OFF \
  "${cmake_args[@]}"
cmake --build "$BUILD_DIR"

BUNDLE="$BUILD_DIR/$BUNDLE_NAME"
[ -d "$BUNDLE" ] || die "the build did not produce $BUNDLE"

# Never carry a seal over from an earlier signed build.
rm -f "$BUNDLE/Contents/CHECKSUMS" "$BUNDLE/Contents/CHECKSUMS.minisig"

sealed=no
if [ -n "${MINISIGN_SECRET_KEY:-}" ]; then
  command -v minisign >/dev/null 2>&1 || die "minisign is not installed (sudo apt install minisign)"
  # The seal format tc4linux verifies: "<sha256>  Contents/<path>" for every
  # file except the two seal files, sorted bytewise.
  checksums="$(cd "$BUNDLE" && find Contents -type f -print0 | LC_ALL=C sort -z | xargs -0 sha256sum)"
  printf '%s\n' "$checksums" >"$BUNDLE/Contents/CHECKSUMS"
  minisign -S -s "$MINISIGN_SECRET_KEY" -m "$BUNDLE/Contents/CHECKSUMS" \
    -x "$BUNDLE/Contents/CHECKSUMS.minisig"
  if [ -n "${MINISIGN_PUBLIC_KEY:-}" ]; then
    minisign -V -p "$MINISIGN_PUBLIC_KEY" -m "$BUNDLE/Contents/CHECKSUMS" \
      -x "$BUNDLE/Contents/CHECKSUMS.minisig"
  fi
  sealed=yes
  echo "sealed; put the matching .pub in <tc4linux config>/plugins/trusted-keys/" >&2
fi

verify_bundle "$BUNDLE" "$sealed"

# Copy to OUT_DIR through a staging directory next to the destination, then
# swap it in with a rename, so the destination is never half-written.
[ -n "$OUT_DIR" ] || die "OUT_DIR is empty"
out_real="$(realpath -m -- "$OUT_DIR")"
build_real="$(realpath -m -- "$BUILD_DIR")"
case "$out_real" in
  / | "$(realpath -m -- "$HOME")" | "$repo_real" | "$build_real" | "$build_real"/*)
    echo "error: refusing OUT_DIR=$out_real (root, home, the repository or the build directory)" >&2
    exit 2
    ;;
esac
echo "OUT_DIR resolved to $out_real" >&2
mkdir -p -- "$out_real"
stage="$(mktemp -d "$out_real/.$BUNDLE_NAME.XXXXXX")"
trap 'rm -rf -- "$stage"' EXIT
cp -pR -- "$BUNDLE" "$stage/"
verify_bundle "$stage/$BUNDLE_NAME" "$sealed"
rm -rf -- "${out_real:?}/$BUNDLE_NAME"
mv -- "$stage/$BUNDLE_NAME" "$out_real/"
verify_bundle "$out_real/$BUNDLE_NAME" "$sealed"

echo "built $BUNDLE"
echo "installed copy at $out_real/$BUNDLE_NAME"
echo "install it with Configuration ▸ Plugins ▸ Install…, then switch it on."
