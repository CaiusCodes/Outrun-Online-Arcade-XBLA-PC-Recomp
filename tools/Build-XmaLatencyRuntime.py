"""Private, isolated relink: XMA start latency (xma_start_latency_us).

On an Xbox 360 a freshly cleared XMA context gives its first audio a few
milliseconds late. OutRun starts some voices loud and turns them down a frame
later; with instant decode that first loud frame is heard as a small pop
(passing traffic, PASS, voice starts). This keeps a cleared context from
decoding until xma_start_latency_us (default 6000, 0 = old behaviour) has
passed. Idea from darkuni/outrun-arcade-recomp (MIT); code written here.

Parent: out/aspect-probe-20261029/rexruntime.dll (207D9A74...), which after
tools/Scrub-BuildPaths.py + tools/Redact-NetplayLog.py is the shipped 0.9.0
resources/rexruntime.dll (6F59A305...). Only xma_context.cpp.obj and
xma_decoder.cpp.obj are replaced; every other object (including the
wmapro_flush raw-XMA decoder object) and library stays as linked in the
parent. Before patching, the unmodified sources are compiled with the frozen
tree's flags and must equal the linked objects apart from the COFF time stamp.
Never overwrites the parent DLL, SDK sources or SDK build objects.

Needs the x64 developer environment (see HANDOFF.md). Output:
out/xma-latency-runtime-20261128 (refuses to reuse an existing rexruntime.dll).
"""
import hashlib
import importlib.util
import json
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
# The worktree keeps the project root's out/ folder one level up.
PROJECT = ROOT if (ROOT/'out/aspect-probe-20261029').is_dir() else ROOT.parents[1]
FROZEN = Path.home() / 'OneDrive' / 'Desktop' / 'rexglue-sdk-0.9.0'  # the frozen 0.9.0 SDK tree
build = FROZEN/'out/build/win-amd64'
parent = PROJECT/'out/aspect-probe-20261029'
out = PROJECT/'out/xma-latency-runtime-20261128'
clang = Path('C:/Program Files/LLVM/bin/clang++.exe')
PARENT_SHA = '207d9a7482d5ab51526152978f3ba10d84a4be8fa8303d04b52cef07012fb5db'
SHIPPED_SHA = '6f59a305bd9513e2a00b7e642b10e8e19fd73855d64c51d2db1592ef819b3def'
SOURCE_SHA = {
    'xma_context': 'c9e388c6b761903a601d04206ee66e23e48070bd5a59e40ca231c0a15814d867',
    'xma_decoder': 'c50b211bc1ab366a154422d0024730ec26d286fb07d9ccb61b51312fd9fbbef6',
}
WMAPRO_OBJ = PROJECT/'out/audio-reset-runtime-20261019/wmaprodec.c.obj'

sha = lambda p: hashlib.sha256(Path(p).read_bytes()).hexdigest()
norm = lambda p: str(p).replace('\\', '/')
spec = importlib.util.spec_from_file_location('renderer', ROOT/'tools/Build-RendererOverlay.py')
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)


def replace_once(text, old, new, what):
    if text.count(old) != 1:
        raise RuntimeError('Unrecognized source around ' + what)
    return text.replace(old, new)


