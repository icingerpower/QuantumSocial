# World3D previews

Step 6 renders locally with WebGL 2 in Playwright Chromium and encodes with
FFmpeg. Install FFmpeg on the application PATH and use the same Python environment
that QuantumSocial sees.

```sh
python3 -m pip install numpy pillow playwright
python3 -m playwright install chromium
```

The first render needs network access to cache Three.js, studio lighting and the
requested [Avatar Studio models](https://github.com/memoriesrohit/avatar-studio)
under `$XDG_CACHE_HOME/quantumsocial/world3d` (normally
`~/.cache/quantumsocial/world3d`). The worker downloads additional cast models
as needed. Asset versions are pinned in `render_stage.py`. The cache includes
license notices. Chromium loads the stage from local files through a Playwright
route. It tries hardware acceleration first and falls back to software WebGL.

## Review before realistic generation

1. In Setup select Realistic, clear **3D generation only** and leave
   **Human validate 3D first** checked. Review is enabled by default. Each project saves its own choice.
2. Click **Run / Resume Part 1/N**. The writing steps plan the whole story and
   break it into scenes for every part. The renderer prepares Part 1 and its
   alternate openings, then pauses for review.
3. Filmstrip opens to **Preview 3D…**. Use the large review window to
   watch the full part. For Part 1, you can also compare, approve, reject, or
   generate openings. Refresh the full part preview after changing the opening.
4. Select the full part preview and click **Approve 3D and generate Part N**.
   The realistic pass sends its shots through the video generator pool selected
   in Setup. Shots that still need realistic video remain pending for resume.
5. Save Part 1 or export a copy for each approved opening. The main button now
   offers Part 2. Click it when you're ready to generate that part, and repeat
   for the rest of the story. The delivery selector can still open existing
   combined previews and videos.

## Persistence

`world_3d_production.json` stores the cast indices, sets and per-scene positions
and prop state in `world3dSceneSpec`. Stable character and location IDs keep
reverse shots and isolated rerenders in the same room. The worker reconstructs
the 3D geometry for each shot from this saved data. When changing the rendering
algorithm or asset mapping, update the renderer revision in `World3dStage.cpp`
so cached shots are refreshed.

The stage uses a finite cast, motion clips, furniture and four interior layouts.
The mouth follows speech volume. Review eyelines, hand contacts and facial
expressions before approving a part.

## Story Lab

In a new 3D World project, enter an idea, set the need, mechanism, duration and
part count, then open **Story Lab…**. Choose **Plan and revise** for a single
script with reader feedback. **Opening first** tests a short exchange and then
Part 1 before paying for the remaining writing. It needs two or more parts.
**Compare workflows** runs several approaches and a separate blind preference
test. Extra retries apply to the revised script only. These tests use text quota
on the CLI accounts shown in the dialog. They never call a renderer or publisher.

For multipart scripts, **Compare final edits** runs Plan and revise, Grounded
and Pickups, then asks a separate reader which Part 1 would earn the next
episode. Starting from scratch takes about 18 text calls. You can review each
script and choose a different one. Medium and high reasoning Codex edits
have ten-minute timeouts. The other steps have four-minute timeouts.

**Continuity** keeps both Clarity and a new edit where a first-time listener
retells Part 1 without a synopsis. The writer addresses missing links with
up to eight line replacements anywhere in the story. At least one must
change Part 1. A separate reader votes on the two episodes. This takes about
27 text calls from scratch, or six more with matching Clarity checkpoints.

**Story room** compares a specialist rewrite and a subsequent edit after two
first impressions. It takes about 24 text calls. **Compare Clarity and Story
room** adds Clarity to this screening for about 36 calls total. The optional
second reviewer repeats all three reviews on each finished candidate. It
adds three text calls per candidate, independent of the edit and blind vote.

Read the script alongside the evidence from the three review sessions. One sees
an estimated 15 seconds (2.5 words per second plus pauses and action beats).
The second sees Part 1 alone. Neither gets a title, premise, intended outcome
or future episodes. The continuity editor sees the whole script, selected need
and mechanism. The blind preference test shuffles Part 1 excerpts, withholds
the labels and scores, and allows the reviewer to decline all of them. A reader
pick can still have issues. These are editorial opinions, not retention estimates.

**Use selected script** saves a draft only into a project without an existing
script, opening or scenes. **Run / Resume** then starts at the scene breakdown.
The normal part boundaries and human 3D review setting still apply. Story Lab
estimates the dialogue budget. The scene breakdown and audio determine actual
timings, so check the 3D preview again after the opening has been adapted.

### Repeatable command-line comparisons

From the repository root, with Python 3, Codex and Antigravity (agy) on PATH,
signed into the intended accounts, run the following for the ten example topics.
The full comparison can make hundreds of text calls. For a cheaper run, use
one topic, `--modes revised` and `--repairs 0`.

```sh
python3 model/world3d/story_lab.py --output /tmp/qs-lab \
  --modes direct planned revised edited staged polished --repairs 2 --audience --jobs 2
```

- **direct** writes once from a short direction. This is a reduced control,
  independent of the production pipeline's existing review rounds.
- **planned** uses a short outline. **revised** reuses that draft, adds the
  three reviews and rewrites it once. **edited** revisits that exchange and
  story logic with a second editor. **adaptive** reports the highest passing
  score or best available score from revised and its bounded repairs.
- **staged** evaluates and locks short segments. **polished** adds a table read
  and a performance rewrite.
- **audition** generates three independent Part 1 drafts with different approaches
  to the reversal. An editor selects a pilot and gives two notes before the writer
  finishes the story. **rehearsal** tests three readings of the first exchange
  and rewrites that story using reader feedback.
- **grounded** gives **revised** a final pass on character motivation, plausible
  actions and stakes. With Codex it raises reasoning effort for this pass only.
  The Gemini writer keeps its selected model.
- **recut** rewrites Part 1 of **revised** while keeping the rest of the script.
  **pickups** changes up to five lines of **grounded** in response to the
  opening and episode reviews. **clarity** tests one further opening exchange
  on **pickups**. The Clarity option in the dialog also keeps the three preceding
  drafts available for comparison. It reuses matching checkpoints.
- **room** gives four separate readers the **revised** script to check
  logic, pressure, credible progress and episode endings. A lead writer
  combines their notes. **listener** edits Part 1 of **room** based on
  separate recollections of the opening and episode. **continuity** uses
  **clarity** and its reviews as the starting point for limited line changes.

Use `--topics FILE` for a JSON array with unique `id`, `idea`, `need` and
`mechanism` values and optional `direction`. See `story_topics.json` for examples.
Defaults are English scripts, 300 seconds, 4 parts and 70 percent dialogue.
Use `--writer` and `--reviewer` to choose `codex` or `agy`. Set `--jobs` to
limit concurrent topics. Each call uses a fresh session in a temporary directory.
Keep output outside the checkout. The report and checkpoints contain story text.

View `report.html` in a browser or open `results.json` in Story Lab. Rerunning
with the same directory reuses matching prompt and provider checkpoints.
Use `--cached-only` to rebuild without calls, or a fresh directory for an
independent run. The same directory must have only one writer at a time.
Per-call JSON records include elapsed seconds and token usage where reported.

For a manual rewrite, add a `draft` object containing `title` and `script` to
a topic. Use `=== PART 1 ===` headings, speaker lines and bracketed visible
actions, then run with `--modes editorial` and the matching `--parts` count.
This only runs the reader checks and never rewrites the supplied script.

### Two-run comparison

Use fresh run directories for independent scripts. Each workflow gets the same
brief and timing. Rehearsal builds on audition, and grounded builds on revised.
Each pair gets two separate Part 1 votes from Codex and Gemini, in opposite
orders. The order for each provider flips on the second run. Each judge can
choose neither. The comparison never supplies these votes to the writers.

```sh
root=/tmp/qs-paired
for run in 1 2
do
    python3 model/world3d/story_lab.py --output "$root/run-$run" \
      --modes revised audition rehearsal grounded recut pickups clarity --repairs 0 --jobs 2
done
for mode in audition rehearsal grounded recut pickups clarity
do
    python3 model/world3d/story_benchmark.py --root "$root" --modes revised "$mode"
done
```

Open the pair reports in the parent directory. Each includes two offline
reader tests, one per run. Open a file ending in `-blind-1.html` or
`-blind-2.html` before reading the results. Each shows both openings, then
both episodes in random order. The reader can choose either or neither.
Copy the results before closing the page. These votes stay separate from
the automated scores and are never transmitted or saved automatically.

A clear win requires three of
four votes on a topic. The overall target requires clear wins on at least 70%
of topics and a five-point gain in mean script rating. The separate 80-point
script pass rule still applies. Reuse the same commands with `--cached-only`
to verify the reports offline. The script ratings and votes come from AI,
so test your preferred scripts with viewers before drawing retention conclusions.

### Results on the ten example briefs

The December 2026 comparison used two four-part scripts per method per topic.
The first baseline run reused the earlier Plan and revise drafts. The second
started fresh. The six challengers share intermediate drafts as described
above. Each pair used the same brief, 300-second target and 70% dialogue.

| Method | Mean rating | Part 2 votes out of 40 | Clear wins out of 10 |
| --- | ---: | ---: | ---: |
| Plan and revise | 72.62 | Baseline | Baseline |
| Audition | 74.95 | 14 | 1 |
| Rehearsal | 76.05 | 15 | 2 |
| Grounded | 73.72 | 32 | 8 |
| Recut | 71.45 | 27 | 7 |
| Pickups | 75.35 | 34 | 8 |
| Clarity | 75.70 | 34 | 9 |

Clarity won the most topics. Its largest gain was the personal bond, from 6.60
to 7.65 out of 10. Causality slipped from 7.15 to 6.95. Before rendering,
check how each discovery follows from the one before it. No challenger met
both targets, and none of the 140 scripts cleared the 80-point pass rule.
These stories were also used to develop the methods, so the results do not
establish performance on fresh briefs.

### Check specialists and first impressions on new briefs

The following runs compare Clarity with the three alternatives on ten new
briefs, using the same primary rubric. The optional second reviewer reads
the frozen scripts. Its ratings never influence editing or the primary pass
rule. The calibration command makes 36 text calls on six short scenes.
For each dimension, both reviewers see the intact scene in two fresh sessions
and a version with the key evidence removed in a third session.

```sh
root=/tmp/qs-specialists
for run in 1 2
do
    python3 model/world3d/story_lab.py --output "$root/run-$run" \
      --topics model/world3d/story_fresh_topics.json \
      --modes clarity room listener continuity --repairs 0 --second-reader --jobs 2
done
for mode in room listener continuity
do
    python3 model/world3d/story_benchmark.py --root "$root" --modes clarity "$mode"
done
python3 model/world3d/story_calibration.py --output "$root/calibration"
```

All three commands support `--cached-only`. The two complete runs and the
paired votes require about 1,160 text calls before retries and calibration.
When testing a single idea, start with the Continuity comparison in Story Lab.

### Results on the ten new briefs

In December 2026 each workflow produced 20 scripts from two runs. Clarity
was the comparison for each of the three separate pairs. Continuity was
added after the first specialist results came in, so its result is exploratory.

| Workflow | Gemini mean | Codex mean | Votes for / 40 | Clear wins / 10 |
| --- | ---: | ---: | ---: | ---: |
| Clarity | 74.95 | 84.30 | Baseline | Baseline |
| Room | 70.80 | 78.12 | 6 | 0 |
| Listener | 70.70 | 80.45 | 7 | 0 |
| Continuity | 75.85 | 84.45 | 27 | 5 |

Continuity won five topics, lost one and split four without a clear winner.
It fell short of both comparison targets. Gemini rated hope higher (7.10 to
7.50) but dialogue lower (7.35 to 7.15) and personal connection slightly
lower (7.30 to 7.20). Check those lines before adopting the edit.

Gemini passed zero of the 20 Continuity scripts and Codex passed 19.
Both reviewers detected all six omissions in the separate calibration
exercise. That small check tests sensitivity to missing story information.
It cannot establish which score better predicts whether viewers stay.
