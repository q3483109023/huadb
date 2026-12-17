#!/usr/bin/env python3
"""Independent multiset oracle and negative/robustness checks for five joins."""
from collections import Counter
from pathlib import Path
import random
import re
import subprocess
import tempfile

from benchmark_course import SHELL, run, parse_profile

METHODS = {
    "none": "NestedLoopJoin",
    "block": "BlockNestedLoopJoin",
    "index": "IndexedNestedLoopJoin",
    "merge": "MergeJoin",
    "hash": "HashJoin",
}

def sqlval(x):
    if x is None:
        return "NULL"
    if isinstance(x, str):
        return "'" + x.replace("'", "''") + "'"
    return str(x)

def create(name, rows, typ="int"):
    sql = [f"CREATE TABLE {name}(k {typ}, tag int);"]
    for i in range(0, len(rows), 16):
        values = ",".join(f"({sqlval(k)},{tag})" for k, tag in rows[i:i+16])
        sql.append(f"INSERT INTO {name} VALUES {values};")
    return sql

def setup(left, right, lt="int", rt="int"):
    return create("ja", left, lt) + create("jb", right, rt)

def expected(left, right, pred=lambda a,b:a==b):
    return [(at, bt) for a, at in left for b, bt in right
            if a is not None and b is not None and pred(a,b)]

def config(method, cap=16, block=5, work=65536, policy="lru"):
    return ["SET enable_optimizer = false;", f"SET force_join = '{method}';",
            f"SET buffer_capacity = {cap};", f"SET buffer_strategy = '{policy}';",
            f"SET join_block_pages = {block};", f"SET work_mem_pages = {work};",
            "flush;", "SET reset_buffer_stats = true;", "SET enable_profile = true;"]

def kv(out, prefix):
    line = next((s for s in out.splitlines() if s.startswith(prefix)), None)
    if line is None:
        raise AssertionError("Missing " + prefix + "\n" + out[-3000:])
    return {k:int(v) for k,v in re.findall(r"(\w+)=(\d+)",line)}

def check_run(sql, exp, method, timeout=180):
    output = run(sql, timeout)
    metrics, nodes = parse_profile(output, exp, 2)
    names = [n[0] for n in nodes]
    assert any(n.startswith(METHODS[method]+":") for n in names), (method,names)
    assert sum(n.startswith(tuple(v+":" for v in METHODS.values())) for n in names) == 1, names
    j, io = kv(output,"join metrics:"), kv(output,"query io:")
    assert j["matches"] == len(exp), (method,j)
    assert io["table_reads"] + io["table_writes"] == metrics["disk_accesses"], io
    # Isolated read-only SELECT after flush: no ordinary page writes.
    assert io["table_writes"] == io["dirty_writes"] == 0, io
    assert io["misses"] == io["table_reads"], io
    if method == "index":
        assert j["temp_writes"] == j["build_rows"], j
        assert j["temp_reads"] == len(exp), j
        assert (j["temp_write_bytes"] > 0) == (j["build_rows"] > 0), j
    else:
        assert j["temp_reads"] == j["temp_writes"] == 0, j
    return metrics | j | io, nodes, output

def negative(sql, message, followup=None):
    with tempfile.TemporaryDirectory(prefix="huadb-join-negative-") as tmp:
        p = subprocess.run([str(SHELL),"-s"], input="\n".join(sql+(followup or []))+"\n",
                           cwd=tmp,text=True,capture_output=True,timeout=60)
        assert p.returncode == 0 and p.stderr.count("Error:") == 1 and message in p.stderr, (p.stdout,p.stderr)
        if followup:
            assert re.search(r"(?m)^\s*7[ \t]+70[ \t]*$",p.stdout), p.stdout

