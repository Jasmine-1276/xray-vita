"""Shows who holds memory, from a file the PC test wrote:
who_holds.py game_pc FILE [new] [FUNCTION]   (new: only what was added since the mark; FUNCTION: only below it)"""
import collections, re, subprocess, sys
exe, path, *rest = sys.argv[1:]
new = 'new' in rest; below = next((r for r in rest if r != 'new'), None)
rows = [l.split() for l in open(path)][1:]
addresses = sorted({a for r in rows for a in r[4:]})
out = subprocess.run(['addr2line', '-f', '-C', '-s', '-e', exe], input='\n'.join(hex(int(a, 16) - 1) for a in addresses),
                     capture_output=True, text=True).stdout.split('\n')
name = {a: re.sub(r'\(.*', '', re.sub(r'<.*>', '<>', out[2 * i])) + ' ' + re.sub(r' \(disc.*', '', out[2 * i + 1]) for i, a in enumerate(addresses)}
plumbing = re.compile(r'^(void\* |\S* )?(std::|__gnu|xr_new|xr_alloc|xr_realloc|xr_malloc|xalloc|xrMemory|operator new|\(anonymous|doug|smem_|xr_vector|_M_|construct|allocate)|alloc_traits|stl_|_stl_ext|xrMemory|vector.tcc|new_alloc|alloc_track')
total = count = 0; own = collections.Counter(); number = collections.Counter(); through = collections.Counter()
for r in rows:
    size, n = int(r[2 if new else 0]), int(r[3 if new else 1])
    if not size: continue
    names = [name[a] for a in r[4:]]
    if below and not any(below in x for x in names): continue
    total += size; count += n
    useful = [x for x in names if not plumbing.search(x)] or names[-1:]
    own[useful[0]] += size; number[useful[0]] += n
    for x in set(useful): through[x] += size
print(f'{total/1e6:.1f} MB in {count} blocks')
print('\nallocated by'); [print(f'{b/1e6:8.2f} MB {number[k]:8d}  {k}') for k, b in own.most_common(40)]
print('\nincluding everything below'); [print(f'{b/1e6:8.2f} MB  {k}') for k, b in through.most_common(60)]
