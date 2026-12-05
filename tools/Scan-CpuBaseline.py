"""Instruction scan: does an exe/dll use anything beyond x86-64-v2? (GitHub issue #4)

x86-64-v2 = SSE..SSE4.2, SSSE3, POPCNT, CMPXCHG16B, LAHF/SAHF. Everything newer is
reported: any VEX/EVEX instruction (AVX, AVX2, FMA, F16C, AVX-512), BMI1/BMI2,
LZCNT, MOVBE, ADX. TZCNT is reported separately: compilers emit it as "rep bsf"
for x86-64 (it runs as BSF on older CPUs and gives the same result for a non-zero
input), so it is fine unless the code relies on TZCNT(0) = 64.

Hits are grouped by function (names from the PDB via llvm-symbolizer) so code that
checks the CPU at run time before using AVX2 (SDL's blitters, the MSVC STL's
vector algorithms) can be told apart from code compiled for AVX2.

  python tools/Scan-CpuBaseline.py <file.exe|dll> ... [--json out.json]
"""
import argparse
import collections
import json
import re
import subprocess
import sys
from pathlib import Path

LLVM = Path('C:/Program Files/LLVM/bin')
BMI = {'andn', 'bextr', 'blsi', 'blsmsk', 'blsr', 'bzhi', 'mulx', 'pdep', 'pext', 'rorx', 'sarx', 'shlx', 'shrx'}
OTHER = {'lzcnt': 'LZCNT', 'movbe': 'MOVBE', 'adcx': 'ADX', 'adox': 'ADX'}
# Objects whose AVX/AVX2 code only runs after a CPU check at run time.
DISPATCHED = {
    'vector_algorithms.obj': 'MSVC STL vectorized algorithms (msvcprt.lib): AVX2 paths only after the '
                             '__isa_available check, as in every program built with this STL',
}
LINE = re.compile(r'^\s*([0-9a-f]+):\s+((?:[0-9a-f]{2} )+)\s*(\S+)\s*(.*)$')


def classify(mnemonic, operands, raw):
    m = mnemonic.lower()
    # AT&T mnemonics carry an operand-size suffix (shlxq, lzcntl, movbew, tzcntq).
    if m not in BMI and m not in OTHER and m != 'tzcnt' and m[-1:] in ('b', 'w', 'l', 'q'):
        if m[:-1] in BMI or m[:-1] in OTHER or m[:-1] == 'tzcnt':
            m = m[:-1]
    if m in BMI:
        return 'BMI'
    if m in OTHER:
        return OTHER[m]
    if m == 'tzcnt':
        return 'TZCNT (rep bsf)'
    first = raw[0]
    # VEX (C4/C5) or EVEX (62) prefixed SIMD: AVX family. Mnemonics start with v (or k-mask ops).
    if (m.startswith('v') and m not in ('verr', 'verw')) or re.match(r'k(mov|and|or|xor|not|shift|test|add|unpck)', m):
        if '%zmm' in operands or re.search(r'%k[0-7]', operands) or first == '62':
            return 'AVX-512'
        if m.startswith(('vfmadd', 'vfmsub', 'vfnmadd', 'vfnmsub')):
            return 'FMA'
        if m in ('vcvtph2ps', 'vcvtps2ph'):
            return 'F16C'
        if '%ymm' in operands and (m.startswith(('vp', 'vinserti', 'vextracti', 'vperm2i', 'vbroadcasti'))
                                   or m in ('vpbroadcastq', 'vpbroadcastd', 'vpbroadcastw', 'vpbroadcastb')):
            return 'AVX2'
        if m.startswith(('vpbroadcast', 'vpgather', 'vgather', 'vpmaskmov', 'vpsllv', 'vpsrlv', 'vpsrav', 'vpblendd',
                         'vperm2i128', 'vpermd', 'vpermq', 'vpermps', 'vpermpd', 'vbroadcasti128', 'vinserti128',
                         'vextracti128')):
            return 'AVX2'
        return 'AVX'
    return None


