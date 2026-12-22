"""Check the actual Windows artifacts and write the release checksums."""
import hashlib
import json
import struct
import sys
import zipfile
from pathlib import Path


def machine(header):
    if header[:2] != b'MZ':
        raise ValueError("Missing MZ header")
    offset = struct.unpack_from('<I', header, 60)[0]
    if header[offset:offset+4] != b'PE\0\0':
        raise ValueError("Missing PE header")
    return struct.unpack_from('<H', header, offset+4)[0]


def verify(folder):
    archive = folder / 'etherMPV-Windows-x64-Portable.zip'
    setup = folder / 'etherMPV-Windows-x64-Setup.exe'
    with setup.open('rb') as f:
        print('Installer PE machine', hex(machine(f.read(65536))), 'bytes', setup.stat().st_size)
    with zipfile.ZipFile(archive) as z:
        bad = z.testzip()
        if bad:
            raise ValueError(f'Corrupt file: {bad}')
        files = {n.lower(): n for n in z.namelist()}
        required = [
            'ethermpv.exe', 'qt.conf', 'qt6core.dll', 'qt6quick.dll', 'qt6websockets.dll',
            'platforms/qwindows.dll', 'imageformats/qsvg.dll', 'tls/qschannelbackend.dll',
            'qml/qtquick/controls/qtquickcontrols2plugin.dll', 'qml/qtquick/controls/qmldir',
            'shaders/ravu_zoom_ar_r3.glsl', 'shaders/ssimdownscaler.glsl',
            'license', 'kikoplay.txt', 'qr.txt',
            'third_party/dependencies.json', 'third_party/lgpl-3.0.txt',
        ]
        for name in required:
            if name not in files:
                raise ValueError(f'Missing: {name}')
        packages = json.loads(z.read(files['third_party/dependencies.json']))
        mapped = [path.lower() for item in packages.values() for path in item['files']]
        if sorted(mapped) != sorted(key for key in files if key.endswith('.dll')):
            raise ValueError('The source inventory does not match the deployed DLLs')
        for name in packages:
            dep = name.removeprefix('mingw-w64-ucrt-x86_64-').lower()
            if not any(key.startswith(f'third_party/{dep}/') and not key.endswith('/') for key in files):
                raise ValueError(f'Missing license files for {dep}')
        print('Third-party packages:', len(packages))
        for prefix in ('libmpv-', 'libplacebo-', 'avcodec-', 'avformat-'):
            matches = [n for n in files if n.startswith(prefix) and n.endswith('.dll')]
            if not matches:
                raise ValueError(f'Missing library: {prefix}')
            print(*matches)
        count = 0
        for key, name in files.items():
            if key.startswith('/') or '..' in key.split('/') or key.endswith(('.env', '.pfx', '.log', '.pem')):
                raise ValueError(f'Unexpected entry: {name}')
            if key.endswith('.dll') or key == 'ethermpv.exe':
                with z.open(name) as f:
                    if machine(f.read(65536)) != 0x8664:
                        raise ValueError(f'Not x64: {name}')
                count += 1
        print('Verified x64 executables and DLLs:', count, 'archive entries:', len(files))
    with (folder / 'SHA256SUMS.txt').open('w', encoding='ascii', newline='\n') as manifest:
        for path in (setup, archive):
            with path.open('rb') as f:
                digest = hashlib.file_digest(f, 'sha256').hexdigest()
            print(digest, path.name, sep='  ', file=manifest)
            print(digest, path.name, sep='  ')


if __name__ == '__main__':
    verify(Path(sys.argv[1]))
