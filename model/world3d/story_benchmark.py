"""Compare two Story Lab workflows twice with fresh, counterbalanced Part 1 votes."""
import argparse
from collections import Counter
import concurrent.futures
import html
import json
from pathlib import Path
import re
import signal
from statistics import mean

import story_lab as lab


def screen(trial, pair, run):
    """Use opposite orders within each pair. Swap orders again on the second run."""
    if len(pair) != 2 or pair[0]["topic"] != pair[1]["topic"] or pair[0]["mode"] == pair[1]["mode"]:
        raise ValueError("Expected two different workflows for one brief")
    episodes = {r["mode"]: lab.parts(r["script"], trial.args.parts)[0] for r in pair}
    if len({lab.viewer_text(s) for s in episodes.values()}) != 2:
        raise ValueError("Identical Part 1 scripts")
    name = "pair-" + "-".join(r["mode"] for r in pair)
    votes = {provider: trial.audience(pair, step=name + "-" + provider, provider=provider,
                                      reverse=(run + i) % 2 == 0)
             for i, provider in enumerate(("codex", "agy"))}
    return dict(run=run, topic=pair[0]["topic"]["id"], votes=votes, episodes=episodes,
                scores={r["mode"]: r["score"] for r in pair},
                passes={r["mode"]: r["passed"] for r in pair})


def totals(results, modes):
    topics = sorted({row["topic"] for row in results})
    counts = {}
    for topic in topics:
        pairs = [row for row in results if row["topic"] == topic]
        if sorted(p["run"] for p in pairs) != [1, 2] or any(set(p["votes"]) != {"codex", "agy"} for p in pairs):
            raise ValueError("Missing or repeated votes for " + topic)
        counts[topic] = Counter(v["winner"] for p in pairs for v in p["votes"].values())
    stats = {m: dict(mean=round(mean(r["scores"][m] for r in results), 2),
                     passed=sum(r["passes"][m] for r in results),
                     votes=sum(c[m] for c in counts.values()),
                     clear=sum(c[m] >= 3 for c in counts.values())) for m in modes}
    difference = mean(r["scores"][modes[1]] - r["scores"][modes[0]] for r in results)
    gain = round(difference, 2)
    return dict(stats=stats, counts=counts, gain=gain, no_pick=sum(c["none"] for c in counts.values()),
                target=stats[modes[1]]["clear"] >= 0.7 * len(topics) and difference >= 5)


def blind_page(results):
    """Self-contained reader test with no AI judgments or later episodes."""
    pairs = [dict(topic=r["topic"], episodes={mode: dict(first=lab.viewer_text(text, 15),
                                                         episode=lab.viewer_text(text))
                                            for mode, text in r["episodes"].items()}) for r in results]
    data = json.dumps(pairs, ensure_ascii=False).replace("<", "\\u003c")
    return '''<!doctype html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width">
<title>Which story would you keep watching?</title>
<style>
body{max-width:1080px;margin:2em auto;padding:0 1em;color:#173044;background:#f6f5f0;font:17px/1.5 system-ui}
#pair{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(100%,400px),1fr));gap:1em}
section{background:white;padding:1em}pre{font:18px/1.5 Georgia;white-space:pre-wrap;overflow-wrap:anywhere}
textarea{width:100%;max-width:100%;box-sizing:border-box;font:inherit;padding:.5em}
button{color:white;background:#06675d;font:inherit;border:0;border-radius:.3em;padding:.6em 1em;cursor:pointer;margin:.3em 0}
#finish{background:#465668}h1{font:2em Georgia}#status{font-weight:bold;color:#06675d}
</style><main><p id="status"></p><h1>Which story would you keep watching?</h1>
<p id="guide">Read both openings. Can you tell who stands to lose what and why the hero cares?
The first 15 seconds are approximate. Your answers stay on this page until you close or reload it.</p>
<div id="pair"><section><b>A</b><pre></pre></section><section><b>B</b><pre></pre></section></div>
<label id="note">What did you understand? What was confusing? (optional)<textarea rows="2"></textarea></label>
<div id="actions"><button id="more">Read both first episodes</button>
<span id="vote" hidden><button>Continue A</button> <button>Continue B</button> <button>Neither</button></span>
<button id="finish" hidden>Finish early</button></div><pre id="results"></pre></main>
<script>
const pairs = ''' + data + ''';
const el = id => document.getElementById(id);
const notes = document.querySelector("textarea"), votes = [];
function shuffle(a){
    for(let i=a.length-1;i>0;i--){
        const j=Math.floor(Math.random()*(i+1));
        [a[i],a[j]]=[a[j],a[i]];
    }
    return a;
}
shuffle(pairs);
let order;
function show(full){
    const row=pairs[votes.length];
    if(!full) {
        order=shuffle(Object.keys(row.episodes));
        notes.value="";
    }
    el("status").textContent="Story "+(votes.length+1)+" of "+pairs.length+(full?" · Part 1":" · Opening");
    document.querySelectorAll("section pre").forEach((node,i)=>{
        node.textContent=row.episodes[order[i]][full?"episode":"first"];
    });
    el("more").hidden=full;
    el("vote").hidden=!full;
    el("finish").hidden=!votes.length;
    window.scrollTo(0,0);
}
function finish(){
    for(const id of ["pair","actions","note"]) el(id).style.display="none";
    el("status").textContent=votes.length+" of "+pairs.length+" stories reviewed";
    el("guide").textContent="Copy these results before closing. Nothing has been sent.";
    el("results").textContent=votes.map((v,i)=>
        (i+1)+". "+v.topic+" · A = "+v.order[0]+" · B = "+v.order[1]+" · Chose "+v.choice+"\\n"+v.note
    ).join("\\n\\n");
    window.scrollTo(0,0);
}
el("more").onclick=()=>show(true);
el("finish").onclick=finish;
document.querySelectorAll("#vote button").forEach((b,i)=>b.onclick=()=>{
    votes.push({topic:pairs[votes.length].topic,order,choice:order[i]||"neither",note:notes.value});
    if(votes.length===pairs.length) finish();
    else show(false);
});
show(false);
</script></html>'''


