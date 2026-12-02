"""Render one saved case side by side for the selected runs. Requires Python 3."""
import argparse
from html import escape
import json
from pathlib import Path

root = Path(__file__).resolve().parent
cli = argparse.ArgumentParser()
cli.add_argument("case")
cli.add_argument("output", type=Path)
cli.add_argument("results", type=Path, nargs="+")
args = cli.parse_args()
case = json.loads((root / "cases.json").read_text(encoding="utf-8"))[args.case]
labels = {"baseline":"基线","round1":"第一轮","round2":"第二轮"}
steps = {"A":"外观分析","G":"提交生图","D":"图片下载"}
cards = []
for source in args.results:
    data = json.loads(source.read_text(encoding="utf-8"))
    row = next(r for r in data["rows"] if r["id"] == args.case)
    events = "".join(f'<tr><td>{steps[t["step"]]}</td><td>{t["method"]}</td><td>{t["http"]}</td></tr>'
                     for t in row["trace"])
    values = [("返回图片","已取得" if row["image_matches"] else "无"),
              ("分析降级","是" if row["fallback"] else "否"),("返回名称",row["name"] or "—"),
              ("提示",row["error"] or "—"),("任务耗时",f'{row["ms"]:.2f} ms')]
    values = "".join(f'<dt>{a}</dt><dd>{escape(b)}</dd>' for a,b in values)
    passed = row["status"] == "pass"
    cards.append(f'<article><header>{escape(labels.get(source.stem,source.stem))} '
                 f'<code>{data["revision"][:7]}</code><strong class="s{int(passed)}">'
                 f'{"通过" if passed else "未通过"}</strong></header><dl>{values}</dl>'
                 f'<table><thead><tr><th>调用步骤</th><th>方法</th><th>HTTP</th></tr></thead>{events}</table></article>')
style = """*{box-sizing:border-box}body{margin:0;background:#f3f5f7;color:#1b2935;font:20px/1.48 "Microsoft YaHei",sans-serif}
main{padding:24px 28px;width:1050px}h1{font-size:28px;margin:0}p{margin:4px 0 18px;color:#435562}
section{display:flex;gap:18px}article{background:white;border:1px solid #cdd5d9;padding:16px;flex:1;min-width:0}
header{font-size:22px;font-weight:700}code{font-size:16px;color:#62717b}strong{float:right;font-size:17px}
.s1{color:#14664b}.s0{color:#a33929}dl{display:grid;grid-template-columns:108px 1fr;gap:4px;margin:14px 0}
dt{color:#506673}dd{margin:0;overflow-wrap:anywhere}table{border-collapse:collapse;width:100%;font-size:18px}
td,th{text-align:left;padding:3px 6px;border-top:1px solid #d6dce0}th{font-weight:500;color:#526674}"""
page = (f'<!doctype html><html lang="zh-CN"><meta charset="utf-8"><title>{args.case} 评测记录</title>'
        f'<style>{style}</style><main><h1>{args.case} · {escape(case["title"])}</h1>'
        f'<p>判断规则　{escape(case["rule"])}</p><section>{"".join(cards)}</section></main></html>')
args.output.write_text(page,encoding="utf-8")
