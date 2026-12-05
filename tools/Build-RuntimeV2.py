"""Rebuild the shipped 0.9 runtime cohort for the x86-64-v2 CPU baseline (GitHub issue #4).

The 0.9.0 runtime DLLs were compiled with -march=x86-64-v3 (AVX2, BMI1/2, LZCNT,
MOVBE, FMA), so they crash (or, with LZCNT, silently compute wrong results) on
CPUs before Haswell. This rebuilds every compiled object that goes into the
shipped cohort with -march=x86-64-v2 (SSE4.2 + POPCNT, no AVX) and nothing
else changed:

  rexruntime.dll    out/xma-latency-runtime-20261128 (9B1AA073, pinned 5A5C5B01 after scrubbing)
                    = frozen 0.9.0 objects + local SDK UI objects + the stage overlays
                    (spatial filters, timer queue, clock, aspect video, wmapro_flush
                    raw-XMA decoder, XMA start latency)
  rexgpu-xenos.dll  out/spatial-filters-20261028 (A8EA65AF, as shipped in 0.9.0)
  TracyClient.dll   frozen 0.9.0 tree (801A0E4D, as shipped in 0.9.0)
  static libraries  every .lib those links (and outrun.exe) take from the local SDK:
                    SDL3-static, fmt, spdlog, libavcodec, libavutil, xxhash, volk,
                    SPIRV-Tools, glslang, snappy, ...

Each object is compiled from exactly the source and command recorded for it:
the stage's own compile .rsp (overlay objects, which compile the stage's patched
source copies) or the CMake/Ninja edge of the tree that built it (frozen
rexglue-sdk-0.9.0 tree or out/dependencies/rexglue-sdk). Before the v2 compile,
the same command is run unchanged (x86-64-v3) and the result must equal the
object that was linked into the shipped DLL / library apart from the COFF time
stamp. That proves the sources and flags are the shipped ones, so the only
difference in the v2 cohort is the -march switch. The links reuse the shipped
link command lines with the objects and libraries swapped.

Sources that changed after their object was built (the frozen tree got the
Perfect Dark / Hexic SDK commit 2233e97 on 8 October, after OutRun's objects
were built) are taken from --source-override (files recovered from git, see
SOURCE_OVERRIDES); they too must pass the unchanged-rebuild check.

Never writes into the frozen tree, the local SDK tree or any existing stage
folder; outputs go to --out (default out/cpu-v2-20261203/runtime-v2). Needs the
x64 developer environment (HANDOFF.md), LLVM 22.1.8, VS 18 (MSVC 14.51) and the
VS 2022 MSVC 14.44 headers/libraries (the frozen tree was built with those).
"""
import argparse
import concurrent.futures as cf
import hashlib
import json
import os
import re
import shlex
import subprocess
import struct
import sys
import threading
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PROJECT = ROOT if (ROOT/'out/aspect-probe-20261029').is_dir() else ROOT.parents[1]
OUT = PROJECT/'out'
FROZEN = Path.home() / 'OneDrive' / 'Desktop' / 'rexglue-sdk-0.9.0'  # the frozen 0.9.0 SDK tree
FROZEN_BUILD = FROZEN/'out/build/win-amd64'
FROZEN_BIN = FROZEN/'out/win-amd64/Release'
LOCAL_BUILD = OUT/'dependencies/rexglue-sdk/out/build/win-amd64'
LOCAL_BIN = OUT/'dependencies/rexglue-sdk/out/win-amd64/Release'
LLVM = Path('C:/Program Files/LLVM/bin')
CLANG = {'CXX': LLVM/'clang++.exe', 'C': LLVM/'clang.exe'}
V3, V2 = '-march=x86-64-v3', '-march=x86-64-v2'

RUNTIME_STAGE = OUT/'xma-latency-runtime-20261128'
GPU_STAGE = OUT/'spatial-filters-20261028'
PARENTS = {  # unscrubbed link outputs; Make-Release scrubs/redacts them into the pinned files
    'rexruntime.dll': '9b1aa0735345486e358760df30c7b5403e9db5b412da75595b1022b3cf7e610f',
    'rexgpu-xenos.dll': 'a8ea65af0cc73993c0d957c157bc7a6d25bc4d993c9095789b24b57e9ddb2eda',
    'TracyClient.dll': '801a0e4ddc27f95f503eb9d78b5af119d194d4d1b2203633fd1ace22351a8a09',
}
# Static libraries outrun.exe links from its SDK prefix (out/sdk-frame-pacing-install,
# whose libraries are the local SDK build's, byte for byte).
APP_LIBS = ('fmt.lib', 'spdlog.lib', 'SDL3-static.lib', 'volk.lib', 'SPIRV-Tools.lib')