def report(root, modes, results):
    results.sort(key=lambda p: (p["topic"], p["run"]))
    summary = totals(results, modes)
    path = root / ("-vs-".join(modes) + ".html")
    lab.save(path.with_suffix(".json"), dict(**summary, pairs=results))
    esc = html.escape
    page = ['''<!doctype html><meta charset="utf-8"><meta name="viewport" content="width=device-width">
<title>Story Lab · Paired screenings</title><style>
body{font:17px/1.55 system-ui;max-width:1100px;margin:3rem auto;padding:0 1rem;color:#203147;background:#f6f7fa}
.pair{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(100%,380px),1fr));gap:1.6em}
pre{white-space:pre-wrap;font:17px/1.55 Georgia;overflow-wrap:anywhere}details{margin:.5rem 0}
table{width:100%;text-align:left}td,th,details{padding:.65rem;background:white}summary{cursor:pointer;font-weight:600}
b,a{color:#007564}summary:hover{color:#016254}h2{margin-bottom:0}</style>
<h1>Would you watch Part 2?</h1>
<p>Two runs per story. Codex and Gemini each saw anonymous Part 1 scripts in opposite orders, reversed again
in the second run. Each could choose neither. These are AI preferences. No video or audience retention was tested.</p>
<p>The target requires at least three votes out of four on 70% of topics and a five-point mean gain in the
separate opening, episode and arc assessments.</p>
<table><tr><th>Workflow<th>Votes<th>Clear wins<th>Mean / 100<th>Passed</tr>''']
    for mode, s in summary["stats"].items():
        page.append(f'<tr><td>{esc(mode)}<td>{s["votes"]}/{2*len(results)}<td>{s["clear"]}/{len(results)//2}'
                    f'<td>{s["mean"]}<td>{s["passed"]}/{len(results)}</tr>')
    page.append(f'</table><p>{summary["no_pick"]} votes for neither · {summary["gain"]:+.2f} points · '
                + ('Target reached' if summary["target"] else 'Below target') + '</p>'
                '<p>Scripts and detailed scores · <a href="run-1/report.html">Run 1</a> · '
                '<a href="run-2/report.html">Run 2</a></p>')
    for run in (1, 2):
        test = root / f"{path.stem}-blind-{run}.html"
        test.write_text(blind_page([p for p in results if p["run"] == run]), encoding="utf-8")
        page.append(f'<a href="{test.name}">Try the blind reader test for run {run}</a> ')
    for topic, count in summary["counts"].items():
        page.append(f'<details><summary>{esc(topic.title())} · '
                    + ' · '.join(f'{esc(m)} {count[m]}' for m in [*modes, "none"]) + '</summary>')
        for pair in results:
            if pair["topic"] != topic:
                continue
            page.append(f'<h3>Run {pair["run"]}</h3><div class="pair">')
            for mode in modes:
                page.append(f'<section><b>{esc(mode)} · {pair["scores"][mode]}/100</b>'
                            f'<pre>{esc(pair["episodes"][mode])}</pre></section>')
            page.append('</div>')
            for provider, v in pair["votes"].items():
                page.append(f'<p><b>{esc(provider)} chose {esc(v["winner"])}</b> {esc(v["why"])}'
                            f'<br><em>{esc(v["concern"])}</em></p>')
        page.append('</details>')
    path.write_text("\n".join(page), encoding="utf-8")
    print(json.dumps(summary, ensure_ascii=False))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    parser.add_argument("--modes", nargs=2, default=["revised", "audition"])
    parser.add_argument("--jobs", type=int, choices=range(1, 7), default=2)
    parser.add_argument("--cached-only", action="store_true")
    args = parser.parse_args()
    for m in args.modes:
        if not re.fullmatch(r"[a-z]+", m):
            parser.error("Invalid mode")
    signal.signal(signal.SIGTERM, lab.cancel)
    signal.signal(signal.SIGINT, lab.cancel)
    pairs, previous = [], {}
    for run in (1, 2):
        output = args.root / f"run-{run}"
        data = json.loads((output / "results.json").read_text(encoding="utf-8"))
        config = argparse.Namespace(output=output, cached_only=args.cached_only, **data["settings"])
        rows = {(r["topic"]["id"], r["mode"]): r for r in data["results"]}
        topics = sorted({k for k, _ in rows})
        if data["errors"] or not topics or len(topics) != data["topics"] or len(rows) != len(data["results"]):
            parser.error("Incomplete run")
        if run == 2 and (settings != data["settings"] or set(previous) != set(topics)):
            parser.error("Runs must use identical settings and topics")
        settings = data["settings"]
        for key in topics:
            if not re.fullmatch(r"[a-zA-Z0-9_-]+", key):
                parser.error("Invalid topic ID")
            if any((key, mode) not in rows for mode in args.modes):
                parser.error("Both modes must be available for " + key)
            pair = [rows[key, m] for m in args.modes]
            if run == 2:
                for a, b in zip(previous[key], pair):
                    if a["topic"] != b["topic"] or a["script"] == b["script"]:
                        parser.error("Expected fresh scripts for the same topic in both runs")
            previous[key] = pair
            pairs.append((lab.Trial(pair[0]["topic"], config), pair, run))
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        results = list(pool.map(lambda p: screen(*p), pairs))
    report(args.root, args.modes, results)


if __name__ == "__main__":
    main()
