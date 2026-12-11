#!/usr/bin/env python3
"""Records a clean vertical 9:16 video of a real product/brand webpage via Playwright.

Used for 'website_capture' storytelling beats (e.g., protagonist discovers Pradize online)
so the real storefront & catalog imagery appear cleanly before transitioning to live-action
product shots.

Stdout contract (single JSON line):
    {"video": <mp4_path|null>, "error": <string|null>}
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time


def _respond(video=None, error=None):
    sys.stdout.write(json.dumps({"video": video, "error": error}) + "\n")
    sys.stdout.flush()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--url", required=True)
    parser.add_argument("--output", required=True)
    parser.add_argument("--duration", type=float, default=4.0)
    parser.add_argument("--width", type=int, default=720)
    parser.add_argument("--height", type=int, default=1280)
    args = parser.parse_args()

    try:
        from playwright.sync_api import sync_playwright
    except ImportError:
        _respond(error="Playwright is not installed.")
        return 1

    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        _respond(error="ffmpeg was not found on PATH.")
        return 1

    os.makedirs(os.path.dirname(os.path.abspath(args.output)), exist_ok=True)
    duration = max(2.0, min(12.0, float(args.duration)))
    width = max(360, int(args.width))
    height = max(640, int(args.height))

    with tempfile.TemporaryDirectory(prefix="qs_webcap_") as tmpdir:
        raw_video_path = None
        try:
            with sync_playwright() as pw:
                browser = pw.chromium.launch(headless=True)
                context = browser.new_context(
                    viewport={"width": width, "height": height},
                    device_scale_factor=1,
                    record_video_dir=tmpdir,
                    record_video_size={"width": width, "height": height},
                    is_mobile=True,
                )
                page = context.new_page()
                page.goto(args.url, wait_until="domcontentloaded", timeout=25000)
                time.sleep(1.0)
                # Best-effort dismiss cookie banners
                for label in ("Accept", "Accepter", "Tout accepter", "Got it", "OK", "Agree"):
                    try:
                        btn = page.locator(f'button:has-text("{label}")').first
                        if btn.count() > 0 and btn.is_visible(timeout=400):
                            btn.click(timeout=1500)
                            time.sleep(0.3)
                            break
                    except Exception:
                        pass

                # Smooth scroll down over the target duration to show hero & product photos
                steps = max(8, int(duration * 10))
                step_sleep = duration / steps
                for idx in range(steps):
                    frac = (idx + 1) / steps
                    try:
                        page.evaluate(
                            "(f) => window.scrollTo({top: Math.round(Math.min(700, document.body.scrollHeight * 0.35) * f), behavior: 'instant'})",
                            frac,
                        )
                    except Exception:
                        pass
                    time.sleep(step_sleep)

                video_obj = page.video
                context.close()
                browser.close()
                if video_obj:
                    raw_video_path = video_obj.path()
        except Exception as exc:
            _respond(error=f"Website capture failed: {exc}")
            return 1

        if not raw_video_path or not os.path.isfile(raw_video_path):
            _respond(error="Playwright did not produce a recorded video.")
            return 1

        # Trim initial page-load frame and normalize to crisp H.264 30fps MP4
        cmd = [
            ffmpeg, "-y", "-v", "error",
            "-ss", "0.8",
            "-i", raw_video_path,
            "-t", f"{duration:.3f}",
            "-vf", f"scale={width}:{height}:force_original_aspect_ratio=decrease,pad={width}:{height}:(ow-iw)/2:(oh-ih)/2,fps=30,format=yuv420p",
            "-c:v", "libx264", "-preset", "fast", "-crf", "18",
            "-an", "-movflags", "+faststart",
            args.output,
        ]
        proc = subprocess.run(cmd, capture_output=True, text=True, timeout=60)
        if proc.returncode != 0 or not os.path.isfile(args.output):
            _respond(error=f"ffmpeg conversion failed: {proc.stderr[-500:]}")
            return 1

    _respond(video=os.path.abspath(args.output))
    return 0


if __name__ == "__main__":
    sys.exit(main())
