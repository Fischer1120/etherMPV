#!/bin/sh
set -eu
binary="$(realpath "${1:?Specify the path of the AppImage}")"
test -x "$binary"
case "$binary" in *'"'*|*'%'*|*'\'*|*'$'*|*'\n'*) exit 2;; esac
directory="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
mkdir -p "$directory"
entry="$directory/org.mpvdesktop.player.desktop"
awk -v bin="$binary" '/^Exec=/{print "Exec=\""bin"\" %u"; next}1' "$(dirname "$0")/org.mpvdesktop.player.desktop" > "$entry"
xdg-mime default org.mpvdesktop.player.desktop x-scheme-handler/mpvdesktop