def main():
    rng = random.Random(20261217)
    cases = [
        ("unique",[(1,1),(2,2),(3,3)],[(2,20),(3,30),(4,40)],"int","int"),
        ("duplicates",[(1,1),(1,1),(1,2),(2,3)],[(1,10),(1,10),(1,11)],"int","int"),
        ("nulls",[(None,1),(2,2),(None,3)],[(None,10),(2,20)],"int","int"),
        ("all_null",[(None,1)],[(None,2)],"int","int"),
        ("empty_left",[],[(2,20)],"int","int"),
        ("empty_right",[(2,2)],[],"int","int"),
        ("both_empty",[],[],"int","int"),
        ("no_match",[(1,1)],[(2,20)],"int","int"),
        ("all_same",[(5,i) for i in range(15)],[(5,100+i) for i in range(17)],"int","int"),
        ("mixed_numeric",[(1,1),(2,2),(-3,3)],[(2.0,20),(2.5,25),(-3.0,30)],"int","double"),
        ("string_keys",[("a",1),("b",2),("a",3),(None,4)],[("a",10),("a",11),("c",12)],"varchar(20)","varchar(20)"),
        ("mixed_strings",[("x",1),("y",2)],[("x",10),("z",11)],"char(4)","varchar(4)"),
        ("random_duplicates",[(rng.randrange(8),i) for i in range(35)],[(rng.randrange(11),100+i) for i in range(29)],"int","int"),
        ("multi_page",[(i%17,i) for i in range(81)],[(i%23,100+i) for i in range(95)],"int","int"),
    ]
    count=0
    for name,l,r,lt,rt in cases:
        exp=expected(l,r)
        for method in METHODS:
            cond="jb.k=ja.k" if name=="random_duplicates" else "ja.k=jb.k"
            query=f"SELECT ja.tag, jb.tag FROM ja JOIN jb ON {cond};"
            m,_,_=check_run(setup(l,r,lt,rt)+config(method,cap=5,block=3)+[query],exp,method)
            if method in ("none","block"):
                assert m["comparisons"]==len(l)*len(r),(name,method,m)
                assert m["inner_scans"]==(len(l) if method=="none" else m["blocks"]),(name,method,m)
            if method in ("hash","index"):
                assert m["build_rows"]==sum(k is not None for k,_ in r),(name,method,m)
                assert m["probes"]==sum(k is not None for k,_ in l),(name,method,m)
            count+=1
        print("PASS",name,flush=True)
    l,r=[(1,1),(2,2)],[(2,20),(3,30)]
    for method in ("none","block"):
        check_run(setup(l,r)+config(method)+["SELECT ja.tag,jb.tag FROM ja JOIN jb ON ja.k<jb.k;"],
                  expected(l,r,lambda a,b:a<b),method)
        count+=1
    for method in ("merge","hash","index"):
        negative(setup(l,r)+config(method)+["SELECT ja.tag,jb.tag FROM ja JOIN jb ON ja.k<jb.k;"],
                 "requires a supported cross-relation equality key")
        count+=1
    for method in METHODS:
        negative(setup(l,r)+config(method)+["SELECT ja.tag,jb.tag FROM ja LEFT JOIN jb ON ja.k=jb.k;"],
                 "supports INNER JOIN only")
        count+=1
    # A small budget must be rejected cleanly, not cause silent fallback or crash.
    l=[(7,7)];r=[(7,70)]+[(i+100,1000+i) for i in range(50)]
    q="SELECT ja.tag,jb.tag FROM ja JOIN jb ON ja.k=jb.k;"
    for method in ("merge","hash","index"):
        negative(setup(l,r)+config(method,work=3)+[q],"work memory exceeded",
                 ["SET work_mem_pages=65536;","SET force_join='none';",q])
        count+=1
    negative(setup(l,r)+["SET join_block_pages=2;"],"Work memory pages")
    negative(setup(l,r)+["SET work_mem_pages='-1';"],"Invalid work memory")
    # Same statement after insert/delete: index is rebuilt from visible data.
    # Deliberately oversized record must be rejected at table storage boundary.
    negative(["CREATE TABLE oversize(k varchar(225), tag int);",
              "INSERT INTO oversize VALUES ('"+"x"*220+"',1);"],"Record size too large")
    count+=1
    for method in METHODS:
        initial=setup([(7,7)],[(7,70),(7,71)])
        change=["DELETE FROM jb WHERE tag=71;","INSERT INTO jb VALUES(7,72);"]
        check_run(initial+change+config(method)+[q],[(7,70),(7,72)],method)
        # Exercise LIMIT: streaming output cannot be treated as a full scan.
        check_run(setup([(7,7)],[(7,70)])+config(method)+[q.rstrip(";")+" LIMIT 1;"],[(7,70)],method)
        count+=2
    print(f"PASS: {count+2} five-join correctness/robustness checks (independent multiset oracle)")

if __name__=="__main__":
    main()
