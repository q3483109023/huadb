"""Run the teaching workload in a disposable database and render its trace."""
import argparse
import csv
import json
import os
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent


def capture(shell):
    sql = (HERE / "demo.sql").read_text(encoding="utf-8")
    with tempfile.TemporaryDirectory(prefix="huadb-replay-") as work:
        trace = Path(work) / "events.csv"
        run = subprocess.run(
            [shell, "-s"], input=sql, cwd=work, text=True, capture_output=True,
            env={**os.environ, "HUADB_SQL_TRACE": str(trace)}, check=True,
        )
        if run.stderr:
            raise SystemExit(run.stderr)
        if not trace.exists():
            raise SystemExit("未采集到事件。请使用本分支构建的 shell。")
        with trace.open(encoding="utf-8", newline="") as stream:
            events = list(csv.reader(stream))
    for event in events:
        event[2] = "src/" + event[2].rsplit("/src/", 1)[-1].removeprefix("src/")
    results = [out.split() for _, _, _, _, action, _, out in events if action == "终端结果"]
    expected = "student_name team_name points Ada Red 87 Di Blue 87".split()
    if results.count(expected) != 2 or results[-1] != "student.name student.score Cy 55 Fay 99".split():
        raise SystemExit("查询或回滚结果与演示数据不一致。\n" + run.stdout)
    return events


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--shell", type=Path, default=HERE.parents[1] / "build/debug/bin/shell")
    parser.add_argument("--output", type=Path, default=Path("huadb-replay.html"))
    args = parser.parse_args()
    events = capture(args.shell.resolve())
    payload = json.dumps(events, ensure_ascii=False).replace("<", "\\u003c")
    template = (HERE / "viewer.html").read_text(encoding="utf-8")
    args.output.write_text(template.replace("/*EVENTS*/[]", payload), encoding="utf-8")
    print(f"{len(events)} 个事件 · {args.output.resolve()}")


if __name__ == "__main__":
    main()
