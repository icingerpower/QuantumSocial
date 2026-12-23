"""Built-in headless 3D perspective software renderer for QuantumSocial World3D.

Automatically used by Abstract3dRenderer when Blender is not yet installed.
Uses already-installed Python + Pillow + NumPy + FFmpeg to render animated 3D
scenes (true pinhole 3D projection, articulated 3D characters, environment props,
smooth camera dolly/pan, manga ink+screentone / cartoon / realistic styles) and
exports exact start_3d.png, end_3d.png, and H.264 MP4 clips.

Invoked via:
    python3 render_world_3d_software.py \
        <payload.json> <scene_id> <output_dir> <style_id> <duration_sec> <width> <height> <fps>
"""
import json
import math
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image, ImageDraw, ImageFilter


def emit(payload):
    print("WORLD3D_JSON:" + json.dumps(payload), flush=True)


def hex_to_rgb(hex_str, fallback=(65, 82, 118)):
    if not isinstance(hex_str, str):
        return fallback
    s = hex_str.strip().lstrip("#")
    if len(s) != 6:
        return fallback
    try:
        return (int(s[0:2], 16), int(s[2:4], 16), int(s[4:6], 16))
    except ValueError:
        return fallback


def style_color(rgb, style_id, shade=1.0):
    r, g, b = rgb
    if style_id == "manga":
        luma = 0.299 * r + 0.587 * g + 0.114 * b
        v = luma * shade
        # High-contrast manga cel quantization with cool ink tint
        if v < 65:
            tone = 26
        elif v < 125:
            tone = 104
        elif v < 190:
            tone = 186
        else:
            tone = 242
        return (tone, tone, min(255, tone + 4))
    if style_id == "cartoon":
        avg = (r + g + b) / 3.0
        r = min(255, max(0, int((avg + (r - avg) * 1.32) * shade)))
        g = min(255, max(0, int((avg + (g - avg) * 1.32) * shade)))
        b = min(255, max(0, int((avg + (b - avg) * 1.32) * shade)))
        # Cel quantization
        return ((r // 28) * 28, (g // 28) * 28, (b // 28) * 28)
    return (
        min(255, max(0, int(r * shade))),
        min(255, max(0, int(g * shade))),
        min(255, max(0, int(b * shade))),
    )


class Camera3D:
    def __init__(self, pos, target, width, height, fov_deg=44.0):
        self.pos = np.array(pos, dtype=float)
        self.width = width
        self.height = height
        fwd = np.array(target, dtype=float) - self.pos
        fwd /= max(1e-6, np.linalg.norm(fwd))
        world_up = np.array([0.0, 0.0, 1.0])
        right = np.cross(fwd, world_up)
        if np.linalg.norm(right) < 1e-6:
            right = np.array([1.0, 0.0, 0.0])
        else:
            right /= np.linalg.norm(right)
        up = np.cross(right, fwd)
        self.fwd = fwd
        self.right = right
        self.up = up
        self.focal = (height * 0.5) / math.tan(math.radians(fov_deg * 0.5))

    def project(self, pt):
        v = np.array(pt, dtype=float) - self.pos
        z = float(np.dot(v, self.fwd))
        if z <= 0.12:
            return None
        x = float(np.dot(v, self.right))
        y = float(np.dot(v, self.up))
        sx = self.width * 0.5 + (x / z) * self.focal
        sy = self.height * 0.5 - (y / z) * self.focal
        return (sx, sy, z)


def make_box_faces(cx, cy, cz, sx, sy, sz, yaw=0.0):
    hx, hy, hz = sx * 0.5, sy * 0.5, sz * 0.5
    c, s = math.cos(yaw), math.sin(yaw)
    local_verts = [
        (-hx, -hy, -hz), (hx, -hy, -hz), (hx, hy, -hz), (-hx, hy, -hz),
        (-hx, -hy, hz), (hx, -hy, hz), (hx, hy, hz), (-hx, hy, hz),
    ]
    verts = []
    for lx, ly, lz in local_verts:
        wx = cx + lx * c - ly * s
        wy = cy + lx * s + ly * c
        wz = cz + lz
        verts.append((wx, wy, wz))
    faces = [
        ([0, 1, 2, 3], 0.62),  # bottom
        ([4, 5, 6, 7], 1.08),  # top
        ([0, 1, 5, 4], 0.96),  # front
        ([2, 3, 7, 6], 0.72),  # back
        ([1, 2, 6, 5], 0.86),  # right
        ([3, 0, 4, 7], 0.78),  # left
    ]
    return [( [verts[i] for i in idxs], shade ) for idxs, shade in faces]


def add_box_polys(polys, cx, cy, cz, sx, sy, sz, rgb, style_id, yaw=0.0, outline_w=2):
    for face_pts, shade in make_box_faces(cx, cy, cz, sx, sy, sz, yaw):
        polys.append((face_pts, style_color(rgb, style_id, shade), outline_w))


def build_environment_polys(polys, loc_data, scene_data, style_id):
    floor_rgb = hex_to_rgb(loc_data.get("floorColorHex"), (56, 50, 46))
    wall_rgb = hex_to_rgb(loc_data.get("wallColorHex"), (218, 212, 202))
    wood_rgb = (108, 72, 48)
    accent_rgb = (196, 162, 92)

    desc = (
        (loc_data.get("name") or "") + " " +
        (loc_data.get("description") or "") + " " +
        (scene_data.get("visualDescription") or "")
    ).lower()

    # Architectural floor & back/side walls
    polys.append(([(-5.5, -3.5, 0.0), (5.5, -3.5, 0.0), (5.5, 4.2, 0.0), (-5.5, 4.2, 0.0)],
                  style_color(floor_rgb, style_id, 0.92), 1))
    polys.append(([(-5.5, 3.6, 0.0), (5.5, 3.6, 0.0), (5.5, 3.6, 4.2), (-5.5, 3.6, 4.2)],
                  style_color(wall_rgb, style_id, 0.95), 2))
    polys.append(([(-4.2, -3.5, 0.0), (-4.2, 3.6, 0.0), (-4.2, 3.6, 4.2), (-4.2, -3.5, 4.2)],
                  style_color(wall_rgb, style_id, 0.80), 2))
    polys.append(([(4.2, 3.6, 0.0), (4.2, -3.5, 0.0), (4.2, -3.5, 4.2), (4.2, 3.6, 4.2)],
                  style_color(wall_rgb, style_id, 0.82), 2))

    # Contextual 3D architectural props based on location keywords
    if "court" in desc or "judge" in desc or "witness" in desc:
        # Raised judge's mahogany bench + witness box + rail
        add_box_polys(polys, 0.0, 2.35, 0.62, 3.4, 0.90, 1.24, wood_rgb, style_id)
        add_box_polys(polys, 0.0, 2.35, 1.26, 3.46, 0.96, 0.06, accent_rgb, style_id)
        add_box_polys(polys, -1.65, 1.35, 0.52, 1.05, 0.95, 1.04, wood_rgb, style_id)
        add_box_polys(polys, 0.0, 3.52, 2.35, 1.4, 0.08, 1.1, accent_rgb, style_id)
    elif "press" in desc or "podium" in desc or "microphone" in desc or "conference" in desc:
        # Press podium & backdrop banner
        add_box_polys(polys, 0.0, 0.85, 0.56, 0.72, 0.52, 1.12, wood_rgb, style_id)
        add_box_polys(polys, 0.0, 3.45, 1.95, 3.8, 0.08, 2.1, (48, 66, 108), style_id)
        add_box_polys(polys, 0.0, 3.38, 2.10, 0.72, 0.06, 0.72, accent_rgb, style_id)
    elif "visitation" in desc or "table" in desc or "office" in desc:
        # Center table & framed wall window
        add_box_polys(polys, 0.0, 0.75, 0.38, 1.55, 0.78, 0.76, wood_rgb, style_id)
        add_box_polys(polys, 0.0, 3.52, 1.95, 1.8, 0.06, 1.3, (172, 198, 224), style_id)
    else:
        # Luxury interior console, framed artwork, and accent pillar
        add_box_polys(polys, -1.6, 2.5, 0.45, 1.3, 0.55, 0.90, wood_rgb, style_id)
        add_box_polys(polys, 0.0, 3.48, 1.90, 1.6, 0.06, 1.2, accent_rgb, style_id)
        add_box_polys(polys, 1.65, 2.2, 0.40, 0.75, 0.75, 0.80, wood_rgb, style_id)


def build_character_polys(polys, char_data, x_pos, y_pos, yaw, style_id, is_speaker, t):
    h = float(char_data.get("heightMeters") or 1.68)
    s = h / 1.68
    outfit_rgb = hex_to_rgb(char_data.get("primaryColorHex"), (52, 68, 104))
    accent_rgb = hex_to_rgb(char_data.get("accentColorHex"), (198, 168, 104))
    skin_rgb = (228, 192, 166)
    hair_rgb = (36, 26, 22)
    shoe_rgb = (32, 28, 30)

    c, sn = math.cos(yaw), math.sin(yaw)

    def world(lx, ly, lz):
        return (x_pos + lx * c - ly * sn, y_pos + lx * sn + ly * c, lz)

    breath = 0.010 * math.sin(t * math.pi * 2.0)
    gest = 0.09 * math.sin(t * math.pi * 3.0) if is_speaker else 0.02 * math.sin(t * math.pi)
    head_turn = yaw + (0.12 * math.sin(t * math.pi * 2.0) if is_speaker else 0.14 * (t - 0.5))

    # Legs & shoes
    for sx in (-0.11 * s, 0.11 * s):
        px, py, pz = world(sx, 0.0, 0.42 * s)
        add_box_polys(polys, px, py, pz, 0.12 * s, 0.13 * s, 0.76 * s, outfit_rgb, style_id, yaw)
        fx, fy, fz = world(sx, -0.04 * s, 0.05 * s)
        add_box_polys(polys, fx, fy, fz, 0.11 * s, 0.22 * s, 0.09 * s, shoe_rgb, style_id, yaw)

    # Torso & jacket lapel/collar accent
    tx, ty, tz = world(0.0, 0.0, 1.08 * s + breath)
    add_box_polys(polys, tx, ty, tz, 0.36 * s, 0.21 * s, 0.56 * s, outfit_rgb, style_id, yaw)
    ax, ay, az = world(0.0, -0.10 * s, 1.24 * s + breath)
    add_box_polys(polys, ax, ay, az, 0.14 * s, 0.05 * s, 0.22 * s, accent_rgb, style_id, yaw)

    # Articulated arms
    alx, aly, alz = world(-0.24 * s, -0.02 * s, 1.06 * s + breath)
    add_box_polys(polys, alx, aly, alz, 0.10 * s, 0.11 * s, 0.48 * s, outfit_rgb, style_id, yaw)
    arx, ary, arz = world(0.24 * s, -0.04 * s - gest * 0.4, 1.08 * s + breath + gest * 0.5)
    add_box_polys(polys, arx, ary, arz, 0.10 * s, 0.11 * s, 0.48 * s, outfit_rgb, style_id, yaw)

    # Neck & head
    nx, ny, nz = world(0.0, 0.0, 1.39 * s + breath)
    add_box_polys(polys, nx, ny, nz, 0.10 * s, 0.10 * s, 0.10 * s, skin_rgb, style_id, head_turn)
    hx, hy, hz = world(0.0, 0.0, 1.54 * s + breath)
    add_box_polys(polys, hx, hy, hz, 0.21 * s, 0.22 * s, 0.25 * s, skin_rgb, style_id, head_turn)
    # Hair cap
    hrx, hry, hrz = world(0.0, 0.03 * s, 1.62 * s + breath)
    add_box_polys(polys, hrx, hry, hrz, 0.23 * s, 0.24 * s, 0.14 * s, hair_rgb, style_id, head_turn)
    if (char_data.get("gender") or "female").lower() == "female":
        hbx, hby, hbz = world(0.0, 0.11 * s, 1.48 * s + breath)
        add_box_polys(polys, hbx, hby, hbz, 0.24 * s, 0.08 * s, 0.26 * s, hair_rgb, style_id, head_turn)


def render_frame(cam, polys, width, height, style_id, mood, t):
    bg = (238, 240, 244) if style_id == "manga" else ((48, 42, 62) if style_id == "cartoon" else (24, 24, 30))
    img = Image.new("RGB", (width, height), bg)
    draw = ImageDraw.Draw(img)

    projected = []
    for pts3d, fill_rgb, outline_w in polys:
        pts2d = []
        depths = []
        valid = True
        for p in pts3d:
            pr = cam.project(p)
            if pr is None:
                valid = False
                break
            pts2d.append((pr[0], pr[1]))
            depths.append(pr[2])
        if valid and len(pts2d) >= 3:
            projected.append((sum(depths) / len(depths), pts2d, fill_rgb, outline_w))

    # Painter's algorithm: farthest first
    projected.sort(key=lambda item: item[0], reverse=True)
    ink = (18, 20, 26) if style_id == "manga" else ((24, 22, 32) if style_id == "cartoon" else None)

    for _, pts2d, fill_rgb, ow in projected:
        draw.polygon(pts2d, fill=fill_rgb)
        if ink is not None:
            loop = pts2d + [pts2d[0]]
            draw.line(loop, fill=ink, width=max(1, ow if style_id == "manga" else ow))

    # Manga speed/tension radial lines on tense/emotional beats
    if style_id == "manga" and mood in ("tension", "humiliation", "resolve", "triumph"):
        cx, cy = width * 0.5, height * 0.42
        for k in range(28):
            ang = (k / 28.0) * math.tau + 0.06 * math.sin(t * math.pi)
            r0 = min(width, height) * 0.42
            r1 = max(width, height) * 0.95
            x0, y0 = cx + math.cos(ang) * r0, cy + math.sin(ang) * r0
            x1, y1 = cx + math.cos(ang) * r1, cy + math.sin(ang) * r1
            draw.line([(x0, y0), (x1, y1)], fill=(30, 32, 40), width=1)
    elif style_id == "realistic":
        img = img.filter(ImageFilter.SMOOTH)

    return img


def main():
    if len(sys.argv) < 9:
        emit({"error": "Expected 8 args: payload scene_id output_dir style_id duration width height fps."})
        sys.exit(1)

    payload_path, scene_id, output_dir, style_id, dur_s, w_s, h_s, fps_s = sys.argv[1:9]
    duration_sec = max(1.0, float(dur_s))
    width = max(160, int(w_s))
    height = max(160, int(h_s))
    fps = max(12, int(fps_s))
    total_frames = max(12, int(round(duration_sec * fps)))

    with open(payload_path, "r", encoding="utf-8") as fh:
        payload = json.load(fh)

    scene_data = payload.get("scene") or {}
    loc_data = payload.get("location") or {}
    characters = payload.get("characters") or []
    clip_type = (scene_data.get("clipType") or "dialogue").lower()
    has_people = bool(scene_data.get("hasPeople", True))
    is_upgrade = bool(scene_data.get("isFashionUpgrade", False))
    speaker_id = (scene_data.get("speakerId") or "").lower()
    mood = (scene_data.get("mood") or "tension").lower()
    camera_shot = (scene_data.get("cameraShot") or "").lower()
    visual_desc = (scene_data.get("visualDescription") or "").lower()
    is_solo_closeup = (
        ("close-up" in camera_shot or "closeup" in camera_shot or "close up" in camera_shot
         or "tight" in camera_shot or "ecu" in camera_shot or "portrait" in camera_shot
         or clip_type == "silent_emotion")
        and "two-shot" not in camera_shot and "two shot" not in camera_shot
        and "both" not in visual_desc and "over-shoulder" not in camera_shot
        and "over the shoulder" not in camera_shot
    )

    # Choose camera track per clipType
    if clip_type == "env_product" or not has_people:
        cam_target = (0.0, 0.85, 0.95)
        cam_start = (-0.85, -1.85, 1.35)
        cam_end = (0.75, -1.65, 1.25)
    elif is_upgrade:
        cam_target = (0.0, 0.25, 0.65)
        cam_start = (0.45, -1.85, 0.55)
        cam_end = (-0.15, -2.10, 1.25)
    elif is_solo_closeup:
        cam_target = (0.0, 0.25, 1.50)
        cam_start = (0.20, -1.45, 1.54)
        cam_end = (0.04, -1.08, 1.52)
    else:
        cam_target = (0.0, 0.25, 1.32)
        cam_start = (-0.36, -2.25, 1.48)
        cam_end = (0.24, -1.92, 1.45)

    out_dir = Path(output_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    start_png = out_dir / f"{scene_id}_start_3d.png"
    end_png = out_dir / f"{scene_id}_end_3d.png"
    video_mp4 = out_dir / f"{scene_id}_3d.mp4"

    if has_people and characters:
        if is_solo_closeup:
            # Render ONLY the focal character for solo close-ups so Step 7 never draws an extra person!
            focal = next((c for c in characters if (c.get("id") or "").lower() == speaker_id), characters[0])
            cast = [focal]
        else:
            cast = characters[:2]
    else:
        cast = [{"id": "heroine", "gender": "female", "heightMeters": 1.68}] if has_people else []
    positions = [(0.0, 0.25, 0.0)] if len(cast) == 1 else [(-0.48, 0.30, -0.32), (0.48, 0.30, 0.32)]

    with tempfile.TemporaryDirectory(dir=str(out_dir)) as tmp:
        tmp_dir = Path(tmp)
        for fi in range(total_frames):
            t = fi / float(max(1, total_frames - 1))
            cx = cam_start[0] + (cam_end[0] - cam_start[0]) * t
            cy = cam_start[1] + (cam_end[1] - cam_start[1]) * t
            cz = cam_start[2] + (cam_end[2] - cam_start[2]) * t
            cam = Camera3D((cx, cy, cz), cam_target, width, height)

            polys = []
            build_environment_polys(polys, loc_data, scene_data, style_id)
            for ch, (px, py, yaw) in zip(cast, positions):
                is_spk = ((ch.get("id") or "").lower() == speaker_id) or (len(cast) == 1)
                build_character_polys(polys, ch, px, py, yaw, style_id, is_spk, t)

            frame_img = render_frame(cam, polys, width, height, style_id, mood, t)
            frame_path = tmp_dir / f"frame_{fi + 1:04d}.png"
            frame_img.save(frame_path)
            if fi == 0:
                shutil.copyfile(frame_path, start_png)
            if fi == total_frames - 1:
                shutil.copyfile(frame_path, end_png)

        subprocess.check_call([
            "ffmpeg", "-y", "-v", "error",
            "-framerate", str(fps),
            "-i", str(tmp_dir / "frame_%04d.png"),
            "-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", "veryfast", "-crf", "21",
            "-movflags", "+faststart",
            str(video_mp4)
        ], stderr=sys.stderr)

    emit({
        "video": str(video_mp4.resolve()),
        "startFrame": str(start_png.resolve()),
        "endFrame": str(end_png.resolve()),
        "durationSec": round(total_frames / float(fps), 3),
        "error": None
    })


if __name__ == "__main__":
    try:
        main()
    except Exception as exc:
        print(f"render_world_3d_software.py error: {exc}", file=sys.stderr)
        emit({"error": str(exc)})
        sys.exit(1)
