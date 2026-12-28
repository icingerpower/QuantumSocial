"""Local speech preflight, Edge Neural / Kokoro World3D synthesis, and speech-envelope helpers."""
import asyncio
import hashlib
import json
import math
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import wave


EDGE_VOICE_MAP = {
    "af_heart": "en-US-AvaMultilingualNeural",
    "af_bella": "en-US-EmmaMultilingualNeural",
    "af_sarah": "en-US-JennyNeural",
    "af_nova": "en-US-AriaNeural",
    "af_jessica": "en-US-MichelleNeural",
    "af_nicole": "en-CA-ClaraNeural",
    "af_sky": "en-US-AnaNeural",
    "bf_emma": "en-GB-SoniaNeural",
    "bf_alice": "en-GB-LibbyNeural",
    "bf_isabella": "en-AU-NatashaNeural",
    "bf_lily": "en-GB-HollieNeural",
    "am_michael": "en-US-AndrewMultilingualNeural",
    "am_adam": "en-US-ChristopherNeural",
    "am_eric": "en-US-EricNeural",
    "am_liam": "en-US-BrianMultilingualNeural",
    "am_onyx": "en-US-RogerNeural",
    "am_fenrir": "en-US-SteffanNeural",
    "am_puck": "en-US-GuyNeural",
    "bm_george": "en-GB-RyanNeural",
    "bm_daniel": "en-GB-ThomasNeural",
    "bm_lewis": "en-GB-OliverNeural",
    "bm_fable": "en-AU-WilliamMultilingualNeural",
}


def resolve_edge_voice(voice_id, lang="en-us"):
    raw = (voice_id or "").strip()
    if "Neural" in raw:
        return raw
    low = raw.lower()
    if low in EDGE_VOICE_MAP:
        return EDGE_VOICE_MAP[low]
    is_gb = (lang or "").lower().startswith("en-gb") or low.startswith("b")
    is_male = low.startswith(("am_", "bm_"))
    if is_gb:
        return "en-GB-RyanNeural" if is_male else "en-GB-SoniaNeural"
    return "en-US-AndrewMultilingualNeural" if is_male else "en-US-AvaMultilingualNeural"


def synthesize_edge(text, edge_voice, pitch, speed, out_mp3_path):
    """Synthesize clean uniform speech via Microsoft Edge Neural TTS into out_mp3_path."""
    import edge_tts

    spoken_text = normalize_tts_text(text)
    if not spoken_text:
        raise ValueError("Empty dialogue text for Edge Neural synthesis.")
    # Edge Neural rate/pitch offsets: slight crisp pacing (+3%) matches short drama naturally
    rate_pct = int(round((max(0.75, min(1.35, float(speed))) - 1.0) * 100.0)) + 3
    rate_str = f"{rate_pct:+d}%"
    pitch_hz = int(round((max(0.85, min(1.15, float(pitch))) - 1.0) * 24.0))
    pitch_str = f"{pitch_hz:+d}Hz"

    async def _run():
        comm = edge_tts.Communicate(spoken_text, voice=edge_voice, rate=rate_str, pitch=pitch_str)
        await asyncio.wait_for(comm.save(str(out_mp3_path)), timeout=25.0)

    asyncio.run(_run())
    if not Path(out_mp3_path).is_file() or Path(out_mp3_path).stat().st_size < 256:
        raise RuntimeError("Edge Neural TTS returned empty audio.")


def run(*args):
    return subprocess.check_output(args, stderr=subprocess.PIPE, timeout=60)


def voice_settings(request):
    language = request["language"].lower()
    if not re.match(r"^(english|en)\b", language):
        raise ValueError("Separate dialogue currently supports English only.")
    profile = request["profile"].lower()
    accent = re.search(r"\b(british|london|uk|en-gb|english accent|southern english|young english|american|us|en-us)\b",
                       profile + " " + language)
    british = accent and accent[0] not in ("american", "us", "en-us")
    gender = re.search(r"\b(she|female|girl|woman|mother|lady|mezzo|alto|soprano|"
                       r"he|male|boy|man|father|tenor|baritone|bass)\b", profile)
    female = (gender and gender[0] in ("she", "female", "girl", "woman", "mother", "lady", "mezzo", "alto", "soprano")
              or not gender and ("her " in profile or request.get("speaker") == "heroine"))
    young = bool(re.search(r"\b(child|boy|girl|schoolboy|schoolgirl|young english voice|preteen)\b", profile))
    if british:
        voice = ("bf_lily" if young else "bf_emma") if female else ("bm_fable" if young else "bm_george")
    else:
        voice = ("af_sky" if young else "af_heart") if female else ("am_puck" if young else "am_michael")
    return voice, "en-gb" if british else "en-us", 1.13 if young else 1.