# The frozen tree was compiled (September 2026) against the Visual Studio 2022
# MSVC 14.44 STL headers; the local SDK tree and the stage overlays against VS 18's
# 14.51. Frozen objects only rebuild unchanged with the same headers (14.51 changes
# inlined STL code, e.g. std::find becomes a __std_find_trivial_1 call).
MSVC_NEW = os.path.normpath('Microsoft Visual Studio/18/Community/VC/Tools/MSVC/14.51.36231')
MSVC_OLD = os.path.normpath('Microsoft Visual Studio/2022/Community/VC/Tools/MSVC/14.44.35207')

# Frozen-tree sources edited after OutRun's objects were built: path relative to
# the frozen tree -> file under --source-override that rebuilds the shipped object.
SOURCE_OVERRIDES = {}
# Frozen-tree sources edited on 28-29 Sept 2026, after the 9-17 Sept objects in the
# 0.9 runtime were built (then committed as 2233e97). The 17 Sept versions are not
# in git or in any SDK copy found. --allow-newer-sources builds these objects from
# the current files instead (newer LAN/netplay and cvar code: not equivalent to
# 0.9, needs its own testing); without it the script stops.
NEWER_SOURCES = {'src/system/xsocket.cpp', 'src/kernel/xam/xam_net.cpp', 'src/core/cvar.cpp',
                 'src/kernel/xboxkrnl/xboxkrnl_io.cpp'}

sha = lambda p: hashlib.sha256(Path(p).read_bytes()).hexdigest()
norm = lambda p: str(p).replace(chr(92), '/')
key = lambda p: norm(p).lower()


def ninja_unescape(s):
    return re.sub(r'\$(.)', r'\1', s)


class NinjaTree:
    """Compile and archive edges of one CMake 'Ninja Multi-Config' Release build."""

    def __init__(self, build):
        self.build = build
        text = (build/'CMakeFiles/impl-Release.ninja').read_text(errors='replace')
        self.edges = {}
        for m in re.finditer(r'^build ((?:[^:$\n]|\$.)+?): (\S+)((?:[^|\n])*)[^\n]*\n((?:  .*\n)*)', text, re.M):
            outputs = [ninja_unescape(o) for o in re.split(r'(?<!\$) ', m[1].strip())]
            inputs = [ninja_unescape(i) for i in re.split(r'(?<!\$) ', m[3].strip()) if i]
            fields = dict(re.findall(r'^  (\w+) = (.*)$', m[4], re.M))
            for o in outputs:
                path = Path(o) if re.match(r'^[A-Za-z]:', o) else build/o
                self.edges[key(path)] = (m[2], inputs, fields)

    def has(self, path):
        return key(path) in self.edges

    def compile_args(self, obj):
        rule, inputs, fields = self.edges[key(obj)]
        lang = 'CXX' if rule.startswith('CXX_COMPILER__') else 'C' if rule.startswith('C_COMPILER__') else None
        if lang is None or len(inputs) != 1:
            raise RuntimeError(f'{obj}: unsupported edge {rule}')
        args = []
        for field in ('DEFINES', 'INCLUDES', 'FLAGS'):
            args += shlex.split(fields.get(field, ''))
        return lang, args, inputs[0], self.build

    def archive_members(self, lib):
        rule, inputs, _ = self.edges[key(lib)]
        if 'STATIC_LIBRARY_LINKER' not in rule:
            raise RuntimeError(f'{lib}: not a static library edge ({rule})')
        return [self.build/i for i in inputs]