def patch_context(src):
    src = replace_once(src, '#include <algorithm>\n#include <cstring>\n',
                       '#include <algorithm>\n#include <atomic>\n#include <chrono>\n#include <cstring>\n',
                       'context includes')
    src = replace_once(src, '#include <rex/audio/xma/helpers.h>\n',
                       '#include <rex/audio/xma/helpers.h>\n#include <rex/cvar.h>\n', 'cvar include')
    src = replace_once(src, '''namespace rex::audio {

using stream::BitStream;
''', '''REXCVAR_DEFINE_UINT32(xma_start_latency_us, 6000, "Audio",
                      "Microseconds a freshly cleared XMA context waits before its first decode, "
                      "as on the Xbox 360 (0 = decode at once)");

namespace rex::audio {

using stream::BitStream;

// [OutRun] XMA start latency. Hold-until times per context id, in
// steady_clock microseconds (0 = not holding), plus the latest of them so the
// decoder thread can tell cheaply whether any context is still holding.
namespace {
constexpr uint32_t kXmaHoldSlots = 320;  // XmaDecoder::kContextCount
std::atomic<int64_t> xma_hold_until_us[kXmaHoldSlots];
std::atomic<int64_t> xma_latest_hold_until_us{0};

int64_t XmaNowUs() {
  return std::chrono::duration_cast<std::chrono::microseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}
}  // namespace

bool XmaAnyContextHolding() {
  return XmaNowUs() < xma_latest_hold_until_us.load(std::memory_order_acquire);
}
''', 'namespace start')
    src = replace_once(src, '''  if (!is_allocated() || !is_enabled()) {
    return false;
  }

  std::lock_guard<std::mutex> lock(lock_);
  set_is_enabled(false);
''', '''  if (!is_allocated() || !is_enabled()) {
    return false;
  }

  // [OutRun] Still inside the start latency: stay enabled, decode later.
  if (id_ < kXmaHoldSlots) {
    const int64_t hold_until = xma_hold_until_us[id_].load(std::memory_order_acquire);
    if (hold_until && XmaNowUs() < hold_until) {
      return false;
    }
  }

  std::lock_guard<std::mutex> lock(lock_);
  set_is_enabled(false);
''', 'Work')
    src = replace_once(src, '''  data->output_buffer_write_offset = 0;

  ResetDecoderState();
}
''', '''  data->output_buffer_write_offset = 0;

  ResetDecoderState();

  // [OutRun] A cleared context is a new stream: its first audio arrives a few
  // milliseconds late, as from the Xbox 360's hardware decoder.
  const uint32_t latency_us = REXCVAR_GET(xma_start_latency_us);
  if (id_ < kXmaHoldSlots) {
    const int64_t hold_until = latency_us ? XmaNowUs() + int64_t(latency_us) : 0;
    xma_hold_until_us[id_].store(hold_until, std::memory_order_release);
    int64_t latest = xma_latest_hold_until_us.load(std::memory_order_relaxed);
    while (latest < hold_until &&
           !xma_latest_hold_until_us.compare_exchange_weak(latest, hold_until,
                                                           std::memory_order_acq_rel)) {
    }
  }
}
''', 'ClearLocked')
    return src


def patch_decoder(src):
    src = replace_once(src, '''namespace rex::audio {

XmaDecoder::XmaDecoder(''', '''namespace rex::audio {

// [OutRun] xma_context.cpp: true while a cleared context waits out its start latency.
bool XmaAnyContextHolding();

XmaDecoder::XmaDecoder(''', 'decoder namespace')
    src = replace_once(src, '''    if (did_work) {
      continue;
    }
    // No work done this iteration, block until signaled.
    rex::thread::Wait(work_event_.get(), false);
''', '''    if (did_work) {
      continue;
    }
    // [OutRun] A context in its start latency needs another look shortly.
    if (XmaAnyContextHolding()) {
      rex::thread::Wait(work_event_.get(), false, std::chrono::milliseconds(1));
      continue;
    }
    // No work done this iteration, block until signaled.
    rex::thread::Wait(work_event_.get(), false);
''', 'WorkerThreadMain')
    return src


def compile_object(name, source, obj, tag):
    relative = f'src/audio/CMakeFiles/rexaudio.dir/Release/{name}.cpp.obj'
    _, fields = m.edge((build/'CMakeFiles/impl-Release.ninja').read_text(), relative + ':')
    args = []
    for field in ('DEFINES', 'INCLUDES', 'FLAGS'):
        args += shlex.split(fields[field])
    args += ['-o', str(obj), '-c', str(source)]
    m.run_rsp(clang, args, f'compile-{name}-{tag}', out, build)
    return build/relative


def same_but_timestamp(a, b):
    x, y = Path(a).read_bytes(), Path(b).read_bytes()
    return len(x) == len(y) and x[:4] == y[:4] and x[8:] == y[8:]


