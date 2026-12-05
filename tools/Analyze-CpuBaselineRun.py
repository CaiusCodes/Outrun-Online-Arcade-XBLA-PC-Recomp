"""Summarise one CPU-baseline perf run (issue #4): runs\\<name> from Run-Perf.ps1.

Frame times: the game's own "ORNATIVE frame_stats" lines (gpu_native_frame_stats,
Swap to Swap, 600-frame windows): avg and p99 per window; the race windows are
those that start after --race-from seconds of log time. CPU: Measure-ProcessCpu
samples in the same span: process CPU % (of one logical CPU) and the audio
threads (XMA Decoder, Audio Worker, found by their native ids in the log).

  python tools/Analyze-CpuBaselineRun.py <run folder> [...] [--race-from 60] [--race-to 125]
"""
import argparse
import json
import re
import statistics
from datetime import datetime
from pathlib import Path

ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
ap.add_argument('runs', nargs='+', type=Path)
ap.add_argument('--race-from', type=float, default=60)
ap.add_argument('--race-to', type=float, default=125)
ap.add_argument('--json', type=Path)
a = ap.parse_args()

STAMP = re.compile(r'^\[(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d{3})\]')
FS = re.compile(r'ORNATIVE frame_stats (\w+) (\d+) frames: avg ([\d.]+) ms p50 ([\d.]+) p99 ([\d.]+) max ([\d.]+)')
# The log's [t<id>] on the XThread::Execute line is the new thread's own OS thread id.
THREAD = re.compile(r"\[t(\d+)\] XThread::Execute thid \d+ \(handle=\w+, '([^']+) \(\w+\)'")
rows = []
for run in a.runs:
    log = sorted(run.glob('outrun_*.log'))[-1]
    t0 = None
    windows, audio_tids = [], {}
    for line in log.read_text(encoding='utf-8', errors='replace').splitlines():
        m = STAMP.match(line)
        if not m:
            continue
        t = datetime.strptime(m[1], '%Y-%m-%d %H:%M:%S.%f').timestamp()
        t0 = t0 or t
        f = FS.search(line)
        if f:
            windows.append({'t': t - t0, 'avg': float(f[3]), 'p50': float(f[4]), 'p99': float(f[5]), 'max': float(f[6])})
        th = THREAD.search(line)
        if th and th[2] in ('XMA Decoder', 'Audio Worker'):
            audio_tids[int(th[1])] = th[2]
    race = [w for w in windows if a.race_from <= w['t'] - 10 and w['t'] <= a.race_to]  # window ends at t (600 frames ~ 10 s)
    samples = [json.loads(l) for l in (run/'cpu.jsonl').read_text().splitlines() if l.strip()]
    samples = [s for s in samples if s.get('kind') == 'sample' and a.race_from * 1000 <= s['elapsed_ms'] <= a.race_to * 1000]
    proc = [s['process_cpu_percent'] for s in samples]
    audio = {name: [] for name in set(audio_tids.values())}
    for s in samples:
        per = {name: 0.0 for name in audio}
        for th in s['threads']:
            if th['tid'] in audio_tids:
                per[audio_tids[th['tid']]] += th['cpu_percent']
        for name, v in per.items():
            audio[name].append(v)
    row = {'run': run.name, 'race_windows': len(race),
           'frame_avg_ms': statistics.mean(w['avg'] for w in race) if race else None,
           'frame_p99_ms': statistics.mean(w['p99'] for w in race) if race else None,
           'frame_max_ms': max(w['max'] for w in race) if race else None,
           'cpu_samples': len(proc),
           'process_cpu_pct': statistics.mean(proc) if proc else None,
           'audio_cpu_pct': {n: statistics.mean(v) for n, v in audio.items() if v}}
    rows.append(row)
    f = lambda x: f'{x:.3f}' if isinstance(x, float) else str(x)
    print(f"{row['run']:28s} windows {row['race_windows']}  frame avg {f(row['frame_avg_ms'])} ms  p99 {f(row['frame_p99_ms'])} ms  "
          f"max {f(row['frame_max_ms'])} ms  | CPU {f(row['process_cpu_pct'])}% ({row['cpu_samples']} s)  "
          + '  '.join(f'{n} {v:.2f}%' for n, v in sorted(row['audio_cpu_pct'].items())))
if a.json:
    a.json.write_text(json.dumps(rows, indent=2))
