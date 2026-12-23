"""Headless Blender 4.x procedural 3D drama scene renderer for QuantumSocial.

Invoked via:
    xvfb-run -a blender --background --factory-startup --python render_world_3d.py -- \
        <payload.json> <scene_id> <output_dir> <style_id> <duration_sec> <width> <height> <fps>

Writes diagnostics to stderr and prints a single `WORLD3D_JSON:{...}` line to stdout.
"""
import json
import math
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def emit(payload):
    print("WORLD3D_JSON:" + json.dumps(payload), flush=True)


def hex_to_rgba(hex_str, fallback=(0.35, 0.42, 0.55, 1.0)):
    if not isinstance(hex_str, str):
        return fallback
    s = hex_str.strip().lstrip("#")
    if len(s) != 6:
        return fallback
    try:
        r = int(s[0:2], 16) / 255.0
        g = int(s[2:4], 16) / 255.0
        b = int(s[4:6], 16) / 255.0
        return (r, g, b, 1.0)
    except ValueError:
        return fallback


def make_material(bpy, name, rgba, style_id="realistic", roughness=0.45, metallic=0.05):
    mat = bpy.data.materials.new(name=name)
    mat.use_nodes = True
    nodes = mat.node_tree.nodes
    links = mat.node_tree.links
    bsdf = nodes.get("Principled BSDF")
    if bsdf is None:
        return mat

    r, g, b, a = rgba
    if style_id == "manga":
        # High-contrast ink/paper graphic palette with warm subtle highlight tint
        luma = 0.299 * r + 0.587 * g + 0.114 * b
        tone = 0.14 if luma < 0.35 else (0.58 if luma < 0.65 else 0.92)
        bsdf.inputs["Base Color"].default_value = (tone, tone * 0.99, tone * 1.01, a)
        bsdf.inputs["Roughness"].default_value = 0.85
        bsdf.inputs["Metallic"].default_value = 0.0
    elif style_id == "cartoon":
        # Boost saturation for stylized 3D animated feature aesthetic
        avg = (r + g + b) / 3.0
        sr = min(1.0, max(0.0, avg + (r - avg) * 1.38))
        sg = min(1.0, max(0.0, avg + (g - avg) * 1.38))
        sb = min(1.0, max(0.0, avg + (b - avg) * 1.38))
        bsdf.inputs["Base Color"].default_value = (sr, sg, sb, a)
        bsdf.inputs["Roughness"].default_value = 0.65
        bsdf.inputs["Metallic"].default_value = 0.0
    else:
        bsdf.inputs["Base Color"].default_value = (r, g, b, a)
        bsdf.inputs["Roughness"].default_value = roughness
        bsdf.inputs["Metallic"].default_value = metallic

    # Keep viewport color synced when falling back to Workbench
    mat.diffuse_color = bsdf.inputs["Base Color"].default_value
    return mat


def add_box(bpy, name, location, scale, mat, parent=None):
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=location)
    obj = bpy.context.active_object
    obj.name = name
    obj.scale = scale
    obj.data.materials.append(mat)
    if parent is not None:
        obj.parent = parent
    return obj


def add_cylinder(bpy, name, location, radius, depth, mat, parent=None):
    bpy.ops.mesh.primitive_cylinder_add(vertices=20, radius=radius, depth=depth, location=location)
    obj = bpy.context.active_object
    obj.name = name
    obj.data.materials.append(mat)
    if parent is not None:
        obj.parent = parent
    return obj


def add_sphere(bpy, name, location, radius, mat, parent=None):
    bpy.ops.mesh.primitive_uv_sphere_add(segments=20, ring_count=12, radius=radius, location=location)
    obj = bpy.context.active_object
    obj.name = name
    obj.data.materials.append(mat)
    if parent is not None:
        obj.parent = parent
    return obj


