#!/bin/sh
# Build from committed files only. Never snapshot the live desktop.
set -eu
cd "$(dirname "$0")"
rev=$(git rev-parse --verify HEAD)
mkdir -p dist
tmp=$(mktemp -d dist/.bundle.XXXXXXXX)
trap 'rm -rf "$tmp"' EXIT
trap 'exit 1' INT TERM
git archive --format=tar --prefix=labwsex/ -o "$tmp/source.tar" "$rev" -- \
  install.sh uninstall.sh RELEASE CHANGELOG.md README.md applications bin config extras src system themes
gzip -n -9 < "$tmp/source.tar" > "$tmp/source.tar.gz"
hash=$(sha256sum < "$tmp/source.tar.gz")
{
  printf '%s\n' '#!/bin/sh' "# labwsex installer built from $rev" "expected=${hash%% *}"
  cat <<'HEAD'
set -eu
D=$(mktemp -d)
trap 'rm -rf "$D"' EXIT
trap 'exit 1' INT TERM
sed '1,/^__DATA__$/d' "$0" | base64 -d > "$D/source.tar.gz"
actual=$(sha256sum < "$D/source.tar.gz")
if [ "${actual%% *}" != "$expected" ]; then
  echo "Installer damaged or incomplete. Download it again." >&2
  exit 1
fi
tar -xzf "$D/source.tar.gz" -C "$D"
sh "$D/labwsex/install.sh" "$@"
exit 0
__DATA__
HEAD
  base64 "$tmp/source.tar.gz"
} > "$tmp/labwsex.run"
chmod 755 "$tmp/labwsex.run"
(cd "$tmp" && sha256sum labwsex.run > labwsex.run.sha256)
mv "$tmp/labwsex.run" "$tmp/labwsex.run.sha256" dist/
echo "Built dist/labwsex.run from $rev"
