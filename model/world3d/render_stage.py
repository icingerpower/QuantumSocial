"""Render a persisted World3D stage in Chromium WebGL2 using local, versioned assets."""
import base64
from contextlib import contextmanager
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import secrets
from threading import Thread
import io
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile
from urllib.request import urlopen
import wave
from hashlib import sha256

try:
    import numpy as np
    from PIL import Image
    from playwright.sync_api import sync_playwright
except ImportError as error:
    print("WORLD3D_JSON:" + json.dumps({"error": f"{error}. Install the World3D dependencies with "
                                      "python3 -m pip install numpy pillow playwright and "
                                      "python3 -m playwright install chromium"}), flush=True)
    raise SystemExit(1) from error


CACHE = Path(os.getenv("XDG_CACHE_HOME") or Path.home() / ".cache") / "quantumsocial/world3d"
SOURCE = "https://raw.githubusercontent.com/memoriesrohit/avatar-studio/2fd9ec82fbe1613d40ae38aadcca3f410725f740/"
THREE = "https://registry.npmjs.org/three/-/three-0.180.0.tgz"
MODULES = ["build/three.module.js", "build/three.core.js", "examples/jsm/loaders/GLTFLoader.js",
           "examples/jsm/loaders/HDRLoader.js", "examples/jsm/utils/BufferGeometryUtils.js"]
MODELS = {
    "female": ["sophia_formal", "mia_smart", "aisha_formal", "emma_casual",
               "mei_casual", "olivia_smart", "priya_casual", "hannah_casual"],
    "male": ["james_formal", "marcus_formal", "daniel_formal", "kenji_formal", "arjun_smart",
             "ethan_casual", "noah_smart", "ryan_smart", "leo_smart", "luca_smart",
             "carlos_casual", "andre_casual"],
}


def asset(url, checksum=None):
    path = CACHE / url.split("/")[-1]
    def valid(content):
        if checksum:
            return sha256(content).hexdigest() == checksum
        if path.suffix == ".glb":
            return content.startswith(b"glTF") and int.from_bytes(content[8:12], "little") == len(content)
        if path.suffix == ".hdr":
            return content.startswith((b"#?RADIANCE", b"#?RGBE"))
        return bool(content)

    if path.is_file():
        data = path.read_bytes()
        if valid(data):
            return data
    CACHE.mkdir(parents=True, exist_ok=True)
    try:
        with urlopen(url, timeout=60) as response:
            data = response.read()
    except OSError as error:
        raise RuntimeError(f"Unable to download {path.name} for the local 3D asset cache: {error}") from error
    if not valid(data):
        raise ValueError(f"Incomplete or unexpected download for {path.name}")
    with tempfile.NamedTemporaryFile(dir=CACHE, delete=False) as tmp:
        tmp.write(data)
    os.replace(tmp.name, path)
    return data


def resources(payload):
    # Rocketbox characters and animation, converted by Rohit Biradar. Cache MIT notices with assets.
    for notice in ("LICENSE", "THIRD_PARTY_NOTICES.md"):
        asset(SOURCE + notice)
    files = {"stage_props.js": Path(__file__).with_name("stage_props.js").read_bytes(),
             "stage.js": Path(__file__).with_name("stage.js").read_bytes(),
             "studio.hdr": asset(SOURCE + "assets/studio_small_09_1k.hdr")}
    archive = asset(THREE, "ad66d724565ee29a2467277fa84daa5ed0211d6b8d446e9ef29f6bae0cd14144")
    with tarfile.open(fileobj=io.BytesIO(archive)) as package:
        for name in MODULES:
            files[name] = package.extractfile("package/" + name).read()
    portrait = payload["set"].get("portrait")
    for actor in payload["characters"] + ([portrait] if portrait else []):
        models = MODELS.get(actor["gender"].lower(), MODELS["female"])
        model = models[actor["modelIndex"] % len(models)] + ".glb"
        actor["model"] = model
        files[model] = asset(SOURCE + "models/" + model)
    return files


def speech(path, fps):
    if not path:
        return []
    with wave.open(path) as wav:
        if wav.getsampwidth() != 2:
            raise ValueError("Expected 16-bit PCM dialogue")
        samples = np.frombuffer(wav.readframes(wav.getnframes()), dtype="<i2").astype(float)
        samples = samples.reshape(-1, wav.getnchannels()).mean(axis=1)
        step = wav.getframerate() / fps
    energy = []
    for frame in range(math.ceil(len(samples) / step)):
        chunk = samples[round(frame * step):round((frame + 1) * step)]
        if chunk.size:
            energy.append(math.sqrt(np.mean(chunk * chunk)))
    if not energy:
        return []
    scale = max(100, np.percentile(energy, 95))
    return np.clip(np.array(energy) / scale, 0, 1).tolist()