_TTS_TITLE_NO_DOT_RE = re.compile(
    r"\b(Mr|Mrs|Dr|Prof|Sr|Jr|Lt|Capt|Sgt|Rev|Hon|Gov|Sen|Rep)\.(?=\s+[A-Za-z])"
)
_TTS_MS_RE = re.compile(r"\bMs\.?(?=\s+[A-Z])")
_TTS_ST_RE = re.compile(r"\bSt\.(?=\s+[A-Z])")


def normalize_tts_text(text):
    """Prevent TTS sentence-boundary pauses on honorific periods and misread 'Ms.'."""
    cleaned = (text or "").strip()
    if not cleaned:
        return ""
    cleaned = _TTS_MS_RE.sub("Miz", cleaned)
    cleaned = _TTS_ST_RE.sub("Saint", cleaned)
    cleaned = _TTS_TITLE_NO_DOT_RE.sub(r"\1", cleaned)
    return cleaned


def synthesize(home, text, voice, lang, pitch, path):
    import numpy as np
    import onnxruntime as rt
    from kokoro_onnx import Kokoro
    spoken_text = normalize_tts_text(text)
    opts = rt.SessionOptions()
    opts.intra_op_num_threads = opts.inter_op_num_threads = 1
    session = rt.InferenceSession(str(home / "kokoro-v1.0.int8.onnx"), sess_options=opts,
                                  providers=["CPUExecutionProvider"])
    engine = Kokoro.from_session(session, str(home / "voices-v1.0.bin"))
    samples, rate = engine.create(spoken_text, voice=voice, lang=lang, speed=1 / pitch)
    if not np.isfinite(samples).all() or np.max(np.abs(samples)) < .01:
        raise ValueError("Local voice returned no audible dialogue.")
    with wave.open(str(path), "wb") as track:
        track.setparams((1, 2, round(rate * pitch), 0, "NONE", ""))
        track.writeframes((np.clip(samples, -1., 1.) * 32767).astype("<i2").tobytes())


def duration(path):
    with wave.open(str(path)) as track:
        return track.getnframes() / track.getframerate()


def prepare(request, home):
    text = request["line"].strip()
    if not text:
        raise ValueError("Missing off-camera line.")
    voice, lang, pitch = voice_settings(request)
    key = hashlib.sha256(json.dumps([request, voice, lang, pitch], sort_keys=True).encode()).hexdigest()[:24]
    track = Path(f"speech_{key}.wav")
    hold = max(0., request["hold"])
    start = max(.14, hold if request["timing"] == "before" else 0.)
    end = request["edit"] - max(.18, hold if request["timing"] == "after" else 0.)
    if end - start < .35:
        raise ValueError("No room for the line and reaction.")
    if not track.exists():
        with tempfile.TemporaryDirectory(dir=".") as tmp:
            raw = Path(tmp) / "raw.wav"
            fitted = Path(tmp) / "fitted.wav"
            synthesize(home, text, voice, lang, pitch, raw)
            length = duration(raw)
            speed = max(1., length / (end - start))
            if speed > 1.18:
                raise ValueError("The complete line needs a longer shot.")
            if request["timing"] == "under":
                cue = request["cue"]
                if cue > 0 and not start <= cue <= end:
                    raise ValueError("Reaction cue outside available dialogue time.")
                start = max(start, min(end - length / speed, cue + .2 - length / speed))
            run("ffmpeg", "-v", "error", "-filter_threads", "1", "-i", raw,
                "-af", f"atempo={speed},aresample=24000,adelay={round(start * 1000)}:all=1",
                "-threads", "1", fitted)
            if not start + .2 < duration(fitted) <= end + .05:
                raise ValueError("Dialogue does not fit the cut.")
            fitted.replace(track)
    return dict(path=str(track.resolve()), voice=voice, end=round(duration(track), 3))