def xmaframes_has_flush(map_path, dll):
    """True when ff_xmaframes_decoder (FFCodec) holds the address of wmapro_flush,
    i.e. the audio-reset decoder fix (.flush = wmapro_flush) is what got linked."""
    import re
    import struct
    text = Path(map_path).read_text(errors='replace')
    va = {}
    for name in ('ff_xmaframes_decoder', 'wmapro_flush'):
        found = re.findall(r'^\s*\S+\s+' + name + r'\s+([0-9a-f]{16})\s+wmaprodec\.c\.obj', text, re.M)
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
    out.mkdir(parents=True, exist_ok=True)
    if (out/'rexruntime.dll').exists():
        sys.exit(f'{out} already has a rexruntime.dll; move it away first')
    if sha(parent/'rexruntime.dll') != PARENT_SHA:
        raise RuntimeError('Parent runtime changed')
    # The parent, scrubbed as tools/Make-Release.ps1 does, is the shipped DLL.
    check = out/'shipped-check'
    check.mkdir(exist_ok=True)
    shutil.copyfile(parent/'rexruntime.dll', check/'rexruntime.dll')
    for tool in ('Scrub-BuildPaths.py', 'Redact-NetplayLog.py'):
        subprocess.run([sys.executable, '-I', str(ROOT/'tools'/tool), str(check/'rexruntime.dll')],
                       check=True, capture_output=True)
    if sha(check/'rexruntime.dll') != SHIPPED_SHA:
        raise RuntimeError('Scrubbed parent is not the shipped 0.9.0 runtime')

    args = shlex.split((parent/'link-runtime.rsp').read_text())
    if not any(norm(a) == norm(WMAPRO_OBJ) for a in args):
        raise RuntimeError('wmapro_flush decoder object is not in the parent link')
    objects = (parent/'exports.objs').read_text().splitlines()
    record = {}
    for name, patcher in (('xma_context', patch_context), ('xma_decoder', patch_decoder)):
        source = FROZEN/f'src/audio/{name}.cpp'
        if sha(source) != SOURCE_SHA[name]:
            raise RuntimeError(f'{source} changed')
        original = source.read_text()
        linked = compile_object(name, source, out/f'{name}.unmodified.obj', 'unmodified')
        if sum(norm(a) == norm(linked) for a in args) != 1 or sum(norm(p) == norm(linked) for p in objects) != 1:
            raise RuntimeError(f'{linked} is not linked exactly once in the parent')
        if not same_but_timestamp(out/f'{name}.unmodified.obj', linked):
            raise RuntimeError(f'{name}.cpp does not rebuild to the linked object; stop')
        patched = out/f'{name}.cpp'
        patched.write_text(patcher(original), newline='\n')
        obj = out/f'{name}.cpp.obj'
        compile_object(name, patched, obj, 'patched')
        args = [str(obj) if norm(a) == norm(linked) else a for a in args]
        objects = [str(obj) if norm(p) == norm(linked) else p for p in objects]
        record[name] = {'source': str(source), 'source_sha256': sha(source),
                        'linked_object': str(linked), 'linked_object_sha256': sha(linked),
                        'unmodified_rebuild_matches': True,
                        'patched_source_sha256': sha(patched), 'object_sha256': sha(obj)}
    (out/'exports.objs').write_text('\n'.join(objects) + '\n')
    subprocess.run(['cmake', '-E', '__create_def', str(out/'exports.def'), str(out/'exports.objs'),
                    '--nm=C:/Program Files/LLVM/bin/llvm-nm.exe'], check=True, capture_output=True)
    for i, a in enumerate(args):
        if norm(a).endswith(('/rexruntime.dll', '/rexruntime.lib', '/rexruntime.pdb', '/exports.def')):
            args[i] = norm(a).replace(parent.as_posix(), out.as_posix())
    args += ['-Xlinker', '/MAP:' + norm(out/'rexruntime.map')]
    m.run_rsp(clang, args, 'link-runtime', out, build)
    dll = (out/'rexruntime.dll').read_bytes()
    if not xmaframes_has_flush(out/'rexruntime.map', dll):
        raise RuntimeError('raw-XMA decoder in the new DLL has no wmapro_flush (decoder fix lost)')
    if b'xma_start_latency_us' not in dll:
        raise RuntimeError('xma_start_latency_us cvar missing from the DLL')
    (out/'build-manifest.json').write_text(json.dumps({
        'parent_sha256': PARENT_SHA,
        'parent_scrubbed_sha256': SHIPPED_SHA,
        'runtime_sha256': sha(out/'rexruntime.dll'),
        'replaced': record,
        'wmapro_flush_object': {'path': str(WMAPRO_OBJ), 'sha256': sha(WMAPRO_OBJ), 'linked': True},
        'inputs': [{'path': p, 'sha256': sha(p)} for p in objects],
        'change': 'xma_start_latency_us (default 6000): a cleared XMA context waits before its '
                  'first decode; the decoder thread polls every 1 ms while any context waits.',
    }, indent=2) + '\n')
    print('Built isolated XMA start latency runtime:', out/'rexruntime.dll', sha(out/'rexruntime.dll'))


if __name__ == '__main__':
    main()