def build_character(bpy, char_data, x_pos, y_pos, yaw_rad, style_id, is_speaker, is_upgrade, total_frames):
    cid = char_data.get("id") or "char"
    height = float(char_data.get("heightMeters") or 1.68)
    s = height / 1.68

    root = bpy.data.objects.new(f"rig_{cid}", None)
    bpy.context.collection.objects.link(root)
    root.location = (x_pos, y_pos, 0.0)
    root.rotation_euler = (0.0, 0.0, yaw_rad)

    outfit_mat = make_material(bpy, f"mat_outfit_{cid}", hex_to_rgba(char_data.get("primaryColorHex"), (0.22, 0.28, 0.42, 1.0)), style_id, 0.55)
    accent_mat = make_material(bpy, f"mat_accent_{cid}", hex_to_rgba(char_data.get("accentColorHex"), (0.78, 0.65, 0.42, 1.0)), style_id, 0.35, 0.25)
    skin_mat = make_material(bpy, f"mat_skin_{cid}", (0.87, 0.72, 0.62, 1.0), style_id, 0.50)
    hair_mat = make_material(bpy, f"mat_hair_{cid}", (0.14, 0.10, 0.08, 1.0), style_id, 0.45)
    shoe_rgba = (0.76, 0.14, 0.22, 1.0) if is_upgrade else (0.12, 0.10, 0.11, 1.0)
    shoe_mat = make_material(bpy, f"mat_shoe_{cid}", shoe_rgba, style_id, 0.18, 0.35)

    # Legs & stylized heels/shoes
    for side, sx in (("L", -0.10 * s), ("R", 0.10 * s)):
        add_cylinder(bpy, f"{cid}_leg_{side}", (sx, 0.0, 0.44 * s), 0.055 * s, 0.76 * s, outfit_mat, root)
        add_box(bpy, f"{cid}_shoe_{side}", (sx, 0.04 * s, 0.05 * s), (0.09 * s, 0.22 * s, 0.08 * s), shoe_mat, root)
        if char_data.get("gender", "female").lower() == "female":
            add_cylinder(bpy, f"{cid}_heel_{side}", (sx, -0.05 * s, 0.05 * s), 0.015 * s, 0.10 * s, accent_mat, root)

    # Torso & accent belt/collar
    torso = add_cylinder(bpy, f"{cid}_torso", (0.0, 0.0, 1.06 * s), 0.17 * s, 0.54 * s, outfit_mat, root)
    add_cylinder(bpy, f"{cid}_belt", (0.0, 0.0, 0.86 * s), 0.175 * s, 0.06 * s, accent_mat, root)

    # Head & hair
    head = add_sphere(bpy, f"{cid}_head", (0.0, 0.0, 1.50 * s), 0.13 * s, skin_mat, root)
    add_sphere(bpy, f"{cid}_hair", (0.0, -0.02 * s, 1.54 * s), 0.138 * s, hair_mat, root)

    # Simple articulated arms
    arm_l = add_cylinder(bpy, f"{cid}_arm_L", (-0.23 * s, 0.02 * s, 1.04 * s), 0.042 * s, 0.46 * s, outfit_mat, root)
    arm_r = add_cylinder(bpy, f"{cid}_arm_R", (0.23 * s, 0.02 * s, 1.04 * s), 0.042 * s, 0.46 * s, outfit_mat, root)

    # Subtle grounded animation (no complex combat/stunts): breathing + speaking emphasis / emotional nod
    for frame in (1, max(2, total_frames // 2), total_frames):
        t = (frame - 1) / max(1, total_frames - 1)
        breath = 0.008 * math.sin(t * math.pi * 2.0)
        torso.location.z = 1.06 * s + breath
        torso.keyframe_insert(data_path="location", frame=frame)

        if is_speaker:
            head.rotation_euler = (0.06 * math.sin(t * math.pi * 3.0), 0.0, 0.05 * math.cos(t * math.pi * 2.0))
            arm_r.rotation_euler = (-0.28 * math.sin(t * math.pi * 2.0), 0.0, -0.10)
        else:
            # Listener emotional shift: subtle slow head turn / chin lift
            head.rotation_euler = (-0.05 * t, 0.0, 0.08 * t)
            arm_r.rotation_euler = (-0.05 * t, 0.0, -0.05)

        head.keyframe_insert(data_path="rotation_euler", frame=frame)
        arm_r.keyframe_insert(data_path="rotation_euler", frame=frame)
        arm_l.rotation_euler = (-0.06 * t, 0.0, 0.05)
        arm_l.keyframe_insert(data_path="rotation_euler", frame=frame)

    return root


def build_environment(bpy, loc_data, style_id, is_product_scene):
    floor_mat = make_material(bpy, "mat_floor", hex_to_rgba(loc_data.get("floorColorHex"), (0.18, 0.16, 0.15, 1.0)), style_id, 0.35, 0.10)
    wall_mat = make_material(bpy, "mat_wall", hex_to_rgba(loc_data.get("wallColorHex"), (0.84, 0.80, 0.74, 1.0)), style_id, 0.72)
    prop_mat = make_material(bpy, "mat_prop", (0.28, 0.22, 0.18, 1.0), style_id, 0.38, 0.15)
    gold_mat = make_material(bpy, "mat_gold", (0.85, 0.70, 0.36, 1.0), style_id, 0.22, 0.70)

    # Room floor & architectural walls
    add_box(bpy, "env_floor", (0.0, 0.0, -0.05), (9.0, 9.0, 0.10), floor_mat)
    add_box(bpy, "env_wall_back", (0.0, 3.2, 2.0), (9.0, 0.20, 4.0), wall_mat)
    add_box(bpy, "env_wall_left", (-3.6, 0.0, 2.0), (0.20, 9.0, 4.0), wall_mat)
    add_box(bpy, "env_wall_right", (3.6, 0.0, 2.0), (0.20, 9.0, 4.0), wall_mat)

    # Stylish boutique / drama interior furniture props
    add_box(bpy, "prop_console", (-1.5, 2.4, 0.45), (1.4, 0.55, 0.90), prop_mat)
    add_box(bpy, "prop_frame_border", (0.0, 3.05, 1.85), (1.7, 0.06, 1.25), gold_mat)
    add_box(bpy, "prop_podium", (1.6, 2.1, 0.35), (0.75, 0.75, 0.70), prop_mat)

    if is_product_scene:
        # Center luxury pedestal with spotlighted designer heel pair silhouette
        add_cylinder(bpy, "product_pedestal", (0.0, 0.4, 0.40), 0.42, 0.80, prop_mat)
        add_cylinder(bpy, "product_pedestal_rim", (0.0, 0.4, 0.81), 0.44, 0.03, gold_mat)
        shoe_mat = make_material(bpy, "mat_hero_shoe", (0.74, 0.12, 0.20, 1.0), style_id, 0.16, 0.35)
        add_box(bpy, "hero_shoe_L", (-0.11, 0.40, 0.87), (0.10, 0.24, 0.08), shoe_mat)
        add_cylinder(bpy, "hero_heel_L", (-0.11, 0.30, 0.86), 0.015, 0.10, gold_mat)
        add_box(bpy, "hero_shoe_R", (0.11, 0.44, 0.87), (0.10, 0.24, 0.08), shoe_mat)
        add_cylinder(bpy, "hero_heel_R", (0.11, 0.34, 0.86), 0.015, 0.10, gold_mat)


def setup_lighting_and_render(bpy, scene, style_id, width, height, fps, total_frames):
    scene.render.resolution_x = width
    scene.render.resolution_y = height
    scene.render.resolution_percentage = 100
    scene.render.fps = fps
    scene.frame_start = 1
    scene.frame_end = total_frames
    scene.render.image_settings.file_format = "PNG"

    # Prefer fast Eevee; fall back to Workbench only if Eevee unavailable
    available_engines = {item.identifier for item in scene.render.bl_rna.properties["engine"].enum_items}
    if "BLENDER_EEVEE_NEXT" in available_engines:
        scene.render.engine = "BLENDER_EEVEE_NEXT"
    elif "BLENDER_EEVEE" in available_engines:
        scene.render.engine = "BLENDER_EEVEE"
        scene.eevee.taa_render_samples = 16
        scene.eevee.use_gtao = True
    else:
        scene.render.engine = "BLENDER_WORKBENCH"

    if style_id == "manga":
        scene.render.use_freestyle = True
        scene.render.line_thickness = 1.8
    else:
        scene.render.use_freestyle = False

    # World ambient
    world = bpy.data.worlds.new("World3d")
    scene.world = world
    world.use_nodes = True
    bg = world.node_tree.nodes.get("Background")
    if bg is not None:
        if style_id == "manga":
            bg.inputs[0].default_value = (0.92, 0.92, 0.94, 1.0)
            bg.inputs[1].default_value = 0.75
        elif style_id == "cartoon":
            bg.inputs[0].default_value = (0.28, 0.24, 0.34, 1.0)
            bg.inputs[1].default_value = 0.65
        else:
            bg.inputs[0].default_value = (0.12, 0.11, 0.14, 1.0)
            bg.inputs[1].default_value = 0.45

    # Three-point drama lighting
    def add_light(name, ltype, loc, rot, energy, color):
        ldata = bpy.data.lights.new(name=name, type=ltype)
        ldata.energy = energy
        ldata.color = color
        if ltype == "AREA":
            ldata.size = 2.2
        lobj = bpy.data.objects.new(name=name, object_data=ldata)
        bpy.context.collection.objects.link(lobj)
        lobj.location = loc
        lobj.rotation_euler = rot

    add_light("KeyLight", "AREA", (1.8, -2.0, 2.8), (math.radians(52), 0.0, math.radians(32)), 260.0, (1.0, 0.93, 0.85))
    add_light("FillLight", "AREA", (-2.2, -1.6, 2.2), (math.radians(60), 0.0, math.radians(-38)), 110.0, (0.78, 0.88, 1.0))
    add_light("RimLight", "SPOT", (0.0, 2.4, 2.9), (math.radians(-45), 0.0, 0.0), 190.0, (1.0, 0.86, 0.68))


def setup_camera(bpy, scene, clip_type, has_people, is_upgrade, total_frames):
    cam_data = bpy.data.cameras.new("World3dCamera")
    cam_data.lens = 42.0
    cam_obj = bpy.data.objects.new("World3dCamera", cam_data)
    bpy.context.collection.objects.link(cam_obj)
    scene.camera = cam_obj

    target = bpy.data.objects.new("CamTarget", None)
    bpy.context.collection.objects.link(target)
    if clip_type == "env_product" or not has_people:
        target.location = (0.0, 0.4, 0.88)
        start_loc = (-0.55, -1.25, 1.18)
        end_loc = (0.45, -1.10, 1.06)
    elif is_upgrade:
        target.location = (0.0, 0.1, 0.55)
        start_loc = (0.35, -1.75, 0.45)
        end_loc = (-0.10, -2.05, 1.15)
    elif clip_type == "silent_emotion":
        target.location = (0.0, 0.1, 1.48)
        start_loc = (0.18, -1.55, 1.52)
        end_loc = (0.06, -1.22, 1.50)
    else:
        target.location = (0.0, 0.1, 1.32)
        start_loc = (-0.30, -2.20, 1.48)
        end_loc = (0.20, -1.95, 1.45)

    track = cam_obj.constraints.new(type="TRACK_TO")
    track.target = target
    track.track_axis = "TRACK_NEGATIVE_Z"
    track.up_axis = "UP_Y"

    cam_obj.location = start_loc
    cam_obj.keyframe_insert(data_path="location", frame=1)
    cam_obj.location = end_loc
    cam_obj.keyframe_insert(data_path="location", frame=total_frames)


def main():
    if "--" not in sys.argv:
        emit({"error": "Missing script arguments after '--'."})
        sys.exit(1)
    args = sys.argv[sys.argv.index("--") + 1:]
    if len(args) < 8:
        emit({"error": "Expected 8 arguments: payload scene_id output_dir style_id duration width height fps."})
        sys.exit(1)

    payload_path, scene_id, output_dir, style_id, dur_s, w_s, h_s, fps_s = args[:8]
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

    import bpy

    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene

    build_environment(bpy, loc_data, style_id, is_product_scene=(clip_type == "env_product" or not has_people))

    if has_people:
        if characters:
            if is_solo_closeup:
                focal = next((c for c in characters if (c.get("id") or "").lower() == speaker_id), characters[0])
                cast = [focal]
            else:
                cast = characters[:2]
        else:
            cast = [{"id": "heroine", "gender": "female", "heightMeters": 1.68}]
        positions = [(0.0, 0.1, 0.0)] if len(cast) == 1 else [(-0.48, 0.15, -0.35), (0.48, 0.15, 0.35)]
        for ch, (px, py, yaw) in zip(cast, positions):
            is_spk = (ch.get("id", "").lower() == speaker_id) or (len(cast) == 1)
            build_character(bpy, ch, px, py, yaw, style_id, is_spk, is_upgrade, total_frames)

    setup_lighting_and_render(bpy, scene, style_id, width, height, fps, total_frames)
    setup_camera(bpy, scene, "silent_emotion" if is_solo_closeup else clip_type, has_people, is_upgrade, total_frames)

    out_dir = Path(output_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    start_png = out_dir / f"{scene_id}_start_3d.png"
    end_png = out_dir / f"{scene_id}_end_3d.png"
    video_mp4 = out_dir / f"{scene_id}_3d.mp4"

    with tempfile.TemporaryDirectory(dir=str(out_dir)) as tmp:
        tmp_dir = Path(tmp)
        frame_pattern = tmp_dir / "frame_"
        scene.render.filepath = str(frame_pattern)

        # Render full frame sequence; fallback to Workbench if GPU/Eevee fails headlessly
        try:
            bpy.ops.render.render(animation=True)
        except Exception as exc:
            print(f"Eevee render failed ({exc}); falling back to BLENDER_WORKBENCH", file=sys.stderr)
            scene.render.engine = "BLENDER_WORKBENCH"
            bpy.ops.render.render(animation=True)

        first_rendered = tmp_dir / f"frame_{1:04d}.png"
        last_rendered = tmp_dir / f"frame_{total_frames:04d}.png"
        if not first_rendered.exists() or not last_rendered.exists():
            emit({"error": f"Blender did not write expected start/end frames for {scene_id}."})
            sys.exit(1)

        shutil.copyfile(first_rendered, start_png)
        shutil.copyfile(last_rendered, end_png)

        ffmpeg_cmd = [
            "ffmpeg", "-y", "-v", "error",
            "-framerate", str(fps),
            "-i", str(tmp_dir / "frame_%04d.png"),
            "-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", "veryfast", "-crf", "20",
            "-movflags", "+faststart",
            str(video_mp4)
        ]
        subprocess.check_call(ffmpeg_cmd, stderr=sys.stderr)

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
        print(f"render_world_3d.py error: {exc}", file=sys.stderr)
        emit({"error": str(exc)})
        sys.exit(1)