def mux(source, speech):
    length = float(run("ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
                       "stream=duration", "-of", "csv=p=0", source))
    if not length >= duration(speech) + .08:
        raise ValueError("Downloaded take ends before the complete line.")
    output = Path(source).with_suffix(".dialogue.mp4")
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        result = Path(tmp) / "mix.mp4"
        run("ffmpeg", "-v", "error", "-filter_threads", "1", "-i", source, "-i", speech,
            "-map", "0:v:0", "-map", "1:a:0", "-c:v", "copy", "-c:a", "aac",
            "-af", "apad", "-t", str(length), "-threads", "1", result)
        result.replace(output)
    return dict(path=str(output.resolve()))


def advance_audio(request):
    """Keep the original video packets and move a verified off-camera line earlier."""
    source = Path(request["source"])
    shift = float(request["advance"])
    if not 0 < shift <= 1 or request["speechStart"] - shift < .15:
        raise ValueError("Insufficient lead time to advance dialogue safely.")
    length = float(run("ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
                       "stream=duration", "-of", "csv=p=0", source))
    if not request["speechStart"] < request["speechEnd"] <= length:
        raise ValueError("Speech timing outside the clip.")
    output = source.with_suffix(".retimed.mp4")
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        result = Path(tmp) / "retimed.mp4"
        run("ffmpeg", "-v", "error", "-filter_threads", "1", "-i", source,
            "-map", "0:v:0", "-map", "0:a:0", "-c:v", "copy", "-c:a", "aac",
            "-af", f"atrim=start={shift},asetpts=PTS-STARTPTS,apad",
            "-t", str(length), "-threads", "1", result)
        result.replace(output)
    return dict(path=str(output.resolve()))


def world3d_speak(request, home):
    """Synthesize one character line using uniform Edge Neural TTS (with automatic local Kokoro fallback)."""
    text = (request.get("text") or "").strip()
    if not text:
        raise ValueError("Missing dialogue text for world3d_speak.")
    voice = (request.get("voiceId") or "af_heart").strip()
    lang = (request.get("lang") or ("en-gb" if voice.startswith("b") else "en-us")).strip()
    pitch = float(request.get("pitch") or 1.0)
    speed = float(request.get("speed") or 1.0)
    engine_pref = (request.get("engine") or os.getenv("QS_WORLD3D_VOICE_ENGINE") or "edge").strip().lower()
    edge_voice = resolve_edge_voice(voice, lang)
    out_path = Path(request["outputPath"])
    out_path.parent.mkdir(parents=True, exist_ok=True)
    spoken_text = normalize_tts_text(text)

    want_edge = engine_pref not in ("kokoro", "local")
    key_engine = f"v3_edge:{edge_voice}" if want_edge else f"v2_kokoro:{voice}"
    key = hashlib.sha256(
        json.dumps([key_engine, spoken_text, lang, round(pitch, 3), round(speed, 3)], sort_keys=True).encode()
    ).hexdigest()[:20]
    cache_marker = out_path.with_suffix(".key")
    if out_path.is_file() and cache_marker.is_file() and cache_marker.read_text(encoding="utf-8").strip() == key:
        return dict(
            path=str(out_path.resolve()),
            voice=voice,
            edgeVoice=edge_voice if want_edge else "",
            engine="edge_neural" if want_edge else "kokoro",
            durationSec=round(duration(out_path), 3),
        )

    used_engine = "kokoro"
    with tempfile.TemporaryDirectory(dir=str(out_path.parent)) as tmp:
        fitted = Path(tmp) / "fitted.wav"
        edge_ok = False
        if want_edge:
            raw_mp3 = Path(tmp) / "raw.mp3"
            try:
                synthesize_edge(text, edge_voice, pitch, speed, raw_mp3)
                run(
                    "ffmpeg", "-y", "-v", "error", "-filter_threads", "1", "-i", str(raw_mp3),
                    "-af", "highpass=f=80,acompressor=threshold=-18dB:ratio=2.5:makeup=2dB,aresample=48000,apad=pad_dur=0.18",
                    "-ac", "2", "-c:a", "pcm_s16le", "-threads", "1", str(fitted),
                )
                edge_ok = fitted.is_file() and fitted.stat().st_size > 512
                if edge_ok:
                    used_engine = "edge_neural"
            except Exception as exc:
                sys.stderr.write(f"[story_dialogue] Edge Neural TTS unavailable ({exc}); falling back to local Kokoro.\n")

        if not edge_ok:
            raw = Path(tmp) / "raw.wav"
            synthesize(home, text, voice, lang, pitch, raw)
            atempo = max(0.75, min(1.35, speed))
            run("ffmpeg", "-y", "-v", "error", "-filter_threads", "1", "-i", str(raw),
                "-af", f"atempo={atempo},aresample=48000,apad=pad_dur=0.18",
                "-ac", "2", "-c:a", "pcm_s16le", "-threads", "1", str(fitted))
            used_engine = "kokoro"

        fitted.replace(out_path)

    if used_engine == "edge_neural" or not want_edge:
        cache_marker.write_text(key, encoding="utf-8")
    elif cache_marker.exists():
        cache_marker.unlink()
    return dict(
        path=str(out_path.resolve()),
        voice=voice,
        edgeVoice=edge_voice if used_engine == "edge_neural" else "",
        engine=used_engine,
        durationSec=round(duration(out_path), 3),
    )


