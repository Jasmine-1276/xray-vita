"""edit.py FILE <<< python list of (old, new): exact replacements that keep the encoding and
line ends of engine files. Each old text must occur once, or (old, new, count)."""
import sys
for_file = sys.argv[1]
raw = open(for_file, encoding="latin-1", newline="").read()
crlf = "\r\n" in raw
s = raw.replace("\r\n", "\n")
for e in eval(sys.stdin.read()):
    n = s.count(e[0])
    if n != (e[2] if len(e) > 2 else 1):
        print(f"{for_file}: {n} matches for {e[0][:70]!r}")
        continue
    s = s.replace(e[0], e[1])
open(for_file, "w", encoding="latin-1", newline="").write(s.replace("\n", "\r\n") if crlf else s)
