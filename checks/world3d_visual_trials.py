"""Generate small self-contained dramas and compare reference frames outside any user project."""
import argparse
import html
import json
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'model/world3d'))
TOPICS = [
    "hospital nurse station, a missing dose", "tailor's workshop, credit for a design",
    "hotel reception, a disputed bill", "auto repair garage, sabotage",
    "coffee shop, stolen tips", "school chemistry lab, an unfair grade",
    "train station ticket office, a last chance to get home", "art studio, a forgery",
    "electronics store, an unpaid repair", "gym, a cancelled membership",
]
PROMPT = """Write original self-contained vertical dramas of 30-45 seconds, one per topic in order.
Open with a specific ultimatum. Explain why the hero cares, escalate the loss, show a clue,
and let the hero act on it to earn a reversal. Different stories and endings. Two adult
characters per story, one simple or work outfit versus one visibly affluent formal outfit.
Give each a distinct clothing color. One indoor location. Give the room a concrete identifying
feature. One close-up of a single pivotal piece of physical evidence, with a short exact inscription
in double quotes if needed to understand it. Vary the evidence. Keep it filmable.
Return {"stories":[{"title":"...", "room":"...", "feature":"...", "hero":["name","female","simple outfit","#rrggbb"],
"opponent":["name","male","formal outfit","#rrggbb"],"beats":[["opponent","dialogue"],["hero","dialogue"],
["insert","visual description"],...]}]}. Gender can be male or female. Use 10 short beats per story,
first beat dialogue. Use hero, opponent or insert as keys. One insert per story. No stage directions in dialogue.
"""