def detect_video_speech_bounds(request):
    """Inspect a generated video's native audio track and return safe speech & trim bounds."""
    video_path = Path(request["videoPath"])
    if not video_path.is_file():
        raise ValueError(f"Video not found: {video_path}")
    lead_pad = max(0.0, float(request.get("leadPadSec", 0.35)))
    tail_pad = max(0.0, float(request.get("tailPadSec", 0.65)))
    min_dur = max(0.8, float(request.get("minDurationSec", 2.0)))

    total_sec = float(run(
        "ffprobe", "-v", "error", "-show_entries", "format=duration",
        "-of", "csv=p=0", str(video_path),
    ).decode().strip() or "0")

    with tempfile.TemporaryDirectory(dir=str(video_path.parent)) as tmp:
        vid_wav = Path(tmp) / "speech_bp.wav"
        try:
            run(
                "ffmpeg", "-y", "-v", "error", "-filter_threads", "1",
                "-i", str(video_path), "-vn",
                "-af", "highpass=f=220,lowpass=f=3400",
                "-ac", "1", "-ar", "16000", "-c:a", "pcm_s16le",
                "-threads", "1", str(vid_wav),
            )
        except Exception:
            return dict(
                hasAudio=False, totalSec=round(total_sec, 3),
                speechStartSec=0.0, speechEndSec=round(total_sec, 3),
                trimStartSec=0.0, trimEndSec=round(total_sec, 3),
            )

        if not vid_wav.is_file() or vid_wav.stat().st_size <= 256:
            return dict(
                hasAudio=False, totalSec=round(total_sec, 3),
                speechStartSec=0.0, speechEndSec=round(total_sec, 3),
                trimStartSec=0.0, trimEndSec=round(total_sec, 3),
            )

        sp_start, sp_end, wav_total, _ = _detect_speech_window(
            vid_wav, abs_thresh=0.012, rel_thresh=0.08, lead_pad=0.0, tail_pad=0.0
        )
        eff_total = max(total_sec, wav_total)
        if sp_start is None or sp_end is None or (sp_end - sp_start) < 0.25:
            return dict(
                hasAudio=True, speechDetected=False, totalSec=round(eff_total, 3),
                speechStartSec=0.0, speechEndSec=round(eff_total, 3),
                trimStartSec=0.0, trimEndSec=round(eff_total, 3),
            )

        trim_start = max(0.0, sp_start - lead_pad)
        trim_end = min(eff_total, sp_end + tail_pad)
        if trim_end - trim_start < min_dur:
            trim_end = min(eff_total, trim_start + min_dur)
        return dict(
            hasAudio=True,
            speechDetected=True,
            totalSec=round(eff_total, 3),
            speechStartSec=round(sp_start, 3),
            speechEndSec=round(sp_end, 3),
            trimStartSec=round(trim_start, 3),
            trimEndSec=round(trim_end, 3),
        )


