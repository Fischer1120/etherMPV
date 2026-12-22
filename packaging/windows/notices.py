"""Map deployed DLLs to the MSYS2 packages and local sources used in this build."""
import concurrent.futures
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

from sources import msys2_keyring, verified_source


def fields(path):
    result = {}
    for block in path.read_text(encoding="utf-8").strip().split("\n\n"):
        lines = block.splitlines()
        if lines:
            result[lines[0].strip("%")] = lines[1:]
    return result


def package_owners(root):
    owners = {}
    for folder in (root / "var/lib/pacman/local").glob("mingw-w64-ucrt-x86_64-*"):
        for name in fields(folder / "files").get("FILES", []):
            if name.lower().endswith(".dll") and name.startswith("ucrt64/"):
                owners.setdefault(Path(name).name.lower(), set()).add(folder)
    return owners


def local_source(folder, output, notices):
    name = folder.name
    target = notices / name
    target.mkdir(exist_ok=True)
    for pattern in ("LICENSE*", "COPYING*", "Copyright*"):
        for path in folder.glob(pattern):
            if path.is_file():
                shutil.copy2(path, target)
    if not any(target.iterdir()):
        raise ValueError(f"No license for {name}")
    filename = name + ".tar.gz"
    with tarfile.open(output / filename, "w:gz") as archive:
        archive.add(folder, arcname=name, filter=lambda info: None if ".git" in Path(info.name).parts else info)
    revision = subprocess.check_output(["git", "-C", str(folder), "rev-parse", "HEAD"], text=True).strip()
    return {"source": filename, "version": revision, "files": []}


def upstream_tree(archive):
    """Read the upstream tarball or the pinned Git snapshot without executing the PKGBUILD."""
    tar = str(Path(os.environ["SystemRoot"]) / "System32/tar.exe") if os.name == "nt" else "bsdtar"
    entries = subprocess.check_output([tar, "-tf", archive], text=True, encoding="utf-8").splitlines()
    for name in entries:
        if name.endswith((".tar.gz", ".tar.xz", ".tar.bz2", ".tgz")):
            return subprocess.check_output([tar, "-xOf", archive, name])
    info = next(name for name in entries if name.endswith("/.SRCINFO"))
    data = subprocess.check_output([tar, "-xOf", archive, info], text=True, encoding="utf-8")
    ref = re.search(r"#(?:commit|tag)=([A-Za-z0-9][\w.-]*)\s", data)
    if not ref:
        raise ValueError(f"Cannot identify the upstream revision in {archive}")
    repo = next(name[:-5] for name in entries if name.endswith("/HEAD") and name.count("/") == 2)
    with tempfile.TemporaryDirectory() as temp:
        # Only use the signed object database and refs, never its hooks or local configuration.
        subprocess.run([tar, "-xf", archive, "-C", temp, "--strip-components", "2",
                        *(repo + "/" + part for part in ("objects", "refs", "packed-refs", "HEAD"))], check=True)
        return subprocess.check_output(["git", "--git-dir", Path(temp).as_posix(), "archive", "--format=tar", ref[1]])


def upstream_licenses(archive, target):
    target.mkdir(exist_ok=True)
    with tarfile.open(fileobj=io.BytesIO(upstream_tree(archive))) as source:
        for item in source:
            path = Path(item.name)
            if not item.isfile() or len(path.parts) > 3 or not 0 < item.size <= 1024 * 1024:
                continue
            if not re.fullmatch(r"(LICENSE|COPYRIGHT|COPYING|NOTICE|PATENTS)[\w.-]*", path.name, re.I):
                continue
            name = path.name if len(path.parts) <= 2 else path.parent.name + "-" + path.name
            if re.fullmatch(r"[a-zA-Z0-9_.+-]+", name):
                (target / name).write_bytes(source.extractfile(item).read())
    if not any(target.iterdir()):
        raise ValueError(f"No upstream license for {archive}")


def collect(root, portable, output):
    owners = package_owners(root)
    notices = portable / "third_party"
    output.mkdir(parents=True, exist_ok=True)
    packages = {}
    missing = {}
    for dll in sorted(portable.rglob("*")):
        if dll.suffix.lower() != ".dll":
            continue
        filename = dll.name.lower()
        relative = dll.relative_to(portable).as_posix()
        if (Path(".work/core/bin") / dll.name).is_file():
            name = {"libmpv": "mpv", "libplacebo": "libplacebo"}[filename.split("-")[0]]
            if name not in packages:
                packages[name] = local_source(Path(".work") / name, output, notices)
        else:
            candidates = owners.get(filename, set())
            if len(candidates) != 1:
                raise ValueError(f"Expected one UCRT64 package for {relative}, got {candidates}")
            folder, = candidates
            info = fields(folder / "desc")
            name = info["NAME"][0]
            if name not in packages:
                base, version = info["BASE"][0], info["VERSION"][0]
                source = f"{base}-{version.replace(':', '~')}.src.tar.zst"
                packages[name] = {
                    "source": source, "version": version, "licenses": info.get("LICENSE", []),
                    "website": info.get("URL", [""])[0], "files": [],
                }
                short = name.removeprefix("mingw-w64-ucrt-x86_64-")
                for key in (short, base.removeprefix("mingw-w64-")):
                    license_dir = root / "ucrt64/share/licenses" / key
                    if license_dir.is_dir():
                        shutil.copytree(license_dir, notices / short, dirs_exist_ok=True)
                        break
                else:
                    missing[short] = source
        packages[name]["files"].append(relative)
    if "mpv" not in packages or not any("qt6-base" in name for name in packages):
        raise ValueError("Missing libmpv or Qt source mapping")
    if missing:
        cache = Path(".work/license-sources")
        cache.mkdir(parents=True, exist_ok=True)
        keyring = msys2_keyring(cache)
        with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
            archives = pool.map(lambda name: verified_source(name, keyring)[0], missing.values())
            for short, archive in zip(missing, archives):
                upstream_licenses(archive, notices / short)
    manifest = notices / "DEPENDENCIES.json"
    manifest.write_text(json.dumps(packages, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    shutil.copy2(manifest, output)
    print(f"Mapped {sum(len(p['files']) for p in packages.values())} DLLs to {len(packages)} packages")


if __name__ == "__main__":
    collect(Path(sys.argv[1]), Path("out/portable"), Path("out/sources"))
