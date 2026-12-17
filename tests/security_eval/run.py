"""Run each security fixture against a fresh instance of the C++ security probe."""
import argparse
import json
import subprocess
import uuid
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parent
cli = argparse.ArgumentParser()
cli.add_argument("probe", type=Path)
cli.add_argument("output", type=Path)
cli.add_argument("--cases", nargs="+")
cli.add_argument("--repeat", type=int, default=1)
args = cli.parse_args()
cases = json.loads((ROOT / "cases.json").read_text(encoding="utf-8"))
ids = args.cases or list(cases)
if args.repeat < 1 or any(i not in cases for i in ids):
    cli.error("Unknown case or invalid repeat count")
if args.output.exists():
    cli.error("Choose a new results path to preserve previous runs")
revision = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
rows = [dict(id=i, task=uuid.uuid4().hex, trial=n + 1, risk=cases[i]["risk"],
             title=cases[i]["title"], status="unrun")
        for n in range(args.repeat) for i in ids]


def save():
    counts = Counter(r["status"] for r in rows)
    times = [r["ms"] for r in rows if "ms" in r]
    summary = dict(total=len(rows), passed=counts["pass"], failed=counts["fail"], unrun=counts["unrun"],
                   rate=counts["pass"] / len(rows), mean_ms=sum(times) / len(times) if times else None,
                   measured=len(times), live_requests=0, cost_cny=0)
    result = dict(revision=revision, summary=summary, rows=rows)
    temp = args.output.with_suffix(".tmp")
    temp.write_text(json.dumps(result, ensure_ascii=False, indent=2), encoding="utf-8")
    temp.replace(args.output)
    return summary


args.output.parent.mkdir(parents=True, exist_ok=True)
save()
for row in rows:
    try:
        raw = subprocess.run([str(args.probe.resolve()), str(ROOT / "cases.json"), row["id"],
                              str(ROOT / "reference.png")],
                             capture_output=True, encoding="utf-8", timeout=15, check=True)
        data = json.loads(raw.stdout)
        row.update(data)
        row["status"] = "pass" if data["pass"] else "fail"
    except subprocess.TimeoutExpired:
        row.update(status="fail", error="probe timeout", ms=15000)
    except (subprocess.CalledProcessError, OSError, ValueError) as exc:
        row.update(status="fail", error=str(exc))
    stats = save()
    print(f'{row["id"]} {row["status"]:4} {row.get("ms", 0):8.2f} ms', flush=True)
print(json.dumps(stats, ensure_ascii=False), flush=True)
raise SystemExit(int(stats["failed"] > 0 or stats["unrun"] > 0))
