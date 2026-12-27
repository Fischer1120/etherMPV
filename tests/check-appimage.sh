#!/usr/bin/env bash
# Inspect the shipped files, including symlink targets, outside the staging tree.
set -euo pipefail
image=$(realpath "$1")
source_dir=$(cd "$(dirname "$0")/../packaging/linux" && pwd)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
"$image" --appimage-extract >/dev/null
cd squashfs-root
id=org.mpvdesktop.player
cmp "$source_dir/$id.appdata.xml" "usr/share/metainfo/$id.appdata.xml"
cmp "$source_dir/$id.desktop" "usr/share/applications/$id.desktop"
cmp "$id.desktop" "usr/share/applications/$id.desktop"
test -s .DirIcon
test -s usr/share/icons/hicolor/scalable/apps/mpvdesktop.svg
