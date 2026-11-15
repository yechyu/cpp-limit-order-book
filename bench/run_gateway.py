#!/usr/bin/env python3
"""Repeated loopback order-entry measurements with one outstanding request per client."""
import argparse,csv,subprocess
from pathlib import Path
p=argparse.ArgumentParser(description=__doc__);p.add_argument('build',type=Path);p.add_argument('--runs',type=int,default=3);p.add_argument('--requests',type=int,default=20000);p.add_argument('--clients',type=int,nargs='+',default=[1,4]);p.add_argument('--output',type=Path,default=Path('gateway-results.csv'));args=p.parse_args()
if args.runs<1 or args.requests<max(args.clients) or min(args.clients)<1:p.error('invalid counts')
build=args.build.resolve();rows=[]
for clients in args.clients:
 for run in range(1,args.runs+1):
  with subprocess.Popen([str(build/'order_gateway'),'0'],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True) as server:
   try:
    line=server.stdout.readline()
    if not line.startswith('LISTENING '):raise RuntimeError(line+server.stderr.read())
    port=line.strip().rsplit(':',1)[1]
    result=subprocess.run([str(build/'order_entry_bench'),'127.0.0.1',port,str(args.requests),str(clients)],capture_output=True,text=True,check=True,timeout=120)
    row=next(csv.DictReader(result.stdout.splitlines()));row={'run':run,**row}
    if int(row['requests'])!=args.requests or int(row['failures']):raise RuntimeError(result.stdout)
    rows.append(row);print(f'Gateway clients={clients} run={run}: {row["throughput"]}/s, RTT p99={row["rtt_p99_us"]} us',flush=True)
   finally:
    server.terminate();_,errors=server.communicate(timeout=10)
    if errors:raise RuntimeError(errors)
with args.output.open('w') as f:
 w=csv.DictWriter(f,fieldnames=list(rows[0]));w.writeheader();w.writerows(rows)
