"""Makes shaders/programs.txt, the programs the game builds while a level loads (platform/src/d3d9_gl.cpp).

make_programs.py OUT LIST... LOG...
  LIST: userdata/programs.txt of a run: the programs that were drawn with
  LOG:  a run of the PC test with "passes" or "passes models" in its scene: the passes of all shaders that were loaded
Every program that was drawn with is kept. A pass that was not (a model far away, a scope nobody looked through) is added
with the vertex formats its vertex shader was seen with, or those of the shaders for the same things: models of its kind
(_0 to _2), or with another light (_point, _spot).
"""
import collections
import re
import sys

SEED, MASK = 14695981039346656037, (1 << 64) - 1
VIEWS = ("editor", "null")  # not the game's: test shapes


def fnv(h, *words):
    for w in words:
        h = ((h ^ w) * 1099511628211) & MASK
    return h


class Program:
    """vs, ps: hashes of the shaders' texts. state: mode, alpha test, fog, projected, dither, sun. stages: without a pixel shader."""

    def __init__(self, vs, ps, state, stages, elements):
        self.vs, self.ps, self.state, self.stages, self.elements = vs, ps, state, stages, elements

    def key(self):
        mode, *added = self.state
        kind = fnv(SEED, *(e for stage in self.elements for e in stage[1:]))
        fixed = fnv(SEED, *(w for stage in self.stages for w in stage))
        return fnv(fnv(SEED, *added), self.ps or fixed, mode or self.vs, kind, int(self.ps != 0))

    def line(self):
        words = [*self.state, len(self.stages), *(w for s in self.stages for w in s), len(self.elements), *(w for e in self.elements for w in e)]
        return "%016x %016x %016x " % (self.key(), self.vs, self.ps) + " ".join("%x" % w for w in words)

    @staticmethod
    def read(line):
        n = [int(w, 16) for w in line.split()]
        stages = [tuple(n[10 + i * 8:18 + i * 8]) for i in range(n[9])]
        at = 10 + n[9] * 8
        elements = tuple(tuple(n[at + 1 + i * 4:at + 5 + i * 4]) for i in range(n[at]))
        p = Program(n[1], n[2], tuple(n[3:9]), stages, elements)
        assert p.key() == n[0] and p.line() == line.strip(), line
        return p


def main():
    out, *files = sys.argv[1:]
    programs, passes, names = {}, {}, {}
    for name in files:
        for line in open(name, encoding="latin-1"):
            if re.match(r"[0-9a-f]{16} [0-9a-f]{16} [0-9a-f]{16} ", line):
                p = Program.read(line)
                programs[p.key()] = p
                continue
            m = re.search(r"\[pass\] (\w+) (\w+) (\w+) (\w+) (\w+): kind (\d), pass (\d), (.*), (.*), (.*)", line)
            if m:
                vs, ps, *state = (int(m[i], 16) for i in range(1, 6))
                passes[vs, ps, tuple(state)] = m[8], m[9]
                names[vs] = m[8]
    drawn = len(programs)
    formats, kinds = collections.defaultdict(set), collections.defaultdict(set)
    kind = lambda vs: re.sub(r"^model_.*(_[012])$", r"model\1", re.sub(r"_(point|spot)(?=_\d$|$)", "", names.get(vs, "?")))
    for p in programs.values():
        if p.vs:
            formats[p.vs].add(p.elements)
            kinds[kind(p.vs)].add(p.elements)
    for (vs, ps, state), (v, f) in sorted(passes.items(), key=lambda x: x[1]):
        if not vs or not ps or v in VIEWS:
            continue
        have = formats[vs] or kinds[kind(vs)]
        for elements in have:
            p = Program(vs, ps, (0, *state, 0, 0), [], elements)
            if p.key() not in programs:
                print("not drawn with:", v, f, "alpha %x fog %x projected %x" % state, "elements:", len(elements))
            programs.setdefault(p.key(), p)
        if not have:
            print("left out, vertex format unknown:", v, f)
    with open(out, "w", newline="\n") as f:
        f.write("".join(sorted(p.line() + "\n" for p in programs.values())))
    for k, v in sorted(kinds.items()):
        if len(v) > 1:
            print(k, "has", len(v), "vertex formats")
    print(drawn, "programs drawn with,", len(programs), "in the list")


main()
