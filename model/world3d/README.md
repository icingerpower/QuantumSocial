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
2. Select **Full Combined** to render all parts, or select a part to work on it
   independently. The pipeline pauses after preparing the selected 3D preview.
3. Review the alternate openings in Filmstrip. Choose the opening you want and
   use **Run / Resume** to refresh the preview if you switched openings.
4. Choose **Approve selected 3D preview** and **Run / Resume**. Approving the
   full preview covers all parts and opening variants. A change to a shot
   requires a new preview and approval for its part.

The realistic pass sends each shot, including inserts, through the video
generator pool selected in Setup. A full run produces each part and a combined
video. If a shot still needs realistic video, it remains pending for resume.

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
