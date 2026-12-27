#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
root="$PWD"
mkdir -p out .work
export PATH="$root/.work/core/bin:$PATH"
export PKG_CONFIG_PATH="$root/.work/core/lib/pkgconfig:${PKG_CONFIG_PATH:-}"
case "$(uname -s)" in
    MINGW*|MSYS*|UCRT*) win=1; options=(-Dd3d11=enabled); renderer=(-Dd3d11=enabled -Dopengl=disabled) ;;
    # Qt supplies the GL context. Native mpv Wayland support needs Wayland >= 1.23.
    Linux*) win=0; options=(-Dplain-gl=enabled -Degl-wayland=auto -Degl-x11=enabled); renderer=(-Dopengl=enabled) ;;
    *) exit 2 ;;
esac
if ! pkg-config --atleast-version=7.387.0 libplacebo || { ((win)) && [[ "$(pkg-config --variable=pl_has_d3d11 libplacebo)" != 1 ]]; }; then
    rev=275f7dea27924cdd34ab2e6c20e448b6bc4fab65
    if [[ ! -d .work/libplacebo/.git ]]; then
        git init .work/libplacebo
        git -C .work/libplacebo fetch --depth 1 https://github.com/haasn/libplacebo.git "$rev"
        git -C .work/libplacebo checkout --detach FETCH_HEAD
        git -C .work/libplacebo submodule update --init --depth 1
    fi
    [[ "$(git -C .work/libplacebo rev-parse HEAD)" == "$rev" ]]
    meson setup .work/pl-build .work/libplacebo --prefix="$root/.work/core" --libdir=lib -Dbuildtype=release -Dvulkan=disabled -Ddemos=false "${renderer[@]}"
    meson compile -C .work/pl-build -j4
    meson install -C .work/pl-build
fi
scripts/build-core.sh -Dvulkan=disabled "${options[@]}"
cmake -G Ninja -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
if ((win)); then
    cp .work/core/bin/*mpv*.dll build/
else
    # libmpv's indirect dependencies (including the locally built libplacebo)
    # must also be discoverable by the test executables before packaging.
    export LD_LIBRARY_PATH="$root/.work/core/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi
ctest --test-dir build --output-on-failure
if ((win)); then
    dest="$root/out/portable"
    mkdir -p "$dest"
    cp -R build/etherMPV.exe shaders LICENSE third_party "$dest/"
    cp .work/core/bin/*.dll "$dest/"
    deploy=$(command -v windeployqt6 || command -v windeployqt || command -v "$MINGW_PREFIX/share/qt6/bin/windeployqt.exe")
    "$deploy" --release --qmldir src --no-translations "$dest/etherMPV.exe"
    # The MSYS2 build normally searches share/qt6. The deployed tree is flat.
    cat > "$dest/qt.conf" <<'EOF'
[Paths]
Prefix=.
Binaries=.
Libraries=.
Plugins=.
QmlImports=qml
EOF
    test -s "$dest/qml/QtQuick/Controls/qtquickcontrols2plugin.dll"
    mkdir -p "$dest/tls"
    for plugin in "$MINGW_PREFIX"/share/qt6/plugins/tls/*.dll "$MINGW_PREFIX"/lib/qt6/plugins/tls/*.dll; do
        if [[ -f "$plugin" ]]; then cp "$plugin" "$dest/tls/"; fi
    done
    # Include FFmpeg and all non-system DLLs resolved by the UCRT toolchain.
    declare -A copied
    shopt -s globstar nullglob
    pending=("$dest/etherMPV.exe" "$dest"/**/*.dll)
    while ((${#pending[@]})); do
        file="${pending[-1]}"
        unset 'pending[-1]'
        while read -r dll; do
            [[ -n "$dll" && -z "${copied[$dll]:-}" ]] || continue
            copied[$dll]=1
            [[ -f "$MINGW_PREFIX/bin/$dll" && ! -f "$dest/$dll" ]] || continue
            cp "$MINGW_PREFIX/bin/$dll" "$dest/"
            pending+=("$dest/$dll")
        done < <(objdump -p "$file" | awk '/DLL Name:/ {print $3}')
    done
    cp src/danmaku/NOTICE "$dest/KikoPlay.txt"
    sed -n '1,/^ \*\//p' src/account/qrcodegen.hpp > "$dest/QR.txt"
    python3 packaging/windows/notices.py "$(cygpath -m /)"
    archiver=$(command -v 7z || command -v 7zz || command -v 7za)
    (cd "$dest"; "$archiver" a -mx=3 -tzip ../etherMPV-Windows-x64-Portable.zip .)
else
    cmake --install build --prefix "$root/.work/AppDir/usr"
    cp -R LICENSE third_party "$root/.work/AppDir/usr/"
    cp src/danmaku/NOTICE "$root/.work/AppDir/usr/KikoPlay.txt"
    # appimagetool uses the desktop basename and the .appdata.xml suffix.
    metadata=org.mpvdesktop.player.appdata.xml
    install -Dm644 "packaging/linux/$metadata" ".work/AppDir/usr/share/metainfo/$metadata"
    appstreamcli validate --no-net ".work/AppDir/usr/share/metainfo/$metadata"
    cp src/icons/mark.svg .work/mpvdesktop.svg
    # Keep the scalable desktop icon and provide the PNG required by AppImage.
    rsvg-convert -w 256 -h 256 -o .work/AppDir/mpvdesktop.png src/icons/mark.svg
    ln -sfn mpvdesktop.png .work/AppDir/.DirIcon
    export QML_SOURCES_PATHS="$root/src" QMAKE="$(command -v qmake6 || command -v qmake)"
    export OUTPUT="$root/out/etherMPV-Linux-x86_64.AppImage"
    linuxdeploy --appdir .work/AppDir -d packaging/linux/org.mpvdesktop.player.desktop -i .work/mpvdesktop.svg --plugin qt --output appimage
    bash tests/check-appimage.sh "$OUTPUT"
fi
