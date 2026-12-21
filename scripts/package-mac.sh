#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
stage=$(mktemp -d "${TMPDIR:-/private/tmp}/mpvdesktop.XXXXXX")
bundle="$stage/etherMPV.app"
echo "$stage"
ditto --norsrc --noextattr build/etherMPV.app "$bundle"
mkdir -p "$bundle/Contents/Resources/Notices"
cp LICENSE third_party/LGPL-3.0.txt "$bundle/Contents/Resources/Notices/"
cp src/danmaku/NOTICE "$bundle/Contents/Resources/Notices/KikoPlay.txt"
cp shaders/NOTICE "$bundle/Contents/Resources/Notices/Shaders.txt"
sed -n '1,/^ \*\//p' src/account/qrcodegen.hpp > "$bundle/Contents/Resources/Notices/QR.txt"
macdeployqt "$bundle" -qmldir="$PWD/src" -no-strip -verbose=1
/usr/bin/python3 scripts/bundle-mac.py "$bundle"
codesign --force --deep --sign - "$bundle"
codesign --verify --strict --deep "$bundle"
mkdir -p out
ln -s /Applications "$stage/Applications"
hdiutil create -volname "etherMPV" -srcfolder "$stage" -format UDZO -ov "out/etherMPV.dmg"
hdiutil verify "out/etherMPV.dmg"
mountpoint=$(mktemp -d "${TMPDIR:-/private/tmp}/mpv-check.XXXXXX")
hdiutil attach -readonly -nobrowse -mountpoint "$mountpoint" "out/etherMPV.dmg"
trap 'hdiutil detach "$mountpoint"' EXIT
codesign --verify --strict --deep "$mountpoint/etherMPV.app"
