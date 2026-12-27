"""Packs compiled shaders into app/shaders.bin, which goes into the VPK (platform/src/d3d9_gl.cpp reads it).

pack_shaders.py OUT FOLDER...
  FOLDER: ux0:data/xray_game/shader_pack of a console or of Vita3K after a run. The game writes every shader it builds there, if that
  folder exists. A shader that is in several folders has to be the same in all of them.
"""
import os
import struct
import sys

VERSION = 5  # vitaGL's SHADER_CACHE_MAGIC
shaders = {}
for folder in sys.argv[2:]:
    for name in sorted(os.listdir(folder)):
        if not name.endswith(".gxp"):
            continue
        data = open(os.path.join(folder, name), "rb").read()
        if b"GXP\0" not in data[:4096]:
            sys.exit(name + " is no compiled shader")
        key = int(name[:16], 16)
        if shaders.setdefault(key, data) != data:
            sys.exit(name + " differs between the folders")
at = 16 + 16 * len(shaders)
head, body = b"XRSP" + struct.pack("<III", VERSION, len(shaders), 0), b""
for key in sorted(shaders):
    data = shaders[key]
    head += struct.pack("<QII", key, at + len(body), len(data))
    body += data + bytes(-len(data) % 4)
open(sys.argv[1], "wb").write(head + body)
print(len(shaders), "shaders,", len(head + body), "bytes")
