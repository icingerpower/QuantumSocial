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
license notices. Chromium loads a fixed map of cached assets from a temporary loopback HTTP
server on a random port with a per-render path. It tries hardware acceleration first and falls back to software WebGL.

## Prepare a part for manual publishing

In **Generation**, select the 3D project and open **5. Publishing** in 3D World Studio.
Saving a finished video in **4. Filmstrip, QA & Save** opens this tab with the saved version selected.
Expand Part 1 and select a Begin. Each saved version has its own QS code,
video, hook, description and hashtags. The **Save Part 1 · Begin 2** button assembles an
alternate opening from finished clips without requesting new video.
Use **Generate / edit hook, description & hashtags** to choose the text,
then copy it and use **Open folder** to find the MP4.

Existing and new 3D versions are manual by default. To include a specific
version in Workflow, check **Allow auto-publishing for this version only**.
Clearing it removes eligibility and prevents queued uploads from starting.
It cannot undo uploads already underway. Saving a later part or another
opening never inherits this setting.

## Review before realistic generation

1. In Setup select Realistic, clear **3D generation only** and leave
   **Human validate 3D first** checked. Review is enabled by default. Each project saves its own choice.
2. Click **Run / Resume Part 1/N**. The writing steps plan scenes for all parts.
   In the desktop app, **Review sets, wardrobe and props before animation**
   is on by default. Check the sample images for the requested part and its
   openings. A configured QA CLI can inspect groups of six images and report
   concerns. If the CLI cannot read images, check them manually. Choose
   **Stop before animation** to pause or **Approve references and animate**
   to render the part. Unchanged samples and approvals are reused on resume.
   This check is separate from **Human validate 3D first**. Single-shot fixes
   and command-line jobs without an interactive reviewer skip the sample dialog.
3. Filmstrip opens to **Preview 3D…**. Use the large review window to
   watch the full part. For Part 1, you can also compare, approve, reject, or
   generate openings. Refresh the full part preview after changing the opening.
4. Select the full part preview and click **Approve 3D and generate Part N**.
   The realistic pass uses Google Flow for dialogue by default. Silent shots
   can use the other video generators selected in Setup.
5. Save Part 1 or export a copy for each approved opening. The main button now
   offers Part 2. Click it when you're ready to generate that part, and repeat
   for the rest of the story. The delivery selector can still open existing
   combined previews and videos.

## Visual review

World3D and Story DNA use the same visual review for primary takes, Grok
fallbacks and alternate openings. A minor visual issue that leaves the
story clear receives `WARN`. The app keeps the clip after the usual audio
and composition checks, logs the warning, and shows **QA warning** beside
the approved scene in Filmstrip. Hover over the row to read the note.
Under **Setup → Retry & Escalation Limits**, **Extra takes after a QA
warning** controls the additional generation budget per shot. The default
is one extra take, including for existing projects. Zero keeps the first
usable take and two allows three takes in total. Each extra generation
can spend provider credits. These attempts do not consume the failure
retry or prompt tweak budget.

The app saves a usable take before asking the same generator for another.
It stops at the first clean pass with usable audio. If all usable takes
have warnings, it keeps the highest visual score and favors the earlier
take on ties. A failed extra attempt cannot replace the saved clip. The
log shows the selected take and score. Already approved scenes are skipped.

An extra pen or tiny unreadable badge is usually incidental. A missing
lead, a visibly broken face, or the wrong amount on a contract that the
viewer must read can change the scene. The reviewer should request a
retry for serious problems, or trim a damaged tail if the action and
spoken line are intact.

For dialogue, review the interaction and its outcome. If someone orders a
customer out of a chair, a form already resting on a table can convey the
same story as putting it down. If the character must sign that form to
give up a claim, the signature matters. Only a missing gesture explicitly
identified as incidental and the sole issue can turn a dialogue
`missing_action` rejection into a warning.

Automatic Tier 3 repairs can adjust the styling, framing and performance
of the final clip while keeping the approved 3D shot. The workflow checks
the render revision and the saved approval before continuing. A changed
story action or revised 3D scene still needs a fresh preview and human
approval when **Human validate 3D first** is enabled. Manual Tier 3
redesigns still rerender the shot. If an earlier version already replaced
a shot, use **Preview 3D → Refresh part preview** and review the new cut.

## Paused dialogue

If a new Flow chat video appears but the download fails, the worker tries
the player directly, then refreshes the same chat once. It does not click
Regenerate. For a saved chat it records the reply position and a fingerprint
of the inputs in `.flow-download.json` in the attempt directory. Retrying
the same attempt can retrieve the existing result after a restart. If the
inputs or number of video replies differ, check the original chat before
making another submission. A successful download clears the record.

**Use native dialogue** applies to World3D and Story DNA projects, including
alternate openings. Select Google Flow in Setup. The preview still uses
synthetic voices. Each final dialogue scene starts with Google Flow.

With Grok selected for policy fallback, two explicit Flow prompt refusals
by default trigger a Grok Imagine attempt for that shot. Set **Policy
fallback after fails** within the video retry limit. Grok receives the same
dialogue and character voice description and its own audio stays with the
video. The next dialogue scene starts with Flow again. Disable the policy
fallback to pause on the first refusal.