def stage_compile(obj):
    """The compile .rsp a stage folder wrote for one of its overlay objects."""
    found = []
    for rsp in Path(obj).parent.glob('*.rsp'):
        if rsp.name.startswith('link'):
            continue
        args = shlex.split(rsp.read_text(encoding='utf-8', errors='replace'))
        if '-o' in args and key(args[args.index('-o') + 1]) == key(obj):
            found.append(args)
    if len(found) != 1:
        raise RuntimeError(f'{obj}: expected one compile .rsp, found {len(found)}')
    args = found[0]
    i = args.index('-o')
    del args[i:i + 2]
    c = args.index('-c')
    source = args[c + 1]
    del args[c:c + 2]
    lang = 'C' if source.lower().endswith('.c') else 'CXX'
    return lang, args, source, Path(obj).parent


def same_but_timestamp(a, b):
    x, y = Path(a).read_bytes(), Path(b).read_bytes()
    return len(x) == len(y) and x[:4] == y[:4] and x[8:] == y[8:]


# Toolchain set-ups an object may have been compiled with (the frozen tree was
# built over several weeks while Visual Studio was updated):
#   '14.51'      the current VS 18 environment (_MSC_VER 1951)
#   '14.44-stl'  VS 18 (_MSC_VER 1951) with the VS 2022 MSVC 14.44 STL headers
#                (as close as the installed toolsets get to the earlier VS 18 STL)
#   '14.44'      the VS 2022 MSVC 14.44 toolset (_MSC_VER 1944, compiled into e.g.
#                imgui's About window)
# Each frozen object is compiled unchanged with these in turn until one rebuilds
# it byte for byte; its v2 build uses the same one. Everything else uses '14.51'.
TOOLCHAINS = ('14.51', '14.44-stl', '14.44')


def msvc_env(toolchain='14.51'):
    if toolchain is True:
        toolchain = '14.44'
    elif toolchain is False:
        toolchain = '14.51'
    env = {k.upper(): v for k, v in os.environ.items()}
    for var in ('INCLUDE', 'LIB', 'VCTOOLSINSTALLDIR'):
        if MSVC_NEW not in env.get(var, ''):
            raise RuntimeError(f'{var} does not name {MSVC_NEW}: run in the x64 developer environment')
    if toolchain == '14.44-stl':
        for var in ('INCLUDE', 'LIB', 'EXTERNAL_INCLUDE'):
            if var in env:
                env[var] = env[var].replace(MSVC_NEW, MSVC_OLD)
    elif toolchain == '14.44':
        for var, value in env.items():
            if MSVC_NEW in value:
                env[var] = value.replace(MSVC_NEW, MSVC_OLD)
        env['VCTOOLSVERSION'] = Path(MSVC_OLD).name
    elif toolchain != '14.51':
        raise ValueError(toolchain)
    return env


def in_frozen(path):
    return key(path).startswith(key(FROZEN) + '/')


def run(cmd, log, cwd=None, env=None):
    result = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, env=env)
    if result.returncode:
        Path(log).write_text(result.stdout + result.stderr, encoding='utf-8')
        raise RuntimeError(f'{cmd[0]} failed ({result.returncode}), see {log}')
    return result


def safe_name(p):
    return re.sub(r'[^A-Za-z0-9_.-]+', '_', norm(p).split('/out/', 1)[-1])[-150:]


PCH_LOCK = threading.Lock()
PCH_DONE = {}


def v2_pch(pch, trees, out_dir):
    """A precompiled header rebuilt with -march=x86-64-v2 (clang refuses a v3 one)."""
    with PCH_LOCK:
        if key(pch) in PCH_DONE:
            return PCH_DONE[key(pch)]
        tree = next(t for t in trees if t.has(pch))
        lang, args, source, cwd = tree.compile_args(pch)
        flags = [V2 if a == V3 else norm(a) for a in args]
        target = out_dir/'pch-v2'/safe_name(pch)
        target.parent.mkdir(parents=True, exist_ok=True)
        rsp = target.with_suffix('.rsp')
        rsp.write_text(subprocess.list2cmdline(flags + ['-o', norm(target), '-c', norm(source)]), encoding='utf-8')
        run([str(CLANG[lang]), '@' + str(rsp)], target.with_suffix('.log'), cwd, msvc_env('14.51'))
        PCH_DONE[key(pch)] = norm(target)
        return norm(target)


def frozen_rel(source):
    return norm(source)[len(norm(FROZEN)) + 1:] if in_frozen(source) else None


