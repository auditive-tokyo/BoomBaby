#!/bin/bash
# VST3 と AU に署名して 1 つの .pkg にまとめ、Apple の公証を受ける。
#
#   scripts/package_macos.sh <BoomBaby.vst3> <BoomBaby.component> <バージョン（例: 0.9.2-beta）> <出力する .pkg>
#
# 必要な環境変数（公証用の API キー）:
#   NOTARY_KEY_PATH   .p8 ファイルの場所
#   NOTARY_KEY_ID     キー ID
#   NOTARY_ISSUER_ID  Issuer ID
#
# 証明書（Developer ID Application / Installer）は、キーチェーンから探す。
# 渡したバンドルは書き換えず、コピーに署名する。
set -euo pipefail
# 呼び出し元が umask 077 でも、インストールしたファイルをほかのユーザーが読めるようにする。
# codesign が作る CodeResources が読めないと、入れた先で署名の検査に失敗する。
umask 022

fail() { echo "::error::$*" >&2; exit 1; }

[[ $# -eq 4 ]] || fail "usage: $0 <vst3> <component> <version> <output.pkg>"
VST3=$1 AU=$2 VERSION=$3 OUTPUT=$4
[[ -d "$VST3" ]] || fail "VST3 bundle not found: $VST3"
[[ -d "$AU" ]] || fail "AU bundle not found: $AU"
[[ "$VERSION" =~ ^[0-9]+(\.[0-9]+)+(-[a-z0-9.]+)?$ ]] || fail "invalid version: $VERSION"
# プラグインとパッケージ自体のバージョンは数字だけ（0.9.2-beta なら 0.9.2）
NUMBER=${VERSION%%-*}
: "${NOTARY_KEY_PATH:?}" "${NOTARY_KEY_ID:?}" "${NOTARY_ISSUER_ID:?}"
NOTARY_AUTH=(--key "$NOTARY_KEY_PATH" --key-id "$NOTARY_KEY_ID" --issuer "$NOTARY_ISSUER_ID")

find_identity() {
  local name
  name=$(security find-identity -v | sed -n "s/.*\"\(Developer ID $1: .*\)\"/\1/p" | head -1)
  [[ -n "$name" ]] || fail "Developer ID $1 certificate not found in the keychain"
  echo "$name"
}
APP_IDENTITY=$(find_identity Application)
INSTALLER_IDENTITY=$(find_identity Installer)

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

# 配布するものの中身（バージョン、CPU、最低バージョン）は、できたバイナリから読む
read_plist() { plutil -extract "$2" raw "$1/Contents/Info.plist"; }
ARCHS=""
MIN_OS=""
for BUNDLE in "$VST3" "$AU"; do
  BINARY="$BUNDLE/Contents/MacOS/$(read_plist "$BUNDLE" CFBundleExecutable)"
  BUILT_VERSION=$(read_plist "$BUNDLE" CFBundleShortVersionString)
  [[ "$BUILT_VERSION" == "$NUMBER" ]] || fail "$(basename "$BUNDLE") is version $BUILT_VERSION, expected $NUMBER"
  A=$(lipo -archs "$BINARY" | tr ' ' '\n' | sort | paste -sd, -)
  M=$(vtool -show-build "$BINARY" | awk '$1 == "minos" { print $2 }' | sort -V | tail -1)
  [[ -n "$A" && -n "$M" ]] || fail "cannot read architecture or minimum macOS of $(basename "$BUNDLE")"
  [[ -z "$ARCHS" || "$ARCHS" == "$A" ]] || fail "VST3 and AU have different architectures"
  [[ -z "$MIN_OS" || "$MIN_OS" == "$M" ]] || fail "VST3 and AU have different minimum macOS versions"
  ARCHS=$A MIN_OS=$M
done

# $1: バンドル  $2: 名前（vst3 / au）  $3: インストール先
make_component() {
  local root="$WORK/$2" name
  name=$(basename "$1")
  mkdir -p "$root"
  ditto "$1" "$root/$name"
  codesign --force --options runtime --timestamp --sign "$APP_IDENTITY" "$root/$name"
  codesign --verify --strict --deep "$root/$name"
  local unreadable
  unreadable=$(find "$root/$name" ! -perm -044)
  [[ -z "$unreadable" ]] || fail "$name has files that other users cannot read: $unreadable"
  # 同じ ID のプラグインが別の場所にあっても、必ず決めた場所に入れる
  pkgbuild --analyze --root "$root" "$WORK/$2.plist" >/dev/null
  plutil -replace 0.BundleIsRelocatable -bool NO "$WORK/$2.plist"
  pkgbuild --root "$root" --component-plist "$WORK/$2.plist" \
    --identifier "com.auditive.boombaby.pkg.$2" --version "$NUMBER" \
    --install-location "$3" "$WORK/$2.pkg" >/dev/null
}
make_component "$VST3" vst3 /Library/Audio/Plug-Ins/VST3
make_component "$AU" au /Library/Audio/Plug-Ins/Components

cat > "$WORK/distribution.xml" <<XML
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
    <title>BoomBaby $VERSION</title>
    <options customize="allow" require-scripts="false" hostArchitectures="$ARCHS"/>
    <domains enable_anywhere="false" enable_currentUserHome="false" enable_localSystem="true"/>
    <volume-check>
        <allowed-os-versions><os-version min="$MIN_OS"/></allowed-os-versions>
    </volume-check>
    <choices-outline>
        <line choice="vst3"/>
        <line choice="au"/>
    </choices-outline>
    <choice id="vst3" title="VST3"><pkg-ref id="com.auditive.boombaby.pkg.vst3"/></choice>
    <choice id="au" title="Audio Unit"><pkg-ref id="com.auditive.boombaby.pkg.au"/></choice>
    <pkg-ref id="com.auditive.boombaby.pkg.vst3" version="$NUMBER">vst3.pkg</pkg-ref>
    <pkg-ref id="com.auditive.boombaby.pkg.au" version="$NUMBER">au.pkg</pkg-ref>
</installer-gui-script>
XML

PKG="$WORK/$(basename "$OUTPUT")"
productbuild --distribution "$WORK/distribution.xml" --package-path "$WORK" \
  --timestamp --sign "$INSTALLER_IDENTITY" "$PKG" >/dev/null

echo "Submitting to the Apple notary service..."
RESULT=$(xcrun notarytool submit "$PKG" "${NOTARY_AUTH[@]}" --wait --timeout 30m --output-format json) || true
# plutil は失敗したときのエラーも標準出力に書くので、成功したときだけ使う
result_field() { local v; if v=$(plutil -extract "$1" raw - <<<"$RESULT" 2>/dev/null); then echo "$v"; fi; }
ID=$(result_field id)
STATUS=$(result_field status)
if [[ "$STATUS" != "Accepted" ]]; then
  echo "$RESULT" >&2
  [[ -z "$ID" ]] || xcrun notarytool log "$ID" "${NOTARY_AUTH[@]}" >&2 || true
  fail "notarization failed (status: ${STATUS:-unknown})"
fi

xcrun stapler staple "$PKG" >/dev/null
xcrun stapler validate "$PKG" >/dev/null
spctl --assess --type install "$PKG" || fail "Gatekeeper rejected the package"
mv "$PKG" "$OUTPUT"
echo "✓ $OUTPUT (macOS $MIN_OS+, $ARCHS)"
