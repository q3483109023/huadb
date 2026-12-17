#!/usr/bin/env python3
"""Five-way join experiment, real engine metrics, cold DB cache, fixed seeds."""
import argparse
import csv
import json
import math
import random
import statistics
import subprocess
from collections import defaultdict
from pathlib import Path

from benchmark_course import ROOT, SHELL, run
from verify_five_joins import METHODS, setup, expected, config, check_run, kv

KEYS=("group","workload","left_rows","right_rows","capacity","policy","block_pages","work_pages")
MEASURES=("result_rows","scan_rows","scan_init","scan_next","join_rows","disk_accesses","elapsed_us",
          "comparisons","blocks","inner_scans","build_rows","probes","matches","sort_comparisons",
          "work_peak_bytes","index_key_comparisons","hash_calls","hash_key_comparisons",
          "temp_reads","temp_writes","temp_read_bytes","temp_write_bytes",
          "hits","misses","evictions","dirty_writes","table_reads","table_writes","hit_rate",
          "left_pages","right_pages","theory_inner_scans","theory_table_reads","theory_read_delta")
# each condition has all five algorithms; extra block-page settings retain a matched NLJ baseline
def conditions(suite):
    if suite=="quick":
        return [("smoke","unique",32,32,5,"lru",3),("smoke","duplicates",32,32,16,"clock",5)]
    out=[]
    for n in (128,512,1024):
        out.append(("scale","unique",n,n,16,"lru",5))
    for w in ("duplicates","sparse","disjoint","skew"):
        out.append(("distribution",w,512,512,16,"lru",5))
    for l,r in ((128,1024),(1024,128)):
        out.append(("asymmetry","unique",l,r,16,"lru",5))
    for c in (5,16,64,256):
        for p in ("lru","clock"):
            out.append(("cache","unique",1024,1024,c,p,5))
    for b in (3,5,10,18):
        out.append(("block_budget","unique",512,512,16,"lru",b))
    return out

def data(w,l,r):
    a=[];b=[]
    for i in range(l):
        k=i if w not in ("duplicates","skew") else i%max(1,l//8) if w=="duplicates" else 0 if i%5 else i
        a.append((k,i))
    for i in range(r):
        if w=="duplicates": k=i%max(1,l//8)
        elif w=="sparse": k=i+l//2
        elif w=="disjoint": k=i+l
        elif w=="skew": k=0 if i%5 else i
        else: k=i
        b.append((k,100000+i))
    random.Random(11).shuffle(a);random.Random(17).shuffle(b)
    return a,b

def page_count(sql,table,timeout):
    out=run(sql+["flush;","SET enable_profile=true;",f"SELECT tag FROM {table};"],timeout)
    return kv(out,"query io:")["table_reads"]

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--suite",choices=("quick","full"),default="full")
    p.add_argument("--repeats",type=int,default=3)
    p.add_argument("--timeout",type=int,default=180)
    p.add_argument("--output",type=Path,default=ROOT/"results/five_join_final")
    args=p.parse_args()
    if args.repeats<1 or not SHELL.is_file(): p.error("Build Debug shell; repeats must be positive")
    folder=args.output
    # Protect completed and partially completed evidence.
    if folder.exists() and any(folder.iterdir()): p.error("Output folder not empty; choose a new path")
    folder.mkdir(parents=True,exist_ok=True)
    rows=[]; groups=defaultdict(list)
    fields=list(KEYS)+["method","repeat"]+list(MEASURES)
    with (folder/"join_raw.csv").open("w",newline="") as f:
        wr=csv.DictWriter(f,fieldnames=fields);wr.writeheader()
        for group,w,nl,nr,cap,policy,block in conditions(args.suite):
            left,right=data(w,nl,nr); exp=expected(left,right)
            sql=setup(left,right)
            br=page_count(sql,"ja",args.timeout);bs=page_count(sql,"jb",args.timeout)
            work=65536
            settings=dict(zip(KEYS,(group,w,nl,nr,cap,policy,block,work)))
            for rep in range(1,args.repeats+1):
                methods=list(METHODS);random.Random(100+rep).shuffle(methods)
                for method in methods:
                    m,_,_=check_run(sql+config(method,cap,block,work,policy)+[
                        "SELECT ja.tag,jb.tag FROM ja JOIN jb ON ja.k=jb.k;"
                    ],exp,method,args.timeout)
                    if method=="none":
                        assert m["comparisons"]==nl*nr and m["inner_scans"]==nl,m
                        assert m["scan_rows"]==nl+nl*nr,m
                        scans=nl; theory=br+nl*bs
                    elif method=="block":
                        assert m["comparisons"]==nl*nr and m["blocks"]==m["inner_scans"],m
                        scans=math.ceil(br/(block-2))
                        # All benchmark rows are fixed-width and inserted without deletes.
                        assert m["blocks"]==scans,m
                        assert m["scan_rows"]==nl+scans*nr,m
                        theory=br+scans*bs
                    else:
                        scans=1;theory=br+bs # in-memory sort/hash and temporary-index table scan only
                        assert m["scan_rows"]==nl+nr,m
                        if method in ("hash","index"):
                            assert m["build_rows"]==nr and m["probes"]==nl,m
                    hit_rate=m["hits"]/(m["hits"]+m["misses"]) if m["hits"]+m["misses"] else 0
                    row=settings|{"method":method,"repeat":rep}|m|{
                        "hit_rate":hit_rate,"left_pages":br,"right_pages":bs,
                        "theory_inner_scans":scans,"theory_table_reads":theory,
                        "theory_read_delta":m["table_reads"]-theory}
                    wr.writerow(row);f.flush();rows.append(row)
                    groups[tuple(row[k] for k in KEYS)+ (method,)].append(row)
                    print("PASS",group,w,nl,nr,cap,policy,block,method,rep,
                          "rows",m["result_rows"],"reads",m["table_reads"],"us",m["elapsed_us"],flush=True)
    summary=[]
    for key,rs in sorted(groups.items()):
        assert len(rs)==args.repeats
        v=dict(zip((*KEYS,"method"),key));v["runs"]=len(rs)
        for metric in MEASURES:
            v[metric+"_median"]=statistics.median(r[metric] for r in rs)
        times=[r["elapsed_us"] for r in rs]
        v["elapsed_us_mean"]=statistics.mean(times)
        v["elapsed_us_stdev"]=statistics.stdev(times) if len(times)>1 else ""
        baseline=groups[key[:-1]+("none",)]
        bt=statistics.median(r["elapsed_us"] for r in baseline)
        v["speedup_vs_basic"]=bt/v["elapsed_us_median"] if v["elapsed_us_median"] else ""
        summary.append(v)
    with (folder/"join_summary.csv").open("w",newline="") as f:
        wr=csv.DictWriter(f,fieldnames=list(summary[0]));wr.writeheader();wr.writerows(summary)
    meta={"suite":args.suite,"runs":len(rows),"groups":len(groups),"repeats":args.repeats,
          "revision":subprocess.check_output(["git","rev-parse","HEAD"],cwd=ROOT,text=True).strip(),
          "build":"build/debug/bin/shell (record build mode separately if changed)",
          "timing":"executor construction through result formatting; excludes setup and planner; profile enabled",
          "theory":"cold no-reuse model for NLJ/block; in-memory base-table scans for merge/hash/index, not external algorithms",
          "temporary_io":"record-file logical reads/writes and bytes; excluded from table_reads"}
    (folder/"COMPLETE.json").write_text(json.dumps(meta,indent=2)+"\n")
    print("PASS all",len(rows),"runs;",folder,flush=True)
if __name__=="__main__":
    main()
