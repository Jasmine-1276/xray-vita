"""Translates the engine's Direct3D 9 shaders for the GL layer (platform/src/d3d9_gl.cpp).
make_shaders.py FOLDER_WITH_HLSL OUT_FOLDER        (Windows: uses its d3dcompiler_47.dll)
The game writes the HLSL files it misses into its shaders/ folder. Each becomes NAME.shd:
"XRSH", size of the constant table, the table as Direct3D has it, then text that is both GLSL and Cg
(the layer puts a few defines in front of it)."""
import ctypes, glob, os, re, struct, sys


class Blob(ctypes.Structure):
    pass


def blob_bytes(b):
    vt = ctypes.cast(ctypes.cast(b, ctypes.POINTER(ctypes.c_void_p))[0], ctypes.POINTER(ctypes.c_void_p))
    ptr = ctypes.WINFUNCTYPE(ctypes.c_void_p, ctypes.c_void_p)(vt[3])(b)
    size = ctypes.WINFUNCTYPE(ctypes.c_size_t, ctypes.c_void_p)(vt[4])(b)
    data = ctypes.string_at(ptr, size)
    ctypes.WINFUNCTYPE(ctypes.c_ulong, ctypes.c_void_p)(vt[2])(b)
    return data


def compile_hlsl(text, entry, profile):
    d3d = ctypes.WinDLL('d3dcompiler_47.dll')
    code, errors = ctypes.c_void_p(), ctypes.c_void_p()
    # row-major matrices, backwards compatible language
    hr = d3d.D3DCompile(text, ctypes.c_size_t(len(text)), None, None, None, entry.encode(), profile.encode(),
                        (1 << 3) | (1 << 12), 0, ctypes.byref(code), ctypes.byref(errors))
    message = blob_bytes(errors).decode(errors='replace') if errors else ''
    if hr < 0:
        raise RuntimeError(message)
    return blob_bytes(code)


# opcode: name, sources
OPS = {1: ('mov', 1), 2: ('add', 2), 3: ('sub', 2), 4: ('mad', 3), 5: ('mul', 2), 6: ('rcp', 1), 7: ('rsq', 1), 8: ('dp3', 2),
       9: ('dp4', 2), 10: ('min', 2), 11: ('max', 2), 12: ('slt', 2), 13: ('sge', 2), 14: ('exp', 1), 15: ('log', 1), 16: ('lit', 1),
       17: ('dst', 2), 18: ('lrp', 3), 19: ('frc', 1), 20: ('m4x4', 2), 21: ('m4x3', 2), 22: ('m3x4', 2), 23: ('m3x3', 2), 24: ('m3x2', 2),
       31: ('dcl', 0), 32: ('pow', 2), 33: ('crs', 2), 34: ('sgn', 3), 35: ('abs', 1), 36: ('nrm', 1), 37: ('sincos', 3), 46: ('mova', 1),
       65: ('texkill', 0), 66: ('texld', 2), 80: ('cnd', 3), 81: ('def', 0), 88: ('cmp', 3), 90: ('dp2add', 3)}


