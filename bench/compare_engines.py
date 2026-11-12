#!/usr/bin/env python3
"""Alternating flat-ladder vs list-baseline runs for the in-process benchmarks.

Usage: python3 bench/compare_engines.py build --runs 5 --cpu 1 --output bench/results/engine-comparison.csv

Each run executes the flat engine then the list baseline (order swapped on even
runs) so drift affects both. With --cpu, every process is pinned with taskset.
"""
import argparse, csv, subprocess, statistics
from pathlib import Path

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('build', type=Path)
p.add_argument('--runs', type=int, default=5)
p.add_argument('--cpu', type=int)
p.add_argument('--output', type=Path, default=Path('engine-comparison.csv'))
args = p.parse_args()
build = args.build.resolve()
pin = ['taskset', '-c', str(args.cpu)] if args.cpu is not None else []

def run(cmd):
    return subprocess.run(pin + cmd, capture_output=True, text=True, check=True, timeout=600).stdout

def simulator(workload, engine):
    out = run([str(build / 'lob_simulator'), '1000000', workload, engine])
    fields = dict(line.split(': ', 1) for line in out.strip().splitlines())
    row = {'throughput': float(fields['Throughput'].split()[0])}
    for key, name in [('P50 submit latency', 'p50_ns'), ('P99 submit latency', 'p99_ns'), ('P99.9 submit latency', 'p999_ns')]:
        if key in fields: row[name] = float(fields[key].split()[0])
    return row

def live(depth, levels, engine):
    out = run([str(build / 'live_workload_bench'), '200000', '80', str(depth), str(levels), engine])
    r = next(csv.DictReader(out.splitlines()))
    return {'throughput': float(r['throughput']), 'resting_orders': int(r['resting_orders']),
            'limit_p99_ns': float(r['limit_p99_ns']), 'market_p99_ns': float(r['market_p99_ns']),
            'cancel_p99_ns': float(r['cancel_p99_ns'])}

def cancel_depth(engine):
    out = run([str(build / 'cancel_depth_bench'), '2000', engine])
    return {f"{r['operation']}@{r['queue_depth']}/{r['position']}": float(r['p99_ns']) for r in csv.DictReader(out.splitlines())}

cases = {
    'simulator_mixed': lambda e: simulator('mixed', e),
    'simulator_limit': lambda e: simulator('limit', e),
    'live_256x16': lambda e: live(256, 16, e),
    'live_64x1024': lambda e: live(64, 1024, e),
    'cancel_depth': cancel_depth,
}
rows = []
for run_no in range(1, args.runs + 1):
    engines = ['flat', 'list'] if run_no % 2 else ['list', 'flat']
    for case, fn in cases.items():
        for engine in engines:
            for metric, value in fn(engine).items():
                rows.append({'case': case, 'engine': engine, 'run': run_no, 'metric': metric, 'value': value})
    print(f'run {run_no} done', flush=True)

with args.output.open('w', newline='') as f:
    w = csv.DictWriter(f, fieldnames=['case', 'engine', 'run', 'metric', 'value'])
    w.writeheader(); w.writerows(rows)

medians = {}
for r in rows:
    medians.setdefault((r['case'], r['metric'], r['engine']), []).append(r['value'])
print('case,metric,flat_median,list_median,flat_over_list')
for (case, metric, engine) in sorted({(c, m, 'flat') for c, m, _ in medians}):
    f = statistics.median(medians[(case, metric, 'flat')]); l = statistics.median(medians[(case, metric, 'list')])
    print(f'{case},{metric},{f:.6g},{l:.6g},{f / l:.3f}')
