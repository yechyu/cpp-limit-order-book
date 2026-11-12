#!/usr/bin/env python3
"""Cancel/replace and market/replenish workloads with known live targets."""
import argparse,csv,subprocess
from pathlib import Path
p=argparse.ArgumentParser(description=__doc__);p.add_argument('build',type=Path);p.add_argument('--runs',type=int,default=3);p.add_argument('--cycles',type=int,default=10000);p.add_argument('--output',type=Path,default=Path('live-results.csv'));args=p.parse_args();rows=[]
if args.runs<1 or args.cycles<1:p.error('invalid counts')
for depth in [16,256,4096]:
 for levels in [1,16]:
  for share in [20,80]:
   for run in range(1,args.runs+1):
    result=subprocess.run([str(args.build.resolve()/'live_workload_bench'),str(args.cycles),str(share),str(depth),str(levels)],capture_output=True,text=True,check=True,timeout=120)
    row={'run':run,**next(csv.DictReader(result.stdout.splitlines()))}
    if int(row['successful_cancels'])!=int(row['cancel_requests']):raise RuntimeError('live cancellation missed')
    rows.append(row)
   print(f'Live workload depth={depth}, levels/side={levels}, cancel-replace cycles={share}%: {args.runs} runs passed',flush=True)
with args.output.open('w') as f:
 w=csv.DictWriter(f,fieldnames=list(rows[0]));w.writeheader();w.writerows(rows)