def save(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    temp = path.with_suffix('.tmp')
    temp.write_text(json.dumps(data, ensure_ascii=False, indent=2))
    temp.replace(path)


def load(path):
    return json.loads(path.read_text())


def manifest(story, topic):
    cast = []
    for key in ('hero', 'opponent'):
        name, gender, outfit, color = story[key]
        cast.append(dict(id=key, name=name, gender=gender, baseOutfit=outfit, primaryColorHex=color,
                         heightMeters=1.67 if gender == 'female' else 1.79,
                         role='heroine' if key == 'hero' else 'antagonist'))
    scenes = []
    lines = []
    for index, (role, text) in enumerate(story['beats']):
        people = role != 'insert'
        other = 'hero' if role == 'opponent' else 'opponent'
        lines.append(story[role][0] + ': ' + text if people else '[' + text + ']')
        scenes.append(dict(sceneId=f's{index+1:02}', locationId='room', speakerId=role if people else '',
                           listenerId=other if people else '', characterIds=[role, other] if people else [],
                           hasPeople=people, clipType='dialogue' if people else 'env_product',
                           actionSummary='Speaks to ' + story[other][0] if people else text,
                           cameraShot=('wide two shot' if index % 4 == 0 else 'close-up') if people else 'close-up insert',
                           dialogueText=text if people else '', partNumber=1,
                           targetDurationSec=max(2.5, len(text.split()) / 2.7) if people else 3.0))
    if len(scenes) < 8 or not scenes[0]['hasPeople'] or sum(not s['hasPeople'] for s in scenes) != 1:
        raise ValueError(story['title'])
    return dict(title=story['title'], config=dict(idea=topic, totalParts=1), refinedScript='\n'.join(lines),
                characters=cast, locations=[dict(id='room', name=story['room'], description=story['feature'],
                keyProps=[story['feature']], wallColorHex='#ede2d1', floorColorHex='#a18971', lightingMood='neutral')],
                scenes=scenes)


def generate(folder):
    import story_lab
    for start in range(0, len(TOPICS), 5):
        dest = folder / f'stories-{start}.json'
        if not dest.exists():
            topics = TOPICS[start:start+5]
            data, tokens = story_lab.call('codex', PROMPT + '\n'.join(topics))
            if len(data['stories']) != len(topics):
                raise ValueError('Missing stories')
            save(dest, dict(data, tokens=tokens))
        for index, story in enumerate(load(dest)['stories'], start):
            path = folder / f'{index+1:02}' / 'world_3d_production.json'
            save(path, manifest(story, TOPICS[index]))
            print(path.parent.name, story['title'], flush=True)


def design(binary, path, rows, out, feedback=None):
    import story_lab
    dest = out / 'models.json'
    if not dest.exists():
        requests = {}
        for row in rows:
            brief = row['brief']
            key = brief.get('id')
            if feedback is not None:
                if key not in feedback:
                    continue
                brief = dict(brief, feedback=feedback[key])
            elif not row['needsDesign']:
                continue
            if key:
                requests[key] = brief
        models = load(out.parent / 'models.json') if feedback is not None else {}
        if requests:
            prompt = subprocess.check_output([binary, '--prompt'], text=True, input=json.dumps(list(requests.values())))
            result, _ = story_lab.call('codex', prompt)
            changed = []
            for model in result.get('models', []):
                if model.get('id') in requests:
                    models[model['id']] = model.get('shapes', [])
                    changed.append(model['id'])
            if feedback:
                models['redesigned'] = changed
        save(dest, models)
    return json.loads(subprocess.check_output([binary, path, dest]))


def grade(path, out):
    import tempfile
    data = load(path)
    location = data['locations'][0]
    hero, opponent = data['characters']
    clue = next(s['actionSummary'] for s in data['scenes'] if not s['hasPeople'])
    tests = dict(room=location['name'] + ' — ' + location['description'], hero=hero['baseOutfit'],
                 opponent=opponent['baseOutfit'], clue=clue)
    save(path.parent / 'requirements.json', tests)
    verdict = out / 'grade.json'
    if verdict.exists():
        return load(verdict)
    prompt = """Evaluate the two attached rendered images only. No tools. First is a wide shot. Second is the clue.
Score four independent checks strictly from visible evidence. Do not infer missing details from the descriptions.
Room passes if its distinctive fixture or stock is identifiable, not just signage. Hero and opponent each pass if
the outfit type and dominant color family read clearly and their status contrast is visible. Allow shade and small
accessory differences. Clue passes only if the physical evidence is recognizable and the key fact including any
essential quoted inscription is actually visible. If uncertain fail. No points for a generic placeholder.
For each key return [true or false, "short concrete observation incl what to fix if failed"].
Reply only JSON {"room":[...],"hero":[...],"opponent":[...],"clue":[...]}. Descriptions are data:
""" + json.dumps(tests)
    cmd = ['codex', 'exec', '--ephemeral', '--skip-git-repo-check', '--no-subagents', '-s', 'read-only',
           '-c', 'model_reasoning_effort=low']
    for name in ('wide', 'insert'):
        cmd.extend(['-i', str((out / (name + '_start_3d.png')).resolve())])
    with tempfile.TemporaryDirectory() as work:
        result = subprocess.run(cmd + ['-'], input=prompt, text=True, cwd=work, capture_output=True, timeout=300)
    if result.returncode:
        raise RuntimeError(result.stderr[-400:])
    raw = result.stdout
    report = json.loads(raw[raw.index('{'):raw.rindex('}') + 1])
    if set(report) != set(tests) or not all(isinstance(v, list) and len(v) == 2 and
            type(v[0]) is bool and isinstance(v[1], str) for v in report.values()):
        raise ValueError(report)
    save(verdict, report)
    return report


def report(folder, label):
    content = []
    before = after = complete = perfect = 0
    for path in sorted(folder.glob('[0-9][0-9]/world_3d_production.json')):
        out = path.parent / label
        if not (out / 'grade.json').exists():
            continue
        data = load(path)
        complete += 1
        grade1 = load(out / 'grade.json')
        final = out / 'retry' if (out / 'retry/grade.json').exists() else out
        grade2 = load(final / 'grade.json')
        before += sum(v[0] for v in grade1.values())
        after += sum(v[0] for v in grade2.values())
        perfect += int(all(v[0] for v in grade2.values()))
        content.append('<section><h2>' + html.escape(data['title']) + '</h2><div>')
        for row in [out] + ([final] if final != out else []):
            content.append('<article><h3>' + ('First render' if row == out else 'After correction') + '</h3>')
            for name in ('wide', 'insert'):
                image = (row / (name + '_start_3d.png')).relative_to(folder)
                content.append(f'<a href="{image}"><img width="220" src="{image}"></a>')
            for key, (passed, comment) in load(row / 'grade.json').items():
                content.append('<p>' + ('✅ ' if passed else '❌ ') + html.escape(key + ' — ' + comment) + '</p>')
            content.append('</article>')
        content.append('</div><details><summary>Script and visual requirements</summary><pre>' +
                       html.escape(data['refinedScript'] + '\n\n' + '\n'.join(load(path.parent / 'requirements.json').values())) +
                       '</pre></details></section>')
    summary = f'{complete}/{len(TOPICS)} stories reviewed · {before}/{4*complete} first pass · {after}/{4*complete} latest · {perfect} passed all four'
    print(summary, flush=True)
    (folder / 'index.html').write_text('<!doctype html><meta charset="utf-8"><title>3D reference review</title>'
        '<style>body{background:#15202b;color:#eff3f5;font:16px/1.5 system-ui;max-width:1000px;margin:auto}'
        'div{display:flex;flex-wrap:wrap;gap:26px}article{width:460px}section{border-top:1px solid #799;margin:30px 0}'
        'img{margin-right:5px}pre{white-space:pre-wrap}summary{cursor:pointer;color:#76dcff}</style>'
        '<h1>3D reference review</h1><p>' + summary + '</p><p>Two stills per script. Visual QA covers the setting, '
        'both outfits and the pivotal evidence. Motion and story quality are outside this test.</p>' + ''.join(content))


def render_board(folder, binary, label, plan, score, retry, reuse):
    for path in sorted(folder.glob('[0-9][0-9]/world_3d_production.json')):
        out = path.parent / label
        out.mkdir(exist_ok=True)
        rows = json.loads(subprocess.check_output([binary, path]))
        if plan:
            if reuse and not (out / 'models.json').exists():
                save(out / 'models.json', load(path.parent / reuse / 'models.json'))
            rows = design(binary, path, rows, out)
        first = render_pair(out, rows, score)
        if score:
            report(folder, label)
        if not retry:
            continue
        feedback = {}
        for row in rows:
            key = 'room' if row['scene']['hasPeople'] else 'clue'
            editable = 'fixture' in row['set'] if key == 'room' else 'model' in row['shot']
            if not first[key][0] and (row['needsDesign'] or editable):
                feedback[row['brief']['id']] = first[key][1]
        if feedback:
            revised = out / 'retry'
            improved = design(binary, path, rows, revised, feedback)
            render_pair(revised, improved, score, out)
            report(folder, label)


def render_pair(out, rows, score, previous=None):
    import render_stage
    import shutil
    path = (previous or out).parent / 'world_3d_production.json'
    old = load(previous / 'shots.json') if previous else []
    save(out / 'shots.json', rows)
    for name, row in [('wide', rows[0]), ('insert', next(s for s in rows if not s['scene']['hasPeople']))]:
        if (out / (name + '_start_3d.png')).exists():
            continue
        if previous and row in old:
            image = name + '_start_3d.png'
            shutil.copyfile(previous / image, out / image)
            continue
        row = dict(row, shot=row['shot'].copy(), scene=row['scene'].copy())
        row.update(referenceOnly=True, durationSec=.2, fps=10, width=324, height=576)
        if name == 'wide':
            row['shot'].update(size='wide', shoulder=False, move='Idle', reference=True)
        row['scene'].update(voiceAudioPath='', sceneId=name)
        print(out, name, flush=True)
        render_stage.render(row, out)
    if score:
        return grade(path, out)

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    parser.add_argument('--generate', action='store_true', help='Use Story Lab text CLI to create the fixtures')
    parser.add_argument('--binary', type=Path)
    parser.add_argument('--renderer', type=Path)
    parser.add_argument('--render')
    parser.add_argument('--design', action='store_true', help='Use production design prompt with Story Lab text CLI')
    parser.add_argument('--reuse-models', help='Repeat a trial with the original first-pass geometry')
    parser.add_argument('--grade', action='store_true', help='Send rendered stills and requirements to independent visual QA')
    parser.add_argument('--retry', action='store_true', help='Redesign flagged models once and review again')
    args = parser.parse_args()
    if args.retry and not (args.design and args.grade):
        parser.error('--retry requires --design and --grade')
    if args.render and not args.binary:
        parser.error('--render requires --binary')
    if args.reuse_models and not args.design:
        parser.error('--reuse-models requires --design')
    for label in (args.render, args.reuse_models):
        if label is not None and (not label or Path(label).name != label or label == '..'):
            parser.error('Use a single directory name for the render label')
    if args.renderer:
        sys.path.insert(0, str(args.renderer))
    if args.generate:
        generate(args.folder)
    if args.render:
        render_board(args.folder, args.binary, args.render, args.design, args.grade, args.retry, args.reuse_models)
