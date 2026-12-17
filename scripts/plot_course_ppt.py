#!/usr/bin/env python3
"""Publication-style figures for the HuaDB course-final presentation.

All measured quantities come from the archived CSVs; diagrams are explanatory
schematics of the checked-in source. No synthetic timing or benchmark reruns.
"""
import argparse
import csv
import hashlib
import json
import math
from pathlib import Path
import statistics

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.patches import Rectangle, FancyArrowPatch
from matplotlib.ticker import LogLocator, NullFormatter
import numpy as np

ROOT = Path(__file__).resolve().parents[1]
DEFAULT = ROOT / "results/five_join_20261217_102403/formal"
METHODS = ("none", "block", "index", "merge", "hash")
LABELS = dict(zip(METHODS, ("Basic NLJ", "Block NLJ", "Indexed NLJ", "Sort-Merge", "Hash Join")))
COLORS = dict(zip(METHODS, ("#596579", "#B66D21", "#30669D", "#825B96", "#147F78")))
MARKERS = dict(zip(METHODS, ("o", "s", "^", "D", "v")))
LINES = dict(zip(METHODS, ("-", "--", "-.", ":", "-")))
INK, GRAY, LIGHT = "#263646", "#697887", "#E8EDF1"
plt.rcParams.update({
    "font.family": "DejaVu Sans", "font.size": 11, "axes.labelsize": 12,
    "axes.titlesize": 12, "xtick.labelsize": 10, "ytick.labelsize": 10,
    "legend.fontsize": 10, "axes.spines.top": False, "axes.spines.right": False,
    "axes.linewidth": .85, "axes.edgecolor": INK, "text.color": INK,
    "axes.labelcolor": INK, "xtick.color": INK, "ytick.color": INK,
    "svg.fonttype": "none", "savefig.facecolor": "white",
    "figure.facecolor": "white", "figure.dpi": 120,
})

def read_csv(p):
    with p.open(newline="", encoding="utf-8") as f:
        rows = list(csv.DictReader(f))
    for r in rows:
        for k, v in r.items():
            if k not in ("group", "workload", "policy", "method"):
                r[k] = float(v) if v else None
    return rows

