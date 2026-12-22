"""Map deployed DLLs to the MSYS2 packages and local sources used in this build."""
import json
import shutil
import sys
import tarfile
from pathlib import Path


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
    return {"source": filename, "files": []}


def collect(root, portable, output):
    owners = package_owners(root)
    notices = portable / "third_party"
    output.mkdir(parents=True, exist_ok=True)
    packages = {}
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
        packages[name]["files"].append(relative)
    if "mpv" not in packages or not any("qt6-base" in name for name in packages):
        raise ValueError("Missing libmpv or Qt source mapping")
    manifest = notices / "DEPENDENCIES.json"
    manifest.write_text(json.dumps(packages, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    shutil.copy2(manifest, output)
    print(f"Mapped {sum(len(p['files']) for p in packages.values())} DLLs to {len(packages)} packages")


if __name__ == "__main__":
    collect(Path(sys.argv[1]), Path("out/portable"), Path("out/sources"))