def tokens(code):
    """(opcode, control, [parameter tokens]) for each instruction, and the constant table."""
    words = struct.unpack('<%dI' % (len(code) // 4), code)
    at, table, out = 1, b'', []
    while words[at] != 0xffff:
        w = words[at]; op = w & 0xffff
        if op == 0xfffe:
            n = w >> 16 & 0x7fff
            if words[at + 1] == 0x42415443:
                table = code[4 * (at + 2):4 * (at + 1 + n)]
        else:
            n = w >> 24 & 15
            out.append((op, w >> 16 & 0xff, words[at + 1:at + 1 + n]))
        at += 1 + n
    return words[0], out, table


USAGE = {0: 'position', 1: 'weight', 2: 'indices', 3: 'normal', 4: 'psize', 5: 'texcoord', 6: 'tangent', 7: 'binormal', 9: 'positiont', 10: 'color'}
SAMPLER = {2: '2D', 3: 'Cube', 4: '3D'}


def constants(table):
    """(name, set, first register, count) from the constant table."""
    _, _, _, n, info = struct.unpack_from('<5I', table)
    out = []
    for i in range(n):
        name, kind, reg, count = struct.unpack_from('<I3H', table, info + 20 * i)
        out.append((table[name:table.index(b'\0', name)].decode(), kind, reg, count))
    return out


def translate(code):
    """The layer's description of a shader: header lines, then the body. In the body F4 is a vector of four and
    S4(x) one with x everywhere; inputs, outputs and constants are variables the layer declares."""
    version, ops, table = tokens(code)
    vertex = version >> 16 == 0xfffe
    const = 'vc' if vertex else 'pc'
    defs = {p[0] & 0x7ff: struct.unpack('<4f', struct.pack('<4I', *p[1:])) for op, _, p in ops if op == 81}
    head, body, temps, outs, used, address = [], [], set(), set(), [0], set()

    def number(x):
        t = repr(round(x, 9)) if abs(x) < 1e9 else '%.9g' % x
        return t if any(c in t for c in '.en') else t + '.0'

    def register(t):
        kind, n = t >> 28 & 7 | t >> 8 & 0x18, t & 0x7ff
        return kind, n

    def source(ps, i):
        """Text of source parameter i (a vector of four) and the next index."""
        t = ps[i]; kind, n = register(t); relative = t >> 13 & 1; nxt = i + 1
        if kind == 0: temps.add(n); name = f'r{n}'
        elif kind == 1: name = f'v{n}'
        elif kind == 2:
            if relative:
                a = ps[i + 1]; comp = 'xyzw'[a >> 16 & 3]; nxt = i + 2
                address.add(comp); name = f'{const}[a0{comp} + {n}]'
            elif n in defs: name = f'k{n}'
            else: used[0] = max(used[0], n + 1); name = f'{const}[{n}]'
        elif kind == 3: name = f't{n}'
        elif kind == 10: name = f's{n}'
        else: raise RuntimeError(f'source register kind {kind}')
        swizzle = ''.join('xyzw'[t >> 16 + 2 * k & 3] for k in range(4))
        if kind != 10 and swizzle != 'xyzw': name += '.' + swizzle
        modifier = t >> 24 & 15
        if modifier == 1: name = f'(-{name})'
        elif modifier == 11: name = f'abs({name})'
        elif modifier == 12: name = f'(-abs({name}))'
        elif modifier: raise RuntimeError(f'source modifier {modifier}')
        return name, nxt

    def target(t):
        kind, n = register(t)
        if kind == 0: temps.add(n); name = f'r{n}'
        elif kind == 4: name = ('oPos', 'oFog', 'oPts')[n]; outs.add(name)
        elif kind == 5: name = f'oD{n}'; outs.add(name)
        elif kind == 6: name = f'oT{n}'; outs.add(name)
        elif kind == 8: name = f'oC{n}'; outs.add(name)
        elif kind == 9: raise RuntimeError('writes depth')
        elif kind == 3: name = 'a0'
        else: raise RuntimeError(f'target register kind {kind}')
        mask = ''.join(c for k, c in enumerate('xyzw') if t >> 16 + k & 1)
        return name, mask, t >> 20 & 1, kind == 3 and vertex

    for op, control, p in ops:
        name = OPS[op][0]
        if name == 'def': continue
        if name == 'dcl':
            kind, n = register(p[1])
            if kind == 10: head.append(f'sampler {n} {SAMPLER[p[0] >> 27 & 15]}')
            elif vertex: head.append(f'in {USAGE[p[0] & 31]}{p[0] >> 16 & 15} v{n}')
            else: head.append(f'in {"t" if kind == 3 else "v"}{n}')
            continue
        if name == 'texkill':
            kind, n = register(p[0]); what = f'{"t" if kind == 3 else "r"}{n}'
            body.append(f'if ({what}.x < 0.0 || {what}.y < 0.0 || {what}.z < 0.0) discard;'); continue
        dst, mask, saturate, is_address = target(p[0])
        src, at = [], 1
        while at < len(p) and len(src) < OPS[op][1]:
            text, at = source(p, at); src.append(text)
        a, b, c = (src + [None] * 3)[:3]
        if is_address:
            if name not in ('mova', 'mov'): raise RuntimeError('address from ' + name)
            for comp in mask:
                address.add(comp); body.append(f'a0{comp} = int(floor(({a}).{comp} + 0.5));')
            continue
        e = {'mov': '{a}', 'add': '{a} + {b}', 'sub': '{a} - {b}', 'mad': '{a} * {b} + {c}', 'mul': '{a} * {b}',
             'rcp': 'S4(1.0 / ({a}).x)', 'rsq': 'S4(1.0 / sqrt(abs(({a}).x)))', 'dp3': 'S4(dot(({a}).xyz, ({b}).xyz))',
             'dp4': 'S4(dot({a}, {b}))', 'min': 'min({a}, {b})', 'max': 'max({a}, {b})', 'slt': 'F4(LESS({a}, {b}))',
             'sge': 'F4(S4(1.0) - F4(LESS({a}, {b})))', 'exp': 'S4(exp2(({a}).x))', 'log': 'S4(log2(abs(({a}).x)))',
             'lrp': 'mix({c}, {b}, {a})', 'frc': 'fract({a})', 'pow': 'S4(pow(abs(({a}).x), ({b}).x))', 'abs': 'abs({a})',
             'nrm': '{a} * S4(1.0 / sqrt(max(dot(({a}).xyz, ({a}).xyz), 1e-12)))',
             'dp2add': 'S4(dot(({a}).xy, ({b}).xy) + ({c}).x)',
             'cmp': 'mix({b}, {c}, F4(LESS({a}, S4(0.0))))'}.get(name)
        if name == 'texld':
            unit = int(b[1:]); form = {2: '2D', 3: 'Cube', 4: '3D'}[next(q[0] >> 27 & 15 for o, _, q in ops if o == 31 and register(q[1]) == (10, unit))]
            coords = f'({a}).xy' if form == '2D' else f'({a}).xyz'
            if control == 1: coords = f'({a}).xy / ({a}).w'
            elif control: raise RuntimeError('biased texture read')
            text = f'TEX{form}({b}, {coords})'
        elif name == 'sincos':
            text = f'F4(cos(({a}).x), sin(({a}).x), 0.0, 0.0)'
        elif name == 'crs': text = f'F4(cross(({a}).xyz, ({b}).xyz), 0.0)'
        elif e is None: raise RuntimeError('no translation for ' + name)
        else: text = e.format(a=a, b=b, c=c)
        if saturate: text = f'clamp({text}, 0.0, 1.0)'
        if dst in ('oFog', 'oPts'): mask = 'x'
        body.append(f'{dst} = {text};' if len(mask) == 4 else f'{dst}.{mask} = ({text}).{mask};')
    for _, kind, reg, count in constants(table):
        if kind == 2: used[0] = max(used[0], reg + count)
    declare = [f'F4 r{n} = S4(0.0);' for n in sorted(temps)]
    declare += [f'F4 k{n} = F4({", ".join(map(number, v))});' for n, v in sorted(defs.items())]
    declare += [f'int a0{comp} = 0;' for comp in sorted(address)]
    head += [f'constants {used[0]}'] + [f'out {o}' for o in sorted(outs)]
    return '\n'.join(['vertex' if vertex else 'pixel'] + head + ['body'] + declare + body) + '\n', table


if __name__ == '__main__':
    src, dst = sys.argv[1:3]
    os.makedirs(dst, exist_ok=True)
    done = bad = 0
    for path in sorted(glob.glob(os.path.join(src, '*.hlsl'))):
        name = os.path.splitext(os.path.basename(path))[0]
        text = open(path, 'rb').read()
        profile, entry = text.split(b'\n', 1)[0].decode().split()[1:3]
        try:
            body, table = translate(compile_hlsl(text, entry, 'vs_2_0' if profile[0] == 'v' else 'ps_2_0'))
        except RuntimeError as e:
            print(name, profile, entry, str(e)[:600]); bad += 1; continue
        table += bytes(-len(table) % 4)
        with open(os.path.join(dst, name + '.shd'), 'wb') as f:
            f.write(b'XRSH' + struct.pack('<I', len(table)) + table + body.encode())
        done += 1
    print(f'{done} shaders translated, {bad} not')
    sys.exit(bool(bad))