def digest(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()

class Figures:
    def __init__(self, source, out):
        self.source, self.out = source, out
        self.meta = json.loads((source / "COMPLETE.json").read_text())
        self.summary = read_csv(source / "join_summary.csv")
        self.raw = read_csv(source / "join_raw.csv")
        keys = ("group","workload","left_rows","right_rows","capacity","policy","block_pages","work_pages","method")
        self.key = lambda r: tuple(r[k] for k in keys)
        self.reps = {}
        for r in self.raw:
            self.reps.setdefault(self.key(r), []).append(r)
        assert self.meta["suite"] == "full"
        assert len(self.raw) == self.meta["runs"] == 315
        assert len(self.summary) == self.meta["groups"] == 105
        assert len(self.reps) == len(self.summary)
        assert len(set(map(self.key,self.summary))) == len(self.summary)
        for r in self.summary:
            reps = self.reps[self.key(r)]
            assert sorted(x["repeat"] for x in reps) == [1,2,3]
            assert statistics.median(x["elapsed_us"] for x in reps) == r["elapsed_us_median"]
        self.manifest = []

    def get(self, group, method, **filters):
        r = [x for x in self.summary if x["group"] == group and x["method"] == method
             and all(x[k] == v for k,v in filters.items())]
        if len(r) != 1:
            raise ValueError((group,method,filters,len(r)))
        return r[0]

    @staticmethod
    def val(r,k):
        return r[k + "_median"]

    def save(self, fig, name, kind, note):
        for ext in ("svg","png"):
            fig.savefig(self.out / (name+"."+ext), dpi=300, bbox_inches="tight", pad_inches=.10)
        plt.close(fig)
        self.manifest.append(dict(name=name, kind=kind, note=note))

    def table(self, name, headers, rows, note):
        with (self.out / (name+".csv")).open("w", newline="", encoding="utf-8-sig") as f:
            w=csv.writer(f);w.writerow(headers);w.writerows(rows)
        # Paper-style table: only top, header and bottom rules. CSV remains editable.
        fig,ax=plt.subplots(figsize=(max(7,1.47*len(headers)),max(1.6,.40*(len(rows)+1))))
        ax.axis("off")
        widths=[max(len(str(h)),*(len(str(r[j])) for r in rows)) for j,h in enumerate(headers)]
        widths=np.array(widths,dtype=float)+3
        t=ax.table(cellText=rows,colLabels=headers,cellLoc="center",colLoc="center",
                   colWidths=widths/widths.sum(),bbox=[0,0,1,1])
        t.auto_set_font_size(False);t.set_fontsize(10)
        for (i,j),c in t.get_celld().items():
            c.set_facecolor("white");c.set_edgecolor(INK)
            c.visible_edges="TB" if i==0 else ("B" if i==len(rows) else "")
            c.set_linewidth(.8 if i==0 else .65)
            if i==0:c.set_text_props(weight="bold")
            elif j==0:c.set_text_props(ha="left")
        self.save(fig,name,"table",note)

    def diagrams(self):
        # Coordinates are in data units on a fixed canvas; boxes encode real
        # modules, objects or records, not decorative cards.
        f,a=canvas(11,4.5)
        box(a,5.5,4.0,4.3,.52,"HuaDB teaching kernel",bold=True)
        labs=["Lab 1\nStorage","Lab 2\nRecovery","Lab 3\nConcurrency","Lab 4\nExecution","Lab 5\nOptimization"]
        for i,l in enumerate(labs):
            x=1.15+2.17*i;c=COLORS["hash"] if i in (0,3) else GRAY
            box(a,x,2.85,1.88,.75,l,c=c)
            edge(a,(5.5,3.74),(5.5,3.42),arrow=False) if i==0 else None
            edge(a,(5.5,3.42),(x,3.42),arrow=False)
            edge(a,(x,3.42),(x,3.23))
        box(a,1.15,1.65,2.0,.68,"LRU / CLOCK\nBuffer statistics",c=COLORS["hash"])
        box(a,7.66,1.65,2.6,.68,"Five physical joins\nWork-memory checks",c=COLORS["hash"])
        edge(a,(1.15,2.47),(1.15,1.99));edge(a,(7.66,2.47),(7.66,1.99))
        box(a,5.5,.40,7.3,.53,"Cross-module execution profiling",c=COLORS["hash"],bold=True)
        path(a,[(1.15,1.31),(1.15,.91),(3.3,.91),(3.3,.665)])
        path(a,[(7.66,1.31),(7.66,.665)])
        self.save(f,"P03_module_scope","schematic","Lab 1 and Lab 4 extensions; profiling spans execution and storage.")
        f,a=canvas(11,6.2)
        for i,x in enumerate((2,5.5,9)):
            box(a,x,5.74,2.25,.55,f"Connection {i+1}")
            edge(a,(x,5.465),(x,5.02),arrow=False)
        edge(a,(2,5.02),(9,5.02),arrow=False);edge(a,(5.5,5.02),(5.5,4.68))
        a.text(5.65,4.94,"database_ reference",fontsize=9,ha="left")
        a.add_patch(Rectangle((.35,.32),10.3,4.36,fill=False,ec=COLORS["index"],lw=1.2))
        a.text(.56,4.45,"DatabaseEngine (one instance per server process)",weight="bold",fontsize=12)
        nodes={"Catalog":(2,3.55),"BufferPool":(2,2.21),"Disk":(2,.88),
               "TransactionManager":(8.85,3.55),"LockManager":(8.85,2.21),"LogManager":(5.45,.88)}
        for n,(x,y) in nodes.items():
            ptr="shared_ptr" if n in ("Catalog","BufferPool") else "unique_ptr"
            box(a,x,y,2.48,.73,n+"\n"+ptr)
        edge(a,(2,3.185),(2,2.575));edge(a,(2,1.845),(2,1.245))
        edge(a,(8.85,3.185),(8.85,2.575))
        edge(a,(4.21,.88),(3.24,.88))
        path(a,[(6.69,.88),(7.18,.88),(7.18,3.55),(7.61,3.55)])
        path(a,[(3.24,3.55),(5.45,3.55),(5.45,1.245)])
        path(a,[(3.24,2.21),(4.55,2.21),(4.55,1.245)])
        a.text(6.0,4.04,"Connection-keyed transaction state",fontsize=10,ha="center")
        self.save(f,"P04_engine_objects","schematic","Ownership and selected constructor dependencies; arrows point from dependent to dependency; reverse references omitted.")
        f,a=canvas(11,5)
        xs=[1.0,3.1,5.2,7.3,9.65]
        for x,t in zip(xs,["Parser","Binder","Planner","Optimizer\n(optional)","ExecutorFactory"]):
            box(a,x,4.55,1.9,.63,t)
        for x,y in zip(xs,xs[1:]):edge(a,(x+.95,4.55),(y-.95,4.55))
        a.text(5.2,4.04,"physical plan",ha="center",fontsize=9)
        path(a,[(6.15,4.55),(6.27,4.55),(6.27,3.92),(9.65,3.92),(9.65,4.235)],style="--")
        a.text(7.8,3.72,"optimizer disabled",ha="center",fontsize=9)
        path(a,[(9.65,4.235),(9.65,3.4),(5.5,3.4),(5.5,3.03)])
        box(a,5.5,2.73,2.7,.60,"ProjectionExecutor")
        box(a,5.5,1.85,2.7,.62,"Join executor",c=COLORS["hash"],bold=True)
        edge(a,(5.5,2.43),(5.5,2.16))
        for x,t in [(2.55,"SeqScan R"),(8.45,"SeqScan S")]:
            box(a,x,.98,2.3,.57,t)
            path(a,[(5.5,1.54),(5.5,1.40),(x,1.40),(x,1.265)])
            edge(a,(x,.695),(x,.45))
        a.text(5.5,.2,"TableScan / BufferPool / Disk",ha="center",weight="bold")
        a.text(.10,1.8,"Calls descend;\nrecords return upward.",fontsize=9,va="center")
        self.save(f,"P05_sql_execution","schematic","Representative direct-scan join plan. Merge adds OrderBy on both inputs; optimizer is bypassed in benchmarks.")
        f,axs=plt.subplots(1,2,figsize=(9.3,4.1),layout="constrained")
        r=[(2,10),(1,11),(2,12)];s=[(1,20),(2,21),(2,22)]
        for ax,m in zip(axs,("none","block")):
            ax.set_xlim(-.5,3.0);ax.set_ylim(3.15,-1.0);ax.axis("off")
            ax.set_title(LABELS[m],loc="left",fontweight="bold")
            order=[(i,j) for i in range(3) for j in range(3)] if m=="none" else [(i,j) for j in range(3) for i in range(3)]
            for i in range(3):
                ax.text(-.12,i+.5,str(r[i]),ha="right",va="center",fontsize=10)
                ax.text(i+.5,-.13,str(s[i]),ha="center",va="bottom",fontsize=10)
                for j in range(3):
                    hit=r[i][0]==s[j][0]
                    ax.add_patch(Rectangle((j,i),1,1,fc="#E2F0EC" if hit else "white",ec=GRAY,lw=.8))
                    ax.text(j+.5,i+.43,str(order.index((i,j))+1),ha="center",va="center",weight="bold")
                    ax.text(j+.5,i+.75,"match" if hit else "",ha="center",va="center",fontsize=8,color=COLORS["hash"])
            ax.text(1.5,-.64,"S: (key, tag)",ha="center",fontsize=10)
            ax.text(1.5,3.11,("3" if m=="none" else "1")+" inner scans; 9 comparisons; 5 matches",ha="center",va="top",fontsize=10)
        self.save(f,"P06_nested_loop_order","schematic","Calculated example: row-major Basic vs column-major Block, assuming one outer block. Cell numbers are evaluation order.")
        f,a=canvas(10,3.6)
        box(a,1.25,2.6,2.1,.67,"R current row\n(2, 10)",c=COLORS["index"])
        a.text(5.0,3.34,"Ordered multimap",ha="center",weight="bold")
        a.text(8.55,3.34,"Temporary row file",ha="center",weight="bold")
        for i,(key,tag) in enumerate(s):
            y=2.65-i*.64;c=COLORS["index"] if key==2 else GRAY
            box(a,5,y,2.65,.48,f"{key} : offset p{i}",c=c)
            box(a,8.55,y,2.35,.48,f"p{i} : ({key}, {tag})",c=c)
            edge(a,(6.325,y),(7.375,y),c=c)
        path(a,[(2.3,2.6),(3.25,2.6),(3.25,1.69),(3.675,1.69)],c=COLORS["index"])
        a.text(2.7,2.84,"equal_range(2)",fontsize=9)
        box(a,5,.36,4.0,.52,"Output: (10, 21), (10, 22)",c=COLORS["index"])
        path(a,[(8.55,1.13),(8.55,.36),(7,.36)],c=COLORS["index"])
        self.save(f,"P07_temporary_index","schematic","Query-local ordered index with symbolic file offsets, not persistent B+ tree pages.")
        f,axs=plt.subplots(1,2,figsize=(10,4.2))
        for a in axs:a.set(xlim=(0,5),ylim=(0,4));a.axis("off")
        a=axs[0];a.set_title("Sort-Merge: sorted streams",loc="left",weight="bold")
        for i,(l,t) in enumerate(zip(sorted(r),sorted(s))):
            y=3.05-i*.65
            box(a,1.0,y,1.65,.5,str(l),c=COLORS["merge"] if i else GRAY)
            box(a,4.0,y,1.65,.5,str(t),c=COLORS["merge"] if i else GRAY)
        a.text(1,3.55,"R",ha="center");a.text(4,3.55,"S",ha="center")
        for i in (1,2):
            for j in (1,2):edge(a,(1.825,3.05-i*.65),(3.175,3.05-j*.65),c=COLORS["merge"],arrow=False)
        a.add_patch(Rectangle((3.08,1.42),1.84,1.28,fill=False,ls="--",ec=COLORS["merge"]))
        a.text(4,.98,"right duplicate group",ha="center",fontsize=9)
        a.text(2.5,.43,"key 2: four matches",ha="center",weight="bold")
        a=axs[1];a.set_title("Hash Join: build and probe",loc="left",weight="bold")
        box(a,3.65,3.05,2.30,.55,"1 : [(1, 20)]",c=COLORS["hash"])
        box(a,3.65,2.22,2.30,.75,"2 : [(2, 21),\n      (2, 22)]",c=COLORS["hash"])
        box(a,1.0,2.22,1.62,.55,"R: (2, 10)")
        edge(a,(1.81,2.22),(2.5,2.22),c=COLORS["hash"])
        a.text(2.2,2.48,"probe",ha="center",fontsize=9)
        a.text(3.65,3.60,"Hash map built on S",ha="center")
        box(a,2.5,.82,3.9,.60,"Output: (10, 21), (10, 22)",c=COLORS["hash"])
        path(a,[(3.65,1.845),(3.65,1.36),(2.5,1.36),(2.5,1.12)])
        self.save(f,"P08_merge_hash","schematic","In-memory sort and build/probe; duplicate keys retained. Hash map depicts logical entries, not physical bucket positions.")
        f,a=canvas(10,3.2)
        box(a,5,2.85,3.5,.45,"Planner::PlanJoin / force_join")
        edge(a,(5,2.625),(5,2.17))
        box(a,5,1.92,3.5,.50,"ExecutorFactory::CreateExecutor")
        edge(a,(5,1.67),(5,1.2),arrow=False)
        edge(a,(1,1.2),(9,1.2),arrow=False)
        for i,m in enumerate(METHODS):
            x=1+2*i;edge(a,(x,1.2),(x,.81))
            box(a,x,.55,1.85,.52,LABELS[m],c=COLORS[m])
        a.text(5,.10,"Common iterator contract: Init() / Next()",ha="center",weight="bold")
        self.save(f,"P09_executor_dispatch","schematic","Planner selects physical operator; factory dispatches by operator type.")
        f,a=canvas(11,4)
        items=[("ProfileExecutor","Iterator calls / output rows"),("Join executors","Scans / comparisons / build / probe"),
               ("ExecutorContext","Estimated working set"),("BufferPool","Hits / misses / evictions"),
               ("Disk / JoinTempFile","Page I/O / temporary record I/O")]
        for i,(obj,metrics) in enumerate(items):
            y=3.6-i*.73
            box(a,2.05,y,3.5,.52,obj)
            edge(a,(3.8,y),(4.2,y))
            a.text(4.35,y,metrics,va="center",fontsize=11)
            edge(a,(8.75,y),(9.15,y),arrow=False)
        edge(a,(9.15,.68),(9.15,3.6),arrow=False)
        edge(a,(9.15,2.14),(9.48,2.14))
        box(a,10.18,2.14,1.4,1.12,"Profile\nCSV",c=COLORS["hash"],bold=True)
        self.save(f,"P10_profile_instrumentation","schematic","Aggregate counters and query-level I/O deltas, not a chronological trace.")
        f,a=canvas(10,3.5)
        box(a,5,3.10,4,.52,"Same SQL and fixed-seed input")
        for x,label in [(2.5,"Python independent oracle"),(7.5,"HuaDB forced physical plan")]:
            path(a,[(5,2.84),(5,2.58),(x,2.58),(x,2.20)])
            box(a,x,1.9,4.0,.60,label)
            edge(a,(x,1.60),(x,1.18))
        box(a,2.5,.92,4,.52,"Expected result multiset")
        box(a,7.5,.92,4,.52,"Actual result + profile")
        path(a,[(2.5,.66),(2.5,.45),(5,.45)],arrow=False)
        path(a,[(7.5,.66),(7.5,.45),(5,.45)],arrow=False)
        a.text(5,.12,"Compare exact multiplicities and verify operator identity",ha="center",weight="bold")
        self.save(f,"P11_correctness_protocol","schematic","Independent Python oracle and physical operator identity checks on every run.")

    def measurements(self):
        v=self.val
        ms=lambda r:v(r,"elapsed_us")/1000
        fmt=lambda n:f"{n:,.0f}"
        scale=[128,512,1024]
        f,a=plt.subplots(figsize=(7.4,4.4),layout="constrained")
        for m in METHODS:
            rs=[self.get("scale",m,left_rows=n) for n in scale]
            y=np.array([ms(r) for r in rs])
            ranges=[[x["elapsed_us"]/1000 for x in self.reps[self.key(r)]] for r in rs]
            err=np.array([y-np.array([min(z) for z in ranges]),np.array([max(z) for z in ranges])-y])
            a.errorbar(scale,y,yerr=err,color=COLORS[m],marker=MARKERS[m],ls=LINES[m],
                       lw=1.7,ms=5,capsize=3,label=LABELS[m])
        a.set(yscale="log",xlabel="Records per input table",ylabel="Execution time (ms, log scale)",xticks=scale)
        style(a);a.legend(ncol=2,loc="upper left",frameon=False)
        self.save(f,"P12_scale_runtime","measured","E1; unique keys, LRU 16 pages; median and min-max of three runs. Numeric x spacing, log y.")
        main=[self.get("scale",m,left_rows=1024) for m in METHODS]
        self.table("P12_runtime_table",["Algorithm","Median (ms)","Mean (ms)","SD (ms)","Speedup"],
                   [[LABELS[r["method"]],f"{ms(r):.2f}",f'{r["elapsed_us_mean"]/1000:.2f}',
                     f'{r["elapsed_us_stdev"]/1000:.2f}',f'{r["speedup_vs_basic"]:.2f}x'] for r in main],"E1 1024 x 1024; sample SD is not a confidence interval.")
        self.table("P13_shared_behavior",["Algorithm","Inner scans","Scan output rows","Base-table reads"],
                   [[LABELS[r["method"]],fmt(v(r,"inner_scans")),fmt(v(r,"scan_rows")),fmt(v(r,"table_reads"))] for r in main],"E1 1024 x 1024. Base-table reads exclude temporary records.")
        f,a=plt.subplots(figsize=(7.4,3.3),layout="constrained")
        for i,r in enumerate(main[1:]):
            m=r["method"];y=v(r,"work_peak_bytes")/1024
            a.barh(i,y,height=.55,color=COLORS[m]);a.text(y+6,i,f"{y:.2f}",va="center",fontsize=10)
        a.set(yticks=range(4),yticklabels=[LABELS[r["method"]] for r in main[1:]],xlabel="Estimated per-operator peak working set (KiB)",xlim=(0,420))
        a.invert_yaxis();style(a,axis="x")
        self.save(f,"P13_working_set","measured","E1 1024 x 1024; Basic not measured by this accounting, not zero memory.")
        self.table("A10_internal_operations",["Algorithm","Predicate / merge","Sort comparisons","Index comparisons","Hash calls","Hash equal","Temp R / W"],
                   [[LABELS[r["method"]],fmt(v(r,"comparisons")) if r["method"] in ("none","block","merge") else "-",
                     fmt(v(r,"sort_comparisons")) if r["method"]=="merge" else "-",
                     fmt(v(r,"index_key_comparisons")) if r["method"]=="index" else "-",
                     fmt(v(r,"hash_calls")) if r["method"]=="hash" else "-",
                     fmt(v(r,"hash_key_comparisons")) if r["method"]=="hash" else "-",
                     fmt(v(r,"temp_reads"))+" / "+fmt(v(r,"temp_writes"))] for r in main],
                   "Different operations are not equivalent units; dash means not applicable.")
        self.table("A11_theory_vs_measured",["Algorithm","Reference reads","Measured reads","Difference"],
                   [[LABELS[r["method"]],fmt(v(r,"theory_table_reads")),fmt(v(r,"table_reads")),fmt(v(r,"theory_read_delta"))] for r in main],"Reference no-reuse model; excludes temporary I/O.")
        b=[3,5,10,18];rs=[self.get("block_budget","block",block_pages=x) for x in b]
        f,a=plt.subplots(figsize=(7.2,4),layout="constrained")
        x=np.arange(4);a.bar(x-.18,[v(r,"theory_table_reads") for r in rs],.36,label="Reference model",fc="white",ec=GRAY,hatch="//")
        a.bar(x+.18,[v(r,"table_reads") for r in rs],.36,label="Measured",color=COLORS["block"])
        a.set(xticks=x,xticklabels=[str(x) for x in b],xlabel="Block parameter B (pages)",ylabel="Base-table page reads")
        style(a);a.legend(frameon=False)
        self.save(f,"P14_block_io","measured","E5 512 x 512; B is the block parameter, separate from BufferPool capacity.")
        self.table("P14_block_table",["Outer batch pages","Inner scans","Working set (KiB)","Median (ms)"],
                   [[str(x-2),fmt(v(r,"inner_scans")),f'{v(r,"work_peak_bytes")/1024:.2f}',f"{ms(r):.2f}"] for x,r in zip(b,rs)],"E5; all have 262144 predicate comparisons.")
        caps=[5,16,64,256]
        f,axs=plt.subplots(1,2,figsize=(10,4.5))
        for m in METHODS:
            rs=[self.get("cache",m,capacity=c,policy="lru") for c in caps]
            for a,y in zip(axs,([v(r,"table_reads") for r in rs],[ms(r) for r in rs])):
                a.plot(caps,y,color=COLORS[m],marker=MARKERS[m],ls=LINES[m],lw=1.6,ms=5,label=LABELS[m])
        for a,y,t in zip(axs,["Base-table page reads","Execution time (ms)"],["(a) Page reads","(b) Runtime"]):
            a.set(xscale="log",yscale="log",xticks=caps,xticklabels=[str(x) for x in caps],xlabel="Buffer capacity (pages, log scale)",ylabel=y+" (log scale)")
            a.set_title(t,loc="left");style(a)
        # A single legend; several page-read curves coincide exactly.
        f.legend(*axs[1].get_legend_handles_labels(),frameon=False,fontsize=9,loc="lower center",ncol=5)
        f.subplots_adjust(left=.10,right=.97,bottom=.23,top=.91,wspace=.34)
        self.save(f,"P15_cache_effect","measured","E4, LRU, 1024 x 1024. Log x/y; coincident read curves are expected.")
        a16=self.get("cache","none",capacity=16,policy="lru");a256=self.get("cache","none",capacity=256,policy="lru")
        self.table("P15_cache_basic",["Metric","16 pages","256 pages"],
                   [["Base-table reads",fmt(v(a16,"table_reads")),fmt(v(a256,"table_reads"))],
                    ["Predicate comparisons",fmt(v(a16,"comparisons")),fmt(v(a256,"comparisons"))],
                    ["Runtime (ms)",f"{ms(a16):.2f}",f"{ms(a256):.2f}"]],"E4 Basic NLJ; median.")
        self.table("A12_cache_policy",["Policy","Capacity","Algorithm","Base reads","Hit rate (%)","Median (ms)"],
                   [[p,c,LABELS[m],fmt(v(r,"table_reads")),f'{100*v(r,"hit_rate"):.3f}',f"{ms(r):.2f}"]
                    for p in ("lru","clock") for c in caps for m in METHODS
                    for r in [self.get("cache",m,capacity=c,policy=p)]],
                   "Full E4 policy matrix; use CSV to select rows for a slide. No universal LRU/CLOCK ranking.")
        workloads=["disjoint","sparse","unique","duplicates","skew"]
        names=["Disjoint","Partial","Unique","Duplicates","Skewed"]
        f,a=plt.subplots(figsize=(8.3,4.3),layout="constrained")
        for j,m in enumerate(METHODS):
            rs=[self.get("scale",m,left_rows=512) if w=="unique" else self.get("distribution",m,workload=w) for w in workloads]
            x=np.arange(5)+(j-2)*.12
            a.scatter(x,[ms(r) for r in rs],marker=MARKERS[m],color=COLORS[m],s=37,label=LABELS[m])
        sample=[self.get("scale","none",left_rows=512) if w=="unique" else self.get("distribution","none",workload=w) for w in workloads]
        a.set(yscale="log",xticks=np.arange(5),xticklabels=[n+"\nK="+fmt(v(r,"result_rows")) for n,r in zip(names,sample)],
              ylabel="Execution time (ms, log scale)",xlabel="Key distribution and output cardinality K")
        style(a);a.legend(frameon=False,ncol=2,loc="best")
        self.save(f,"P16_distribution_runtime","measured","E2 512 x 512, categorical dot plot, log y. Unique condition reused from E1.")
        ds=[(self.get("scale","hash",left_rows=512) if w=="unique" else self.get("distribution","hash",workload=w),
             self.get("scale","index",left_rows=512) if w=="unique" else self.get("distribution","index",workload=w)) for w in workloads]
        self.table("P16_output_cost",["Distribution","Output rows","Hash (ms)","Indexed temp reads"],
                   [[n,fmt(v(h,"result_rows")),f"{ms(h):.2f}",fmt(v(i,"temp_reads"))] for n,(h,i) in zip(names,ds)],"E2; output cardinality and skew vary jointly.")
        f,a=plt.subplots(figsize=(7.0,3.8),layout="constrained")
        x=np.arange(2)
        for j,(l,r,label) in enumerate([(128,1024,"Right: 1024 rows"),(1024,128,"Right: 128 rows")]):
            y=[v(self.get("asymmetry",m,left_rows=l,right_rows=r),"work_peak_bytes")/1024 for m in ("hash","index")]
            a.bar(x+(j-.5)*.34,y,.34,fc=COLORS["hash"] if j==0 else "white",ec=COLORS["hash"],hatch=None if j==0 else "//",label=label)
        a.set(xticks=x,xticklabels=["Hash Join","Indexed NLJ"],ylabel="Estimated working set (KiB)")
        style(a);a.legend(frameon=False)
        self.save(f,"P17_build_side_memory","measured","E3; smaller right input reduces estimated build-side working set.")
        rs=[self.get("asymmetry","none",left_rows=l) for l in (128,1024)]
        self.table("P17_basic_asymmetry",["Metric","Left 128 / Right 1024","Left 1024 / Right 128"],
                   [[label,*[fmt(v(r,k)) for r in rs]] for label,k in [("Inner scans","inner_scans"),("Predicate comparisons","comparisons"),("Base-table reads","table_reads")]],"E3 Basic NLJ; same input cardinality product.")
        self.table("P18_comparison",["Algorithm","Mechanism","Main extra resource","Supported join condition"],[
            ["Basic NLJ","Pairwise predicate","Current input records","Inner; non-equality supported"],
            ["Block NLJ","Batch reuse","Outer record batch","Inner; non-equality supported"],
            ["Indexed NLJ","Ordered lookup","Temporary index and row file","Cross-input equality"],
            ["Sort-Merge","Sort then merge","Sorted input and duplicate run","Cross-input equality"],
            ["Hash Join","Build / probe","Right-side hash structure","Cross-input equality"]],"Current implementation scope, not an experimentally proven ranking of all conditions.")
        self.table("P09_resource_limits",["Resource","Configuration","Meaning"],[
            ["Page capacity","256 B; record limit 230 B","Stored record / page"],
            ["BufferPool","Configurable pages; LRU / CLOCK","Cached base-table pages"],
            ["Work memory","16 MiB default estimated cap","Per-operator tracked working set"]],"Source-based configuration; not process RSS.")
        self.table("P11_experiment_setup",["Item","Setting"],[
            ["Methods","5; Basic NLJ baseline"],["Named conditions",str(self.meta["groups"]//5)],
            ["Repeats",str(self.meta["repeats"])],["Runs",str(self.meta["runs"])],
            ["Build","Debug; profiling enabled"],["Verification","Independent multiset and operator identity"]],"Formal archived experiment.")
        self.table("P03_lab_content",["Lab","Implementation area"],[
            ["Lab 1","Pages, records, buffer management"],["Lab 2","WAL, rollback, ARIES recovery"],
            ["Lab 3","MVCC, locks, transaction isolation"],["Lab 4","Iterator execution, sorting, joins"],
            ["Lab 5","Predicate / join pushdown, join ordering"]],"Scope of course-final, not persistent B+ tree.")
        self.table("P04_dependencies",["Object","Selected dependencies"],[
            ["Catalog","BufferPool; LogManager"],["BufferPool","Disk; LogManager"],
            ["LogManager","Disk; TransactionManager"],["TransactionManager","LockManager"]],"Constructor dependencies; reverse references omitted.")

def canvas(w,h):
    f,a=plt.subplots(figsize=(w,h));a.set(xlim=(0,w),ylim=(0,h));a.axis("off");return f,a

def box(a,x,y,w,h,t,c=GRAY,bold=False):
    a.add_patch(Rectangle((x-w/2,y-h/2),w,h,fc="white",ec=c,lw=1.1))
    a.text(x,y,t,ha="center",va="center",fontsize=10,weight="bold" if bold else "normal")

def edge(a,p,q,c=GRAY,arrow=True,style="-"):
    a.add_patch(FancyArrowPatch(p,q,arrowstyle="-|>" if arrow else "-",mutation_scale=10,
                                lw=1.0,color=c,linestyle=style,shrinkA=0,shrinkB=0))

def path(a,pts,c=GRAY,arrow=True,style="-"):
    for i,(p,q) in enumerate(zip(pts,pts[1:])):
        edge(a,p,q,c,arrow and i==len(pts)-2,style)

def style(a,axis="y"):
    a.set_axisbelow(True);a.grid(axis=axis,color="#DCE3E9",lw=.65,ls="--")
    a.tick_params(direction="out",length=3)

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--source",type=Path,default=DEFAULT)
    p.add_argument("--output",type=Path,default=DEFAULT.parent/"ppt_figures")
    args=p.parse_args()
    if args.output.exists() and any(args.output.iterdir()):
        p.error("Output is not empty; use a new directory to preserve previous figures.")
    args.output.mkdir(parents=True,exist_ok=True)
    f=Figures(args.source,args.output)
    f.diagrams();f.measurements()
    manifest={"source_revision":f.meta["revision"],"source_sha256":{n:digest(args.source/n) for n in ("join_raw.csv","join_summary.csv","COMPLETE.json")},
              "formats":["SVG editable text","PNG 300 dpi","CSV for tables"],
              "labels":"English technical labels; Chinese narrative belongs in slides",
              "figures":f.manifest}
    (args.output/"MANIFEST.json").write_text(json.dumps(manifest,indent=2)+"\n",encoding="utf-8")
    print(f"PASS: {len(f.manifest)} figure/table items; {args.output}")

if __name__=="__main__":
    main()
