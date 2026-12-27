#!/usr/bin/env python3
"""Merge ONLY the contiguous [APPROVED] clips completed so far for a World3D project
into a temporary preview MP4 without touching the manifest or interrupting a running GUI.

Usage:
    python3 preview_approved_so_far.py <projectDir> [beginIndex=1] [outMp4]
"""

import json
import os
import subprocess
import sys
import tempfile


def clip_of(sc):
    if sc.get("state") != "APPROVED":
        return ""
    for key in ("finalClipPath", "voiced3dClipPath"):
        p = sc.get(key, "")
        if p and os.path.exists(p):
            return p
    return ""


def probe_duration(path):
    r = subprocess.run(
        ["ffprobe", "-v", "error", "-show_entries", "format=duration",
         "-of", "default=nw=1:nk=1", path],
        capture_output=True, text=True, check=False,
    )
    try:
        return float(r.stdout.strip())
    except ValueError:
        return 0.0


def main():
    if len(sys.argv) < 2:
        print("Usage: python3 preview_approved_so_far.py <projectDir> [beginIndex=1] [outMp4]", file=sys.stderr)
        return 2

    proj_dir = os.path.abspath(sys.argv[1])
    begin_idx = max(1, int(sys.argv[2])) if len(sys.argv) >= 3 else 1
    manifest_path = os.path.join(proj_dir, "world_3d_production.json")
    if not os.path.exists(manifest_path):
        print(f"Manifest not found: {manifest_path}", file=sys.stderr)
        return 1

    with open(manifest_path, "r", encoding="utf-8") as f:
        st = json.load(f)

    scenes = st.get("scenes", [])
    begins = st.get("beginVariants", [])
    prefix_n = int(st.get("openingPrefixSceneCount", 0) or 0)

    clips = []
    start_idx = 0
    prefix_complete = True
    if begins and prefix_n > 0 and 1 <= begin_idx <= len(begins):
        chosen = begins[begin_idx - 1]
        for sc in chosen.get("scenes", []):
            c = clip_of(sc)
            if not c:
                prefix_complete = False
                break
            clips.append((sc.get("sceneId", "?"), c))
        # Flash-forward previews prepend before the true beginning (scene 0) and replay later!
        start_idx = 0 if chosen.get("beginKind") == "flash_forward_preview" else min(prefix_n, len(scenes))

    if prefix_complete:
        for sc in scenes[start_idx:]:
            c = clip_of(sc)
            if not c:
                break
            clips.append((sc.get("sceneId", "?"), c))

    if not clips:
        print("No contiguous [APPROVED] clips finished yet.")
        return 0

    videos_dir = os.path.join(proj_dir, "world3d", "videos")
    os.makedirs(videos_dir, exist_ok=True)
    out_path = os.path.abspath(sys.argv[3]) if len(sys.argv) >= 4 else os.path.join(
        videos_dir, f"preview_approved_so_far_b{begin_idx}.mp4"
    )

    with tempfile.TemporaryDirectory() as td:
        normed = []
        for idx, (_, src) in enumerate(clips):
            dst = os.path.join(td, f"c_{idx:04d}.ts")
            subprocess.run([
                "ffmpeg", "-y", "-v", "error", "-i", src,
                "-vf", "scale=720:1280:force_original_aspect_ratio=increase,crop=720:1280,setsar=1,fps=24",
                "-c:v", "libx264", "-preset", "veryfast", "-crf", "20", "-pix_fmt", "yuv420p",
                "-c:a", "aac", "-ar", "48000", "-ac", "2", "-b:a", "128k",
                "-f", "mpegts", dst,
            ], check=True)
            normed.append(dst)
        lst = os.path.join(td, "list.txt")
        with open(lst, "w", encoding="utf-8") as lf:
            for p in normed:
                lf.write(f"file '{p}'\n")
        subprocess.run([
            "ffmpeg", "-y", "-v", "error", "-f", "concat", "-safe", "0", "-i", lst,
            "-c", "copy", "-movflags", "+faststart", out_path,
        ], check=True)

    dur = probe_duration(out_path)
    print(f"Merged {len(clips)} approved clip(s) ({clips[0][0]}..{clips[-1][0]}, {dur:.1f}s) -> {out_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