def scan(path):
    out = subprocess.run([str(LLVM/'llvm-objdump.exe'), '-d', str(path)], capture_output=True, text=True,
                         errors='replace').stdout
    hits = []
    for line in out.splitlines():
        m = LINE.match(line)
        if not m:
            continue
        addr, raw, mnem, ops = m.groups()
        raw = raw.split()
        # skip prefixes in the mnemonic column (rep, lock, ...)
        if mnem in ('rep', 'repe', 'repne', 'lock', 'data16', 'cs', 'ds', 'es', 'fs', 'gs', 'ss', 'rex64') and ops:
            parts = ops.split(None, 1)
            mnem, ops = parts[0], parts[1] if len(parts) > 1 else ''
        kind = classify(mnem, ops, raw)
        if kind:
            hits.append((int(addr, 16), kind, mnem))
    return hits


def symbolize_map(map_path, addrs):
    """Symbol and defining object (lib:object) for addresses, from an lld-link /MAP file."""
    syms = []
    for line in Path(map_path).read_text(errors='replace').splitlines():
        m = re.match(r'^\s*[0-9a-f]{4}:[0-9a-f]{8}\s+(\S+)\s+([0-9a-f]{16})\s+(.*)$', line)
        if m:
            syms.append((int(m[2], 16), m[1], m[3].strip()))
    syms.sort()
    import bisect
    keys = [s[0] for s in syms]
    names = {}
    for a in addrs:
        i = bisect.bisect_right(keys, a) - 1
        names[a] = f'{syms[i][1]}  [{syms[i][2].split("/")[-1]}]' if i >= 0 else '??'
    return names


def symbolize(path, addrs, map_path=None):
    """Function names for addresses: the linker map when there is one, else the PDB."""
    if not addrs:
        return {}
    map_path = map_path or (Path(path).with_suffix('.map') if Path(path).with_suffix('.map').exists() else None)
    if map_path:
        return symbolize_map(map_path, addrs)
    text = '\n'.join(hex(a) for a in addrs) + '\n'
    r = subprocess.run([str(LLVM/'llvm-symbolizer.exe'), '--obj=' + str(path), '--functions=linkage', '--demangle',
                        '--no-inlines', '--output-style=GNU'], input=text, capture_output=True, text=True)
    lines = r.stdout.splitlines()
    names = {}
    for a, i in zip(addrs, range(0, len(lines), 2)):
        names[a] = lines[i] if i < len(lines) else '??'
    return names


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('files', nargs='+', type=Path)
    ap.add_argument('--json', type=Path)
    ap.add_argument('--max-functions', type=int, default=25)
    a = ap.parse_args()
    report = {}
    for f in a.files:
        hits = scan(f)
        counts = collections.Counter(k for _, k, _ in hits)
        # one address per function is enough to name it; symbolize the first hit per 64-byte line
        by_addr = sorted({h[0] for h in hits if h[1] != 'TZCNT (rep bsf)'})
        names = symbolize(f, by_addr)
        funcs = collections.defaultdict(collections.Counter)
        for addr, kind, mnem in hits:
            if kind == 'TZCNT (rep bsf)':
                continue
            funcs[names.get(addr, '??')][kind] += 1
        dispatched = collections.Counter()
        unconditional = collections.Counter()
        for n, c in funcs.items():
            obj = re.search(r'\[(?:[^:\]]*:)?([^\]]+)\]$', n)
            # SDL's AVX2 blitters (Linux .so names; SDL picks them only when SDL_HasAVX2()).
            sdl = re.match(r'Blit\w*AVX2\b', n)
            (dispatched if (obj and obj[1] in DISPATCHED) or sdl else unconditional).update(c)
        report[str(f)] = {'counts': dict(counts), 'runtime_dispatched': dict(dispatched),
                          'not_known_dispatched': dict(unconditional),
                          'functions': {n: dict(c) for n, c in sorted(funcs.items(), key=lambda x: -sum(x[1].values()))}}
        print(f'== {f}')
        if not counts:
            print('   nothing beyond x86-64-v2')
        for k, n in sorted(counts.items()):
            print(f'   {k:16s} {n}')
        if funcs:
            print(f'   in run-time dispatched code: {sum(dispatched.values())} {dict(dispatched)}; '
                  f'elsewhere: {sum(unconditional.values())} {dict(unconditional)}')
        for n, c in list(report[str(f)]['functions'].items())[:a.max_functions]:
            print(f'     {sum(c.values()):6d}  {n[:150]}  {dict(c)}')
        if len(funcs) > a.max_functions:
            print(f'     ... {len(funcs) - a.max_functions} more functions')
    if a.json:
        a.json.write_text(json.dumps(report, indent=1))


if __name__ == '__main__':
    main()
