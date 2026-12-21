#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
rev=55de5f1627c4a1b308fb08d420a34d09798a34ec
mkdir -p .work
if ! test -d .work/mpv/.git; then
    git init .work/mpv
    git -C .work/mpv fetch --depth 1 https://github.com/mpv-player/mpv.git "$rev"
    git -C .work/mpv checkout --detach FETCH_HEAD
fi
test "$(git -C .work/mpv rev-parse HEAD)" = "$rev" || { echo "Unexpected mpv revision" >&2; exit 1; }
set -- -Dlibmpv=true -Dcplayer=true -Dbuildtype=release -Dtests=false "$@"
if [ "$(uname -s)" = Darwin ]; then
    set -- "$@" -Dplain-gl=enabled -Dvideotoolbox-gl=enabled -Dvulkan=disabled
fi
meson setup .work/mpv-build .work/mpv --prefix="$PWD/.work/core" --libdir=lib "$@"
meson compile -C .work/mpv-build -j 5
meson install -C .work/mpv-build