When Flow explicitly reports that audio generation failed, the workflow
uses the remaining video attempts for that shot. It keeps the same frames,
line and voice profile, simplifies the sound instructions, then shortens
the direction further if another attempt remains. Each submission can
spend credits. These failures never count as policy refusals or trigger
a 3D redesign. If all attempts fail to generate audio, the run pauses.

If a submission is unconfirmed, Flow is unavailable, reaches its quota,
or returns a dialogue clip without detectable speech, the run pauses.
A failed Grok attempt also pauses the run.
Completed clips and 3D approval are preserved. Read the reason in the log,
resolve the issue, then click **Run / Resume** to retry that scene with Flow.
Retrying can spend another generation credit.

The audio check detects activity in the speech frequency range. Listen to
the finished clips to check the words and character voices. Clearing the
checkbox allows other generators and synthetic dialogue again.

### Future option for voice continuity

This idea is deferred because it would cost an additional video generation.
If Grok's voice differs too much, add a checkbox enabled by default to try
one extra Flow take after a successful Grok fallback. Keep the speaker,
voice description and exact dialogue. Allow a completely different setting,
camera, action and visual composition for that take. Keep Grok's picture and
use only the Flow audio if the words and timing match the visible performance.
If generation, validation, synchronization or mixing fails, keep the original
Grok clip with its native audio. The current workflow never generates an
extra take solely to replace the voice.

## Persistence

`world_3d_production.json` stores the cast indices, sets and per-scene positions
and prop state in `world3dSceneSpec`. Stable character and location IDs keep
reverse shots and isolated rerenders in the same room. The worker reconstructs
the 3D geometry for each shot from this saved data. When changing the rendering
algorithm or asset mapping, update the renderer revision in `World3dStage.cpp`
so cached shots are refreshed.

The stage includes shoe boutiques, bakeries, florists and libraries alongside
the court, office, home and hallway layouts. It uses a finite cast and motion
library. Clothing and merchandise are approximations. The mouth follows speech
volume. Check hand contacts, clothing, screens, small props and expressions.
Warnings identify some unsupported inserts. Other omissions can still occur.

With the reference review and a 3D CLI enabled, the app requests small solid
models for missing fixtures and insert props before rendering the board.
The model can specify only bounded geometry, colors and short inscriptions.
Fixtures follow the location across shots. Evidence belongs to one scene and
is discarded from the render when its description changes. The QA CLI can
request one redesign of a failed fixture or insert per review. Check the
resulting images yourself, especially exact text. Clothing, movement and
hand contact still need human review.

## Checking a script without rendering the whole part

Build the optional exporter once. The plan check reads the project and writes
`plan.json` in a separate directory. It requires no browser, speech or video
generation. The plan lists locations, outfits, inserts and known approximations.

```sh
cmake -S checks -B build-checks -DCMAKE_PREFIX_PATH=/path/to/Qt/6.x/gcc_64
cmake --build build-checks --target world3d_samples --parallel 1
python3 checks/world3d_samples.py build-checks/world3d_samples \
    /path/to/world_3d_production.json /path/to/review --plan-only
```

For a quick visual check, replace `--plan-only` with
`--stills-only --shots 0 3 12 18`. This produces one PNG per named shot without
starting speech synthesis or encoding video. Each render still uses WebGL.
The desktop review uses the same still renderer and widens character shots to
show clothing. Different screens, clock times, printouts and approximate inserts
receive separate review cards. The receipt sample shows the fully printed slip.
Tablet playback uses an elapsed counter if no clock time is supplied. When a
scene asks for timestamps without giving them, the review flags the omission.

For a voiced preview, replace `--plan-only` with `--seconds 30`. The last shot
plays to completion. Use `--shots 0 3 12 18` to sample specific zero-based
scene indices. The test runner reuses existing voice files or runs local speech
synthesis and writes `preview.mp4`, `script.txt`, `timeline.json` and first
frames to the review directory. Use a fresh directory for each comparison.
The Linux sample runner restricts its process tree to one logical CPU. On Linux
with a user systemd session and an x86 package temperature sensor, use this
optional wrapper for a lower CPU limit and automatic pause and resume.

```sh
python3 checks/world3d_cool_run.py python3 checks/world3d_samples.py \
    build-checks/world3d_samples /path/to/world_3d_production.json \
    /path/to/review --stills-only --shots 0 3
```

The wrapper serializes checks, caps the test at 15% of one logical CPU and
limits memory to 1700 MiB. It waits for a temperature below 67°C before
starting, freezes its own service at 76°C and resumes below 67°C. Other apps
and GPU activity can still heat the machine. The wrapper does not change
QuantumSocial or control other processes.

To run ten compact, single-location visual trials in a fresh output directory,
use the optional exporter and the Story Lab Codex CLI. This makes text calls
and sends the rendered stills for image review. No video provider is needed.

```sh
python3 checks/world3d_cool_run.py python3 checks/world3d_visual_trials.py \
    /path/to/review --binary build-checks/world3d_samples \
    --generate --render first --design --grade --retry
```

Open `index.html` in the output directory to inspect the scripts, two frames
per story and first and revised scores. Repeating the command resumes incomplete
trials. Use a new render label after changing the renderer. Pass
`--reuse-models first` to hold the original geometry constant in a comparison. The four checks
measure the visible setting, two outfits and story evidence in stills. They
do not measure motion, timing or the quality of the finished story.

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