def compile_one(job, out_dir, trees, overrides, force_v2=False):
    """Compile one object twice: unchanged (must match the linked one) and with v2."""
    obj, (lang, args, source, cwd) = job
    name = safe_name(obj)
    name = name if name.endswith('.obj') else name + '.obj'
    result = {'object': norm(obj), 'object_sha256': sha(obj), 'source': norm(source)}
    flags_v3 = [norm(a) for a in args]
    rel = frozen_rel(source)
    if rel in SOURCE_OVERRIDES:
        # Recovered source, compiled from a copy that starts with #line 1 "<frozen path>"
        # (so __FILE__ is the original path) with the original folder as a quote-include
        # directory (so its own "..." includes resolve as before).
        recovered = overrides/SOURCE_OVERRIDES[rel]
        lined = out_dir/'recovered'/rel
        lined.parent.mkdir(parents=True, exist_ok=True)
        lined.write_bytes(f'#line 1 "{norm(source)}"\n'.encode() + recovered.read_bytes())
        flags_v3 = flags_v3 + ['-iquote', norm(Path(source).parent)]
        result['source'] = norm(recovered)
        result['recovered_sha256'] = sha(recovered)
        source = lined
    n = flags_v3.count(V3)
    if n > 1 or any(a.startswith('-march=') and a != V3 for a in flags_v3):
        raise RuntimeError(f'{obj}: unexpected -march flags')
    flags_v2 = [V2 if a == V3 else v2_pch(a, trees, out_dir) if a.lower().endswith('.pch') else a for a in flags_v3]
    def build(flags, target, toolchain):
        target.parent.mkdir(parents=True, exist_ok=True)
        rsp = target.with_suffix('.rsp')
        command = subprocess.list2cmdline(flags + ['-o', norm(target), '-c', norm(source)])
        stamp = target.with_suffix('.cmd')
        # Reuse an object from an earlier, interrupted run of this script when its command is the same.
        stamped = command + ' # toolchain ' + toolchain
        if not (target.exists() and stamp.exists() and stamp.read_text(encoding='utf-8') == stamped):
            target.unlink(missing_ok=True)
            rsp.write_text(command, encoding='utf-8')
            run([str(CLANG[lang]), '@' + str(rsp)], target.with_suffix('.log'), cwd, msvc_env(toolchain))
            stamp.write_text(stamped, encoding='utf-8')

    result['v3_matches'] = False
    for toolchain in (TOOLCHAINS if in_frozen(cwd) else TOOLCHAINS[:1]):
        target = out_dir/'v3'/toolchain/name
        build(flags_v3, target, toolchain)
        if same_but_timestamp(target, obj):
            result['v3_matches'] = True
            result['toolchain'] = toolchain
            break
    if not result['v3_matches']:
        if not force_v2:
            return result
        toolchain = TOOLCHAINS[0]
        result['toolchain'] = toolchain
    target = out_dir/'v2'/name
    build(flags_v2, target, toolchain)
    result['v2_object'] = norm(target)
    result['v2_sha256'] = sha(target)
    result['had_march_v3'] = bool(n)
    return result


def pe_exports(path):
    out = subprocess.run([str(LLVM/'llvm-objdump.exe'), '-p', str(path)], capture_output=True, text=True).stdout
    return sorted(re.findall(r'^\s+(\d+)\s+0x[0-9a-f]+\s+(\S+)$', out, re.M))


def strings(path, n=6):
    return set(re.findall(rb'[\x20-\x7e]{%d,}' % n, Path(path).read_bytes()))


