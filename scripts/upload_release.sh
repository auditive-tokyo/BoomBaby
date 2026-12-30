#!/bin/bash
# 公証済みの .pkg を S3 に上げ、サイトが読む latest.json を書き換える。
#
#   scripts/upload_release.sh <.pkg> <バージョン（例: 0.9.2-beta）> <S3 バケット>
#
# AWS の認証情報は、呼び出す側で用意しておく。使う権限は boombaby/* への s3:PutObject だけ。
set -euo pipefail

fail() { echo "::error::$*" >&2; exit 1; }

[[ $# -eq 3 ]] || fail "usage: $0 <pkg> <version> <bucket>"
PKG=$1 VERSION=$2 BUCKET=$3
[[ -f "$PKG" ]] || fail "package not found: $PKG"
[[ "$VERSION" =~ ^[0-9]+(\.[0-9]+)+(-[a-z0-9.]+)?$ ]] || fail "invalid version: $VERSION"
xcrun stapler validate "$PKG" >/dev/null || fail "the package is not notarized"

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

# 対応環境は、実際に配布する .pkg から読む
pkgutil --expand "$PKG" "$WORK/pkg"
dist() { xmllint --xpath "string($1)" "$WORK/pkg/Distribution"; }
TITLE=$(dist '/installer-gui-script/title')
MIN_OS=$(dist '//allowed-os-versions/os-version/@min')
ARCH=$(dist '//options/@hostArchitectures')
[[ "$TITLE" == "BoomBaby $VERSION" ]] || fail "the package is '$TITLE', expected version $VERSION"
[[ -n "$MIN_OS" && -n "$ARCH" ]] || fail "cannot read the requirements of the package"

KEY="boombaby/$VERSION/$(basename "$PKG")"
jq -n --arg version "$VERSION" --arg key "$KEY" --argjson size "$(stat -f %z "$PKG")" \
  --arg sha256 "$(shasum -a 256 "$PKG" | cut -d' ' -f1)" --arg min_macos "$MIN_OS" --arg arch "$ARCH" \
  --arg released_at "$(date -u +%Y-%m-%dT%H:%M:%SZ)" '$ARGS.named' > "$WORK/latest.json"

aws s3api put-object --bucket "$BUCKET" --key "$KEY" --body "$PKG" \
  --content-type application/octet-stream --checksum-algorithm SHA256 >/dev/null
# .pkg が上がってから書く。先に書くと、まだ無いファイルをサイトが案内してしまう
aws s3api put-object --bucket "$BUCKET" --key boombaby/latest.json --body "$WORK/latest.json" \
  --content-type application/json --cache-control no-cache >/dev/null

echo "✓ s3://$BUCKET/$KEY"
cat "$WORK/latest.json"
