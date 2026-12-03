#!/usr/bin/env python3
"""Download and extract the -dev packages needed to compile GTK3/WebKit code
into the local sysroot (no root access on this machine)."""
import os
import re
import subprocess
import sys

ROOT = "/tmp/opencode/tools/sysroot"
CACHE = "/tmp/opencode/wk"
os.makedirs(CACHE, exist_ok=True)


def deps(pkg):
    try:
        out = subprocess.check_output(["apt-cache", "show", pkg], text=True, stderr=subprocess.DEVNULL)
    except subprocess.CalledProcessError:
        return []
    result = []
    for line in out.splitlines():
        if line.startswith("Depends:") or line.startswith("Pre-Depends:"):
            for part in line.split(":", 1)[1].split(","):
                name = part.strip().split("|")[0].strip()
                name = re.sub(r"\(.*?\)", "", name).strip()
                name = name.split(":")[0].strip()
                if name:
                    result.append(name)
    return result


def wanted(name):
    return (name.endswith("-dev")
            or name.startswith("gir1.2-")
            or name in {"wayland-protocols", "pkg-config", "libgtk-3-common",
                        "libatk1.0-data", "libpango-1.0-0", "libcairo2",
                        "libgdk-pixbuf2.0-0", "libglib2.0-0", "libgtk-3-0",
                        "libatk1.0-0", "libatk-bridge2.0-0", "libepoxy0",
                        "libfribidi0", "libharfbuzz0b", "libxkbcommon0",
                        "libwayland-client0", "libwayland-cursor0",
                        "libwayland-egl1", "libwayland-server0"})


queue = ["libwebkit2gtk-4.0-dev"]
seen = set()
selected = []
while queue:
    pkg = queue.pop(0)
    if pkg in seen:
        continue
    seen.add(pkg)
    if wanted(pkg):
        selected.append(pkg)
        for dep in deps(pkg):
            if dep not in seen and wanted(dep):
                queue.append(dep)

print("Packages:", len(selected))
for pkg in selected:
    files = [f for f in os.listdir(CACHE) if f.startswith(pkg.replace(":", "%3a") + "_")]
    if files:
        continue
    subprocess.run(["apt-get", "download", pkg], cwd=CACHE, check=False,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

for name in sorted(os.listdir(CACHE)):
    if not name.endswith(".deb"):
        continue
    subprocess.run(["dpkg-deb", "-x", os.path.join(CACHE, name), ROOT], check=False)

print("Extracted to", ROOT)