def _detect_speech_window(wav_path, abs_thresh=0.015, rel_thresh=0.14, lead_pad=0.03, tail_pad=0.08):
    """Return (start_sec, end_sec, total_sec, peak_rms) of active speech in a mono 16-bit PCM WAV."""
    with wave.open(str(wav_path), "rb") as wf:
        sr = wf.getframerate()
        nch = wf.getnchannels()
        sw = wf.getsampwidth()
        nframes = wf.getnframes()
        raw = wf.readframes(nframes)
    if sr <= 0 or sw != 2 or nframes <= 0:
        return None, None, 0.0, 0.0
    total_sec = nframes / float(sr)
    frame_samples = max(1, int(sr * 0.02))  # 20ms windows
    total_samples = nframes * nch
    samples = struct.unpack(f"<{total_samples}h", raw[:total_samples * 2])
    if nch > 1:
        samples = samples[::nch]

    rms_list = []
    for pos in range(0, len(samples), frame_samples):
        chunk = samples[pos:pos + frame_samples]
        if not chunk:
            break
        sq = sum(s * s for s in chunk) / float(len(chunk))
        rms_list.append(math.sqrt(sq) / 32768.0)

    if not rms_list:
        return None, None, total_sec, 0.0
    peak = max(rms_list)
    if peak < abs_thresh:
        return None, None, total_sec, peak

    thresh = max(abs_thresh, peak * rel_thresh)
    active = [idx for idx, val in enumerate(rms_list) if val >= thresh]
    if not active:
        return None, None, total_sec, peak

    start_sec = max(0.0, active[0] * 0.02 - lead_pad)
    end_sec = min(total_sec, (active[-1] + 1) * 0.02 + tail_pad)
    return start_sec, end_sec, total_sec, peak