def xmaframes_has_flush(map_path, dll):
    """True when ff_xmaframes_decoder (FFCodec) holds the address of wmapro_flush,
    i.e. the audio-reset decoder fix (.flush = wmapro_flush) is what got linked."""
    text = Path(map_path).read_text(errors='replace')
    va = {}
    for name in ('ff_xmaframes_decoder', 'wmapro_flush'):
        found = re.findall(r'^\s*\S+\s+' + name + r'\s+([0-9a-f]{16})\s+\S*wmaprodec\S*\.obj', text, re.M)
        if len(found) != 1:
            return False
        va[name] = int(found[0], 16)
    pe = struct.unpack_from('<I', dll, 0x3C)[0]
    sections, opt_size = struct.unpack_from('<H', dll, pe + 6)[0], struct.unpack_from('<H', dll, pe + 20)[0]
    base = struct.unpack_from('<Q', dll, pe + 24 + 24)[0]
    rva = va['ff_xmaframes_decoder'] - base
    for i in range(sections):
        h = pe + 24 + opt_size + 40 * i
        vsize, vaddr, rsize, raw = struct.unpack_from('<IIII', dll, h + 8)
        if vaddr <= rva < vaddr + max(vsize, rsize):
            blob = dll[raw + rva - vaddr: raw + rva - vaddr + 0x100]
            return struct.pack('<Q', va['wmapro_flush']) in blob
    return False


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--out', type=Path, default=OUT/'cpu-v2-20261203/runtime-v2')
    ap.add_argument('--source-override', type=Path, default=OUT/'cpu-v2-20261203/frozen-sources')
    ap.add_argument('--jobs', type=int, default=12)
    ap.add_argument('--plan', action='store_true', help='only resolve the objects and their compile commands')
    ap.add_argument('--allow-newer-sources', action='store_true',
                    help='build the NEWER_SOURCES objects from the current files (provisional, not equivalent to 0.9)')
    a = ap.parse_args()
    out = a.out.resolve()
    if (out/'rexruntime.dll').exists():
        sys.exit(f'{out} already has a rexruntime.dll; use a new folder')
    if not a.plan:
        out.mkdir(parents=True, exist_ok=True)
    objs = out/'objects'
    overrides = a.source_override.resolve()
    for rel, f in SOURCE_OVERRIDES.items():
        if not (overrides/f).is_file():
            raise RuntimeError(f'recovered source for {rel} missing: {overrides/f}')

    for name, stage in (('rexruntime.dll', RUNTIME_STAGE), ('rexgpu-xenos.dll', GPU_STAGE)):
        if sha(stage/name) != PARENTS[name]:
            raise RuntimeError(f'{stage/name} is not the shipped parent')
    if sha(FROZEN_BIN/'TracyClient.dll') != PARENTS['TracyClient.dll']:
        raise RuntimeError('frozen TracyClient.dll is not the shipped one')

    trees = [NinjaTree(FROZEN_BUILD), NinjaTree(LOCAL_BUILD)]

    def resolve(obj):
        for t in trees:
            if t.has(obj):
                return t.compile_args(obj)
        return stage_compile(obj)

    # Link command lines of the shipped DLLs.
    links = {
        'rexruntime.dll': shlex.split((RUNTIME_STAGE/'link-runtime.rsp').read_text()),
        'rexgpu-xenos.dll': shlex.split((GPU_STAGE/'link-rexgpu-xenos.rsp').read_text()),
    }
    _, inputs, fields = trees[0].edges[key(FROZEN_BIN/'TracyClient.dll')]
    tracy_objs = [norm(FROZEN_BUILD/i) for i in inputs]
    links['TracyClient.dll'] = (['-nostartfiles', '-nostdlib'] + shlex.split(fields['LANGUAGE_COMPILE_FLAGS'])
                                + shlex.split(fields['LINK_FLAGS'])
                                + ['-o', norm(FROZEN_BIN/'TracyClient.dll'),
                                   '-Xlinker', '/MANIFEST:EMBED',
                                   '-Xlinker', '/implib:' + norm(FROZEN_BIN/'TracyClient.lib'),
                                   '-Xlinker', '/pdb:' + norm(FROZEN_BIN/'TracyClient.pdb'),
                                   '-Xlinker', '/version:0.0'] + tracy_objs + shlex.split(fields['LINK_LIBRARIES']))

    direct, libs = {}, {}
    for args in links.values():
        for x in args:
            p = norm(x)
            if p.lower().endswith('.obj'):
                direct[key(p)] = p
            elif p.lower().endswith('.lib') and re.match(r'^[A-Za-z]:/', p):
                libs[Path(p).name] = Path(p)
    for n in APP_LIBS:
        libs.setdefault(n, LOCAL_BIN/n)
    import_libs = {'rexruntime.lib', 'TracyClient.lib', 'rexgpu-xenos.lib'}
    static = {n: p for n, p in libs.items() if n not in import_libs}
    members = {}
    for n, p in static.items():
        tree = next(t for t in trees if t.has(p))
        if tree is not trees[1]:
            raise RuntimeError(f'{n} is not from the local SDK build')
        members[n] = tree.archive_members(p)

    jobs = {}
    for p in direct.values():
        jobs[key(p)] = (Path(p), resolve(Path(p)))
    for n, ms in members.items():
        for m in ms:
            jobs.setdefault(key(m), (m, resolve(m)))
    print(f'{len(direct)} linked objects, {len(static)} static libraries, {len(jobs)} objects to compile', flush=True)
    if a.plan:
        for n, ms in sorted(members.items()):
            print(f'  {n}: {len(ms)} members')
        where = {}
        for o, (lang, args, src, cwd) in jobs.values():
            where[norm(cwd)] = where.get(norm(cwd), 0) + 1
        for c, n in sorted(where.items()):
            print(f'  {n} compiled in {c}')
        return

    # libavcodec's own wmaprodec member predates the audio-reset decoder fix in the
    # local FFmpeg source. The runtime links the stage's fixed wmaprodec object ahead
    # of the library (so that member is never pulled in) and the GPU plugin does not
    # use libavcodec; the unused member is rebuilt from the current, fixed source.
    lib_wmapro = key(LOCAL_BUILD/'thirdparty/CMakeFiles/libavcodec.dir/Release/FFmpeg/libavcodec/wmaprodec.c.obj')
    newer = {k for k, (o, (lang, args, src, cwd)) in jobs.items()
             if frozen_rel(src) in NEWER_SOURCES and frozen_rel(src) not in SOURCE_OVERRIDES}
    if newer and not a.allow_newer_sources:
        raise SystemExit('These objects have no recovered source (see NEWER_SOURCES); pass --allow-newer-sources '
                         'for a provisional build:\n  ' + '\n  '.join(sorted(newer)))
    results = {}
    with cf.ThreadPoolExecutor(a.jobs) as pool:
        futures = {pool.submit(compile_one, j, objs, trees, overrides, k == lib_wmapro or k in newer): k
                   for k, j in jobs.items()}
        for i, f in enumerate(cf.as_completed(futures), 1):
            results[futures[f]] = f.result()
            if i % 100 == 0:
                print(f'  {i}/{len(jobs)} compiled', flush=True)
    if lib_wmapro in results:
        results[lib_wmapro]['note'] = 'unused libavcodec member; rebuilt from the fixed source (runtime links the stage wmaprodec object)'
    for k in newer:
        results[k]['note'] = 'PROVISIONAL: built from the current (28-29 Sept) source, not the shipped one'
    (out/'object-check.json').write_text(json.dumps(sorted(results.values(), key=lambda r: r['object']), indent=1))
    bad = sorted(r['object'] for k, r in results.items() if not r['v3_matches'] and k != lib_wmapro and k not in newer)
    if bad:
        print('Objects whose unchanged rebuild differs from the linked object:', *bad, sep='\n  ')
        raise SystemExit(f'{len(bad)} objects do not rebuild to the shipped ones; stop')
    print('All objects rebuild unchanged at x86-64-v3 to the shipped ones.', flush=True)
    v2 = lambda p: results[key(p)]['v2_object']

    # Static libraries, archived as CMake does (llvm-ar qc + llvm-ranlib), same member order.
    libdir = out/'lib'
    libdir.mkdir(exist_ok=True)
    for n, ms in members.items():
        target = libdir/n
        target.unlink(missing_ok=True)
        members_rsp = out/f'ar-{n}.rsp'
        members_rsp.write_text('\n'.join(f'"{v2(m)}"' for m in ms) + '\n', encoding='utf-8')
        run([str(LLVM/'llvm-ar.exe'), 'qc', str(target), '@' + str(members_rsp)], out/f'ar-{n}.log')
        run([str(LLVM/'llvm-ranlib.exe'), str(target)], out/f'ranlib-{n}.log')

    # Links: Tracy first (import library for the others), then the runtime, then the GPU plugin.
    def relink(name, args, extra=(), link_toolchain='14.51'):
        new = []
        for x in args:
            p = norm(x)
            low = p.lower()
            if low.endswith('.obj') and key(p) in results:
                new.append(v2(p))
            elif low.endswith('.lib') and re.match(r'^[a-z]:/', low):
                n = Path(p).name
                new.append(norm(libdir/n) if n in members else norm(out/n))
            elif low.startswith('/implib:'):
                new.append('/implib:' + norm(out/Path(p[8:]).name))
            elif low.startswith('/pdb:'):
                new.append('/pdb:' + norm(out/Path(p[5:]).name))
            elif low.startswith('/map:'):
                new.append('/MAP:' + norm(out/Path(p[5:]).name))
            elif low.startswith('/def:'):
                new.append('/DEF:' + norm(out/'exports.def'))
            elif low.endswith('.dll') and Path(p).name == name:
                new.append(norm(out/name))
            elif p == V3:
                new.append(V2)
            else:
                new.append(x)
        new += list(extra)
        rsp = out/f'link-{name}.rsp'
        rsp.write_text(subprocess.list2cmdline([norm(a) for a in new]), encoding='utf-8')
        run([str(CLANG['CXX']), '@' + str(rsp)], out/f'link-{name}.log', env=msvc_env(link_toolchain))

    # Tracy's object needs the older STL headers, but the DLL was linked with the VS 18
    # libraries (checked: only then are its imports the shipped DLL's).
    relink('TracyClient.dll', links['TracyClient.dll'])
    exports_objs = [v2(p) if key(p) in results else p
                    for p in (RUNTIME_STAGE/'exports.objs').read_text().splitlines() if p]
    (out/'exports.objs').write_text('\n'.join(exports_objs) + '\n')
    run(['cmake', '-E', '__create_def', str(out/'exports.def'), str(out/'exports.objs'),
         '--nm=' + norm(LLVM/'llvm-nm.exe')], out/'create-def.log')
    relink('rexruntime.dll', links['rexruntime.dll'])
    relink('rexgpu-xenos.dll', links['rexgpu-xenos.dll'], ['-Xlinker', '/MAP:' + norm(out/'rexgpu-xenos.map')])

    # Equivalence checks against the shipped parents.
    parents = {'rexruntime.dll': RUNTIME_STAGE/'rexruntime.dll', 'rexgpu-xenos.dll': GPU_STAGE/'rexgpu-xenos.dll',
               'TracyClient.dll': FROZEN_BIN/'TracyClient.dll'}
    checks = {}
    for n, parent in parents.items():
        e_old, e_new = pe_exports(parent), pe_exports(out/n)
        s_old, s_new = strings(parent), strings(out/n)
        checks[n] = {'sha256': sha(out/n), 'parent_sha256': sha(parent), 'exports': len(e_new),
                     'exports_equal': e_old == e_new,
                     'strings_only_in_parent': sorted(s.decode() for s in s_old - s_new)[:80],
                     'strings_only_in_v2': sorted(s.decode() for s in s_new - s_old)[:80]}
        if e_old != e_new:
            names_old, names_new = {x[1] for x in e_old}, {x[1] for x in e_new}
            checks[n]['exports_added'] = sorted(names_new - names_old)
            checks[n]['exports_removed'] = sorted(names_old - names_new)
            # Only the provisional newer sources may add exports (their new functions).
            if names_old - names_new or not newer:
                raise RuntimeError(f'{n}: exports differ from the shipped DLL')
    dll = (out/'rexruntime.dll').read_bytes()
    checks['rexruntime.dll']['xma_start_latency_us'] = b'xma_start_latency_us' in dll
    checks['rexruntime.dll']['wmapro_flush_linked'] = xmaframes_has_flush(out/'rexruntime.map', dll)
    if not checks['rexruntime.dll']['xma_start_latency_us']:
        raise RuntimeError('xma_start_latency_us missing')
    if not checks['rexruntime.dll']['wmapro_flush_linked']:
        raise RuntimeError('raw-XMA decoder has no wmapro_flush (audio reset fix lost)')

    (out/'build-manifest.json').write_text(json.dumps({
        'march': 'x86-64-v2',
        'outputs': checks,
        'static_libraries': {n: {'sha256': sha(libdir/n), 'members': len(ms), 'source_library': norm(static[n]),
                                 'source_library_sha256': sha(static[n])} for n, ms in members.items()},
        'objects': len(results),
        'recovered_sources': SOURCE_OVERRIDES,
        'provisional_newer_sources': sorted(results[k]['source'] for k in newer),
        'object_check': 'every linked object rebuilt with its recorded command at x86-64-v3 equals the '
                        'shipped object apart from the COFF time stamp (object-check.json)',
    }, indent=2) + '\n')
    for n in parents:
        print(f'{n}: {sha(out/n)}')


if __name__ == '__main__':
    main()