@contextmanager
def asset_server(files):
    """Serve the fixed in-memory asset map only, without base64 copies of each GLB over Playwright."""
    token = '/' + secrets.token_urlsafe(24) + '/'
    html = b'<script type="importmap">{"imports":{"three":"./build/three.module.js"}}</script>'

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, fmt, *args):
            pass

        def do_GET(self):
            if not self.path.startswith(token):
                self.send_error(404)
                return
            name = self.path[len(token):]
            content = files.get(name) if name else html
            if content is None:
                self.send_error(404)
                return
            kind = 'text/javascript' if name.endswith('.js') else 'application/octet-stream'
            self.send_response(200)
            self.send_header('Content-Type', kind if name else 'text/html')
            self.send_header('Content-Length', str(len(content)))
            self.send_header('Cache-Control', 'no-store')
            self.send_header('Content-Security-Policy', "default-src 'self' blob: data:; script-src 'self' 'unsafe-inline'")
            self.end_headers()
            self.wfile.write(content)

    with ThreadingHTTPServer(('127.0.0.1', 0), Handler) as server:
        worker = Thread(target=server.serve_forever, args=(.05,), daemon=True)
        worker.start()
        try:
            yield f'http://127.0.0.1:{server.server_port}{token}'
        finally:
            server.shutdown()
            worker.join()


def render(payload, directory):
    scene = payload["scene"]
    fps = payload["fps"]
    frames = max(2, round(payload["durationSec"] * fps))
    payload["speech"] = speech(scene.get("voiceAudioPath"), fps)
    scene_id = scene["sceneId"]
    if not scene_id or Path(scene_id).name != scene_id:
        raise ValueError("Invalid scene id")
    files = resources(payload)
    outputs = {"video": scene_id + "_3d.mp4", "startFrame": scene_id + "_start_3d.png",
               "endFrame": scene_id + "_end_3d.png"}
    with tempfile.TemporaryDirectory(dir=directory) as tmp, sync_playwright() as playwright, asset_server(files) as origin:
        args = ["--use-gl=angle", "--use-angle=gl", "--enable-gpu", "--ignore-gpu-blocklist"]
        browser = playwright.chromium.launch(args=args)
        page = browser.new_page()
        if not page.evaluate("!!document.createElement('canvas').getContext('webgl2')"):
            browser.close()
            browser = playwright.chromium.launch(args=["--enable-unsafe-swiftshader"])
            page = browser.new_page()
        page.goto(origin)
        page.evaluate("async data => { window.draw = await (await import('./stage.js')).stage(data) }", payload)
        if payload.get("referenceOnly"):
            # Inspect the completed printout, not the empty printer slot.
            progress = 1 if payload['shot']['detail'] == 'terminal' else 0
            image = page.evaluate("t => draw(0, t)", progress)
            path = Path(tmp) / outputs["startFrame"]
            with Image.open(io.BytesIO(base64.b64decode(image.split(",")[1]))) as still:
                still.save(path)
            browser.close()
            final = directory / path.name
            os.replace(path, final)
            return {"startFrame": str(final), "durationSec": 0}
        # Frames arrive serially from WebGL. Avoid starting a second pool of workers
        # for decoding, colour conversion and encoding on high core-count machines.
        cmd = ["ffmpeg", "-v", "error", "-filter_threads", "1", "-threads", "1",
               "-f", "image2pipe", "-framerate", str(fps), "-i", "-",
               "-an", "-c:v", "libx264", "-threads", "1", "-crf", "16", "-preset", "veryfast", "-pix_fmt", "yuv420p",
               "-movflags", "+faststart", str(Path(tmp) / outputs["video"])]
        with subprocess.Popen(cmd, stdin=subprocess.PIPE) as encoder:
            for i in range(frames):
                data = page.evaluate("([i,t]) => draw(i,t)", [i, i / (frames - 1)])
                jpg = base64.b64decode(data.split(",")[1])
                encoder.stdin.write(jpg)
                if i in (0, frames - 1):
                    key = "startFrame" if i == 0 else "endFrame"
                    Image.open(io.BytesIO(jpg)).save(Path(tmp) / outputs[key])
        if encoder.returncode:
            raise RuntimeError("FFmpeg could not encode the 3D scene")
        browser.close()
        for name in outputs.values():
            os.replace(Path(tmp) / name, directory / name)
    return {**{key: str(directory / name) for key, name in outputs.items()}, "durationSec": frames / fps}


if __name__ == "__main__":
    try:
        result = render(json.loads(Path(sys.argv[1]).read_text()), Path(sys.argv[2]))
    except Exception as error:
        result = {"error": str(error)}
    print("WORLD3D_JSON:" + json.dumps(result), flush=True)