def align_voice_to_video(request):
    """Align locked Kokoro TTS voice onset & tempo to a generated video clip's native speech envelope.

    Keeps 100% of the locked character voice identity while matching when the actor's
    lips actually open and close in the generated video clip, without clipping soft final syllables.
    """
    video_path = Path(request["videoPath"])
    voice_path = Path(request["voicePath"])
    out_path = Path(request["outputPath"])
    if not voice_path.is_file():
        raise ValueError(f"Voice WAV not found: {voice_path}")

    tts_total = duration(voice_path)
    fallback = dict(
        path=str(voice_path.resolve()),
        aligned=False,
        voiceStartSec=0.0,
        voiceEndSec=round(tts_total, 3),
        atempo=1.0,
    )
    if not video_path.is_file():
        return fallback

    with tempfile.TemporaryDirectory(dir=str(out_path.parent)) as tmp:
        vid_wav = Path(tmp) / "vid_speech.wav"
        tts_mono = Path(tmp) / "tts_mono.wav"
        try:
            # Speech bandpass (200Hz-3400Hz) isolates spoken dialogue from room rumble/music
            run("ffmpeg", "-y", "-v", "error", "-filter_threads", "1",
                "-i", str(video_path), "-vn",
                "-af", "highpass=f=200,lowpass=f=3400",
                "-ac", "1", "-ar", "16000", "-c:a", "pcm_s16le",
                "-threads", "1", str(vid_wav))
        except Exception:
            return fallback

        if not vid_wav.is_file() or vid_wav.stat().st_size <= 256:
            return fallback

        v_start, v_end, v_total, v_peak = _detect_speech_window(
            vid_wav, abs_thresh=0.015, rel_thresh=0.14, lead_pad=0.02, tail_pad=0.08
        )
        if v_start is None or v_end is None or (v_end - v_start) < 0.35:
            return fallback

        # Detect active speech window inside the clean Kokoro WAV using a low silence floor
        # so quiet trailing consonants and falling final syllables are NEVER clipped off.
        run("ffmpeg", "-y", "-v", "error", "-filter_threads", "1",
            "-i", str(voice_path), "-ac", "1", "-ar", "16000", "-c:a", "pcm_s16le",
            "-threads", "1", str(tts_mono))
        t_start, t_end, _, _ = _detect_speech_window(
            tts_mono, abs_thresh=0.003, rel_thresh=0.025, lead_pad=0.03, tail_pad=0.14
        )
        if t_start is None or t_end is None or (t_end - t_start) < 0.20:
            t_start, t_end = 0.0, tts_total

        # Keep extra trailing release on the clean TTS clip so final syllables fade out naturally.
        trim_start = max(0.0, t_start)
        trim_end = min(tts_total, max(t_end + 0.08, tts_total - 0.04))
        kept_tts_dur = max(0.20, trim_end - trim_start)

        vid_dur = max(0.35, v_end - v_start)
        tts_dur = max(0.20, t_end - t_start)
        # Keep tempo within a natural range so the locked Kokoro character voice never distorts
        atempo = max(0.85, min(1.18, tts_dur / vid_dur))
        # Ensure the full kept line (including final-syllable release) finishes inside the video clip
        # so downstream muxing never truncates the last word.
        safe_clip_dur = max(0.30, v_total - 0.05)
        if kept_tts_dur / atempo > safe_clip_dur:
            atempo = min(1.24, max(atempo, kept_tts_dur / safe_clip_dur))

        aligned_speech_dur = tts_dur / atempo
        aligned_kept_dur = kept_tts_dur / atempo

        # Avoid pushing the end past the video clip if the actor started very late
        max_start = max(0.0, v_total - aligned_kept_dur - 0.04)
        eff_start = min(v_start, max_start) if v_total > aligned_kept_dur + 0.06 else 0.0
        delay_ms = max(0, int(round(eff_start * 1000.0)))

        out_path.parent.mkdir(parents=True, exist_ok=True)
        tmp_out = Path(tmp) / "aligned.wav"
        af = (
            f"atrim=start={trim_start:.3f}:end={trim_end:.3f},asetpts=PTS-STARTPTS,"
            f"atempo={atempo:.4f},aresample=48000,"
            f"adelay={delay_ms}:all=1,apad=pad_dur=0.12"
        )
        run("ffmpeg", "-y", "-v", "error", "-filter_threads", "1",
            "-i", str(voice_path), "-af", af, "-ac", "2", "-c:a", "pcm_s16le",
            "-threads", "1", str(tmp_out))
        tmp_out.replace(out_path)
        return dict(
            path=str(out_path.resolve()),
            aligned=True,
            voiceStartSec=round(eff_start, 3),
            voiceEndSec=round(min(v_total, eff_start + aligned_speech_dur), 3),
            atempo=round(atempo, 4),
            videoSpeechStart=round(v_start, 3),
            videoSpeechEnd=round(v_end, 3),
        )


def main():
    home = Path(os.getenv("QS_STORY_VOICE_DIR") or
                Path(os.getenv("XDG_DATA_HOME") or Path.home() / ".local/share") / "quantumsocial/story-voice")
    if sys.argv[1] in ("prepare", "world3d_speak"):
        python = home / "env/bin/python"
        if not python.is_file():
            raise ValueError("Install local English voices with model/videogen/install_story_voice.sh.")
        if Path(sys.prefix) != python.parent.parent:
            os.environ.update(OPENBLAS_NUM_THREADS="1", OMP_NUM_THREADS="1")
            os.execv(python, [str(python), *sys.argv])
        req = json.load(sys.stdin)
        if sys.argv[1] == "world3d_speak":
            return world3d_speak(req, home)
        return prepare(req, home)
    request = json.load(sys.stdin)
    if sys.argv[1] == "advance":
        return advance_audio(request)
    if sys.argv[1] == "align_voice_to_video":
        return align_voice_to_video(request)
    if sys.argv[1] == "detect_video_speech_bounds":
        return detect_video_speech_bounds(request)
    return mux(request["source"], request["speech"])


if __name__ == "__main__":
    try:
        print(json.dumps(main()))
    except Exception as exc:
        print(json.dumps({"error": str(exc)}))
        sys.exit(1)
