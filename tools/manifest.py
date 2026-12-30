#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Writes manifest.json with the origin and SHA-256 of every file, and the ZIP.
  manifest.py <stage> <version> <commit> <modified or empty> <image> <zip>"""
import hashlib, json, subprocess, sys, zipfile
from pathlib import Path
stage, version, commit, modified, image, target = Path(sys.argv[1]), *sys.argv[2:6], Path(sys.argv[6])
root = stage / "switch" / "PS3NX2"
def run(*cmd):
    try: return subprocess.run(cmd, capture_output=True, text=True, check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError): return ""
def digest(p): return hashlib.sha256(p.read_bytes()).hexdigest()
modules = {}
for line in run("git", "submodule", "status").splitlines():
    part = line.lstrip("+-U ").split()
    modules[part[1]] = part[0]
nro = root / "PS3NX2.nro"
manifest = {
    "name": "PS3NX2", "version": version, "commit": commit, "modified_sources": bool(modified),
    "installable": nro.is_file(), "date": run("git", "show", "-s", "--format=%cI", "HEAD"),
    "dependencies": modules,
    "toolchain": {"image": image, "id": run("docker", "image", "inspect", "--format", "{{.Id}}", image)} if nro.is_file() else None,
    "shaders": len(list((root / "shaders").glob("*.dksh"))) if (root / "shaders").is_dir() else 0,
    "files": {p.relative_to(root).as_posix(): digest(p) for p in sorted(root.rglob("*")) if p.is_file()},
}
(root / "manifest.json").write_text(json.dumps(manifest, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
target.parent.mkdir(parents=True, exist_ok=True)
part = target.with_suffix(".part")
with zipfile.ZipFile(part, "w", zipfile.ZIP_DEFLATED) as z:
    for p in sorted(stage.glob("switch/**/*")): # empty folders too: dev_hdd0 and friends
        info = zipfile.ZipInfo(p.relative_to(stage).as_posix() + ("/" if p.is_dir() else ""), (2026, 1, 1, 0, 0, 0))
        info.external_attr = (0o755 if p.is_dir() else 0o644) << 16
        info.compress_type = zipfile.ZIP_DEFLATED
        z.writestr(info, b"" if p.is_dir() else p.read_bytes())
with zipfile.ZipFile(part) as z:
    assert z.testzip() is None
part.replace(target)
Path(str(target) + ".sha256").write_text(f"{digest(target)}  {target.name}\n")
print(f"{len(manifest['files'])} files, {target.stat().st_size} bytes, SHA-256 {digest(target)}")
