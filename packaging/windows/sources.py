"""Assemble independently extractable source archives for a stable Windows release."""
import concurrent.futures
import hashlib
import json
import re
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

KEYRING_COMMIT = "d3ca882336e9c7ee6d2d81d03d732d5aa87406aa"
KEYRING_SHA256 = "812888b88f6424bab5718993eac7f7672dc20f2c31680da80ca5f604c8e998ef"
MIRROR = "https://repo.msys2.org/mingw/sources/"
LIMIT = 1500 * 1024 * 1024


def fetch(url, path):
    subprocess.run(["curl", "--fail", "--silent", "--show-error", "--location",
                    "--proto", "=https", "--retry", "4", "--max-time", "480",
                    "--output", path.as_posix(), url], check=True)


def msys2_keyring(sources):
    keys = sources / "msys2.asc"
    fetch(f"https://raw.githubusercontent.com/msys2/MSYS2-keyring/{KEYRING_COMMIT}/msys2.gpg", keys)
    if hashlib.sha256(keys.read_bytes()).hexdigest() != KEYRING_SHA256:
        raise ValueError("Unexpected MSYS2 keyring")
    keyring = sources / "msys2.gpg"
    subprocess.run(["gpg", "--batch", "--yes", "--dearmor", "--output", keyring.as_posix(), keys.as_posix()], check=True)
    return keyring


def verified_source(name, keyring):
    if not re.fullmatch(r"mingw-w64-[a-zA-Z0-9.+_~-]+\.src\.tar\.zst", name):
        raise ValueError(f"Unexpected package name {name}")
    archive = keyring.parent / name
    signature = keyring.parent / (name + ".sig")
    fetch(MIRROR + signature.name, signature)
    fetch(MIRROR + archive.name, archive)
    subprocess.run(["gpgv", "--keyring", keyring.as_posix(), signature.as_posix(), archive.as_posix()], check=True)
    return [archive, signature]


def prepare(sources, assets):
    inventory = sources / "DEPENDENCIES.json"
    with zipfile.ZipFile(assets / "etherMPV-Windows-x64-Portable.zip") as portable:
        if portable.read("third_party/DEPENDENCIES.json") != inventory.read_bytes():
            raise ValueError("Source inventory differs from the tested Windows build")
    packages = json.loads(inventory.read_bytes())
    filenames = sorted({item["source"] for item in packages.values()})
    keyring = msys2_keyring(sources)

    def material(name):
        archive = sources / name
        if name in ("mpv.tar.gz", "libplacebo.tar.gz"):
            if not archive.is_file():
                raise ValueError(f"Missing local source {name}")
            return [archive]
        return verified_source(name, keyring)

    with concurrent.futures.ThreadPoolExecutor(max_workers=6) as pool:
        files = list(pool.map(material, filenames))
    parts = [[]]
    size = 0
    for group in files:
        added = sum(path.stat().st_size for path in group)
        if added > LIMIT:
            raise ValueError(f"Package too large for a single part: {group[0]}")
        if size + added > LIMIT:
            parts.append([])
            size = 0
        parts[-1].extend(group)
        size += added
    shutil.copy2(inventory, assets)
    for number, part in enumerate(parts, 1):
        path = assets / f"etherMPV-Windows-x64-Sources-{number:02d}.zip"
        with zipfile.ZipFile(path, "x") as archive:
            for item in (inventory, sources / "msys2.asc", *part):
                archive.write(item, item.name)
        with zipfile.ZipFile(path) as archive:
            if archive.testzip():
                raise ValueError(f"Invalid source archive {path}")
        print(path.name, len(part), "entries plus inventory and MSYS2 keyring", path.stat().st_size, "bytes")
    print("Verified source packages:", len(filenames))


if __name__ == "__main__":
    prepare(Path(sys.argv[1]), Path(sys.argv[2]))
