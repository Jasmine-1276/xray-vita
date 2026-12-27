"""Makes the engine's #include lines work on a case-sensitive system: '\\' becomes '/' and
names get the case of the file on disk. Run from xray_vita. Prints includes it cannot find."""
import collections
import os
import re
import sys

ROOT = "engine"
SEARCH = ["engine/xrCore", "engine", "engine/xr_3da", "engine/xr_3da/xrGame", "engine/xr_3da/xrRender", "engine/xr_3da/xrRender_R1", "engine/xr_3da/blenders", "engine/sdk", "engine/sdk/luabind",
          "engine/sdk/loki", "engine/xrODE/include", "platform/include", "engine/xrODE/ode/src", "engine/xrLua/src"]
EXT = (".h", ".cpp", ".c", ".hpp", ".inl", ".cxx", ".ipp")
listing = {}


def names(folder):
    if folder not in listing:
        try:
            listing[folder] = {n.lower(): n for n in sorted(os.listdir(folder))}
        except OSError:
            listing[folder] = {}
    return listing[folder]


def resolve(folder, path):
    out = []
    for part in path.split("/"):
        if part in (".", ".."):
            real = part
        else:
            real = names(os.path.normpath(folder)).get(part.lower())
            if real is None:
                return None
        out.append(real)
        folder = os.path.join(folder, real)
    return "/".join(out) if os.path.isfile(folder) else None


pattern = re.compile(r'^(\s*#\s*include\s*)(["<])([^">\r\n]+)([">])', re.M)
missing, changed = collections.defaultdict(list), 0
for base, dirs, files in os.walk(ROOT):
    for name in files:
        if not name.lower().endswith(EXT):
            continue
        file = os.path.join(base, name)
        text = open(file, encoding="latin-1", newline="").read()

        def fix(m):
            path = re.sub("/+", "/", m[3].strip().replace("\\", "/"))
            for folder in ([base] if m[2] == '"' else []) + SEARCH:
                found = resolve(folder, path)
                if found:
                    return m[1] + m[2] + found + m[4]
            if m[2] == '"':
                missing[path].append(os.path.relpath(file, ROOT).replace("\\", "/"))
            return m[1] + m[2] + path + m[4]

        new = pattern.sub(fix, text)
        if new != text:
            changed += 1
            open(file, "w", encoding="latin-1", newline="").write(new)
print(changed, "files changed")
for path, users in sorted(missing.items(), key=lambda i: -len(i[1])):
    print(f"{path}: {len(users)}x, {users[0]}")
