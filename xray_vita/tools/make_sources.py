"""Writes sources.cmake: the files each library is built from, according to the original
Visual Studio projects (Release), minus what the port replaces. Run from xray_vita with the
folder of the original 'trunk' as argument."""
import os
import re
import sys

trunk = sys.argv[1]
PROJECTS = {  # library: (project file, config, folder of the sources)
    "xr_3da": ("xr_3da/XR_3DA.vcproj", "xr_3da"),
    "xrRender_R1": ("xr_3da/xrRender_R1/xrRender_R1.vcproj", "xr_3da/xrRender_R1"),
    "xrGame": ("xr_3da/xrGame/xrGame.vcproj", "xr_3da/xrGame"),
    "xrLua": ("xrLua/xrLua.vcproj", "xrLua"),
    "xrNetServer": ("xrNetServer/xrNetServer.vcproj", "xrNetServer"),
    "xrSound": ("xrSound/xrSound.vcproj", "xrSound"),
    "xrParticles": ("xrParticles/xrParticles.vcproj", "xrParticles"),
    "xrXMLParser": ("xrXMLParser/xrXMLParser.vcproj", "xrXMLParser"),
    "xrODE": ("xrODE/contrib/msvc7/ode_default/default.vcproj", "xrODE/contrib/msvc7/ode_default"),
}
SKIP = [line.split("#")[0].strip() for line in open("tools/not_built.txt")]
SKIP = [re.compile(s.replace(".", r"\.").replace("*", ".*") + "$", re.I) for s in SKIP if s]


def real(path):
    """The path with the case the files have on disk, or None."""
    out = "engine"
    for part in os.path.normpath(path).replace("\\", "/").split("/"):
        hit = [n for n in (os.listdir(out) if os.path.isdir(out) else []) if n.lower() == part.lower()]
        if not hit:
            return None
        out += "/" + (part if part in hit else hit[0])
    return out


lines = []
for lib, (project, folder) in PROJECTS.items():
    text = open(os.path.join(trunk, project), encoding="latin-1").read()
    files, missing, skipped = [], [], 0
    for block in re.findall(r"<File\s.*?</File>", text, re.S):
        name = re.search(r'RelativePath="([^"]+)"', block)[1].replace("\\", "/")
        if not name.lower().endswith((".cpp", ".c", ".cxx")):
            continue
        release = re.search(r'<FileConfiguration\s+Name="Release\|Win32"([^>]*)>', block)
        if release and re.search(r'ExcludedFromBuild="TRUE"', release[1], re.I):
            continue
        path = real(f"{folder}/{name}")
        wanted = os.path.normpath(f"{folder}/{name}").replace("\\", "/")
        if any(s.match(wanted) for s in SKIP):
            skipped += 1
        elif path:
            files.append(path)
        else:
            missing.append(wanted)
    files = sorted(set(files), key=str.lower)
    print(f"{lib}: {len(files)} files, {skipped} replaced or left out" + (f", not found: {missing}" if missing else ""))
    lines += [f"set({lib}_SOURCES"] + [f"  \"{f}\"" for f in files] + [")"]
open("sources.cmake", "w", newline="\n").write("# Written by tools/make_sources.py\n" + "\n".join(lines) + "\n")
