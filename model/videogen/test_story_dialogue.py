"""Offline dialogue timing tests. The synthetic fixture needs no voice model."""
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import wave

import story_dialogue as dialogue


class DialogueTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.addCleanup(os.chdir, Path.cwd())
        os.chdir(folder.name)
        self.request = dict(language="English", speaker="boy", profile="Young English voice",
                            timing="under", cue=3.2, hold=.5, edit=6, line="Can I call my dad?")

    @staticmethod
    def synthesize(home, text, voice, lang, pitch, path):
        with wave.open(str(path), "wb") as track:
            track.setparams((1, 2, 24000, 0, "NONE", ""))
            track.writeframes(bytes(48000))

    def test_preflight_cached_and_aligned_with_reaction(self):
        with patch.object(dialogue, "synthesize", side_effect=self.synthesize) as synth:
            track = dialogue.prepare(self.request, None)
            self.assertEqual(track, dialogue.prepare(self.request, None))
            self.assertEqual(synth.call_count, 1)
            self.assertGreater(track["end"], 3.2)
            self.assertLess(track["end"], 3.6)
            self.assertNotEqual(dialogue.prepare(dict(self.request, line="Another line."), None)["path"],
                                track["path"])

    def test_no_truncation_or_language_substitution(self):
        with patch.object(dialogue, "synthesize", side_effect=self.synthesize):
            with self.assertRaisesRegex(ValueError, "longer shot"):
                dialogue.prepare(dict(self.request, timing="after", edit=1.3), None)
            with self.assertRaisesRegex(ValueError, "English only"):
                dialogue.prepare(dict(self.request, language="French"), None)
            with self.assertRaisesRegex(ValueError, "outside"):
                dialogue.prepare(dict(self.request, cue=9), None)
        self.assertEqual(list(Path.cwd().glob("speech*.wav")), [])

    def test_short_provider_video_is_preserved(self):
        self.synthesize(None, None, None, None, None, "line.wav")
        with patch.object(dialogue, "run", return_value=b"0.9") as run:
            with self.assertRaisesRegex(ValueError, "before the complete line"):
                dialogue.mux("raw.mp4", "line.wav")
            run.assert_called_once()

    def test_advance_does_not_cut_into_speech_or_run_past_the_take(self):
        request = dict(source="take.mp4", speechStart=.50, speechEnd=2.96, advance=.50)
        with patch.object(dialogue, "run", return_value=b"2.90") as run:
            with self.assertRaisesRegex(ValueError, "lead time"):
                dialogue.advance_audio(request)
            run.assert_not_called()
            with self.assertRaisesRegex(ValueError, "outside"):
                dialogue.advance_audio(dict(request, speechStart=1.96))
            run.assert_called_once()
        self.assertFalse(Path("take.retimed.mp4").exists())

    def test_align_voice_to_video_matches_speech_onset_and_tempo(self):
        import math
        import struct
        import subprocess

        # Build a 3.5s video whose native speech tone starts at 0.60s and lasts 1.80s (0.60..2.40s)
        vid_path = Path("actor.mp4")
        subprocess.check_call([
            "ffmpeg", "-y", "-v", "error",
            "-f", "lavfi", "-i", "color=c=black:s=160x160:d=3.5:r=15",
            "-f", "lavfi", "-i", "sine=frequency=440:duration=1.8:sample_rate=16000",
            "-filter_complex", "[1:a]adelay=600:all=1,apad=whole_dur=3.5[a]",
            "-map", "0:v:0", "-map", "[a]",
            "-c:v", "libx264", "-pix_fmt", "yuv420p", "-c:a", "aac",
            str(vid_path),
        ])
        # Build a 2.0s locked Kokoro voice WAV starting at 0.0s
        voice_path = Path("kokoro.wav")
        sr = 16000
        samples = [int(14000 * math.sin(2.0 * math.pi * 300.0 * i / sr)) for i in range(int(sr * 2.0))]
        with wave.open(str(voice_path), "wb") as wf:
            wf.setparams((1, 2, sr, 0, "NONE", ""))
            wf.writeframes(struct.pack(f"<{len(samples)}h", *samples))

        out_path = Path("aligned.wav")
        res = dialogue.align_voice_to_video({
            "videoPath": str(vid_path),
            "voicePath": str(voice_path),
            "outputPath": str(out_path),
        })
        self.assertTrue(res["aligned"])
        self.assertTrue(out_path.is_file())
        self.assertAlmostEqual(res["voiceStartSec"], 0.60, delta=0.12)
        self.assertGreater(res["atempo"], 1.02)
        self.assertLessEqual(res["atempo"], 1.18)

    def test_normalize_tts_text_removes_honorific_pauses(self):
        self.assertEqual(
            dialogue.normalize_tts_text("Actually, Mrs. Bell, I'll be questioning Mr. Gray."),
            "Actually, Mrs Bell, I'll be questioning Mr Gray.",
        )
        self.assertEqual(
            dialogue.normalize_tts_text("Dr. Smith met Ms. Lane at St. Jude."),
            "Dr Smith met Miz Lane at Saint Jude.",
        )
        # Sentence-ending periods remain intact.
        self.assertEqual(
            dialogue.normalize_tts_text("Sit down. Now."),
            "Sit down. Now.",
        )

    def test_align_voice_to_video_preserves_quiet_final_syllable(self):
        import math
        import struct
        import subprocess

        # 3.6s video with native speech from 0.25s..2.85s
        vid_path = Path("actor_tail.mp4")
        subprocess.check_call([
            "ffmpeg", "-y", "-v", "error",
            "-f", "lavfi", "-i", "color=c=black:s=160x160:d=3.6:r=15",
            "-f", "lavfi", "-i", "sine=frequency=440:duration=2.6:sample_rate=16000",
            "-filter_complex", "[1:a]adelay=250:all=1,apad=whole_dur=3.6[a]",
            "-map", "0:v:0", "-map", "[a]",
            "-c:v", "libx264", "-pix_fmt", "yuv420p", "-c:a", "aac",
            str(vid_path),
        ])
        # Kokoro-like WAV: 2.0s loud body (amp=16000) + 0.35s quiet falling final syllable
        # (amp=1400, ~8.7% of peak — well below the old 20% threshold!) + 0.18s silence pad
        voice_path = Path("kokoro_soft_tail.wav")
        sr = 16000
        samples = []
        for i in range(int(sr * 2.0)):
            samples.append(int(16000 * math.sin(2.0 * math.pi * 320.0 * i / sr)))
        for i in range(int(sr * 0.35)):
            samples.append(int(1400 * math.sin(2.0 * math.pi * 240.0 * i / sr)))
        samples.extend([0] * int(sr * 0.18))
        with wave.open(str(voice_path), "wb") as wf:
            wf.setparams((1, 2, sr, 0, "NONE", ""))
            wf.writeframes(struct.pack(f"<{len(samples)}h", *samples))

        out_path = Path("aligned_tail.wav")
        res = dialogue.align_voice_to_video({
            "videoPath": str(vid_path),
            "voicePath": str(voice_path),
            "outputPath": str(out_path),
        })
        self.assertTrue(res["aligned"])
        self.assertTrue(out_path.is_file())
        # Aligned audio must retain the full 2.35s speech (including the quiet 0.35s final syllable),
        # and finish cleanly before the 3.6s video ends.
        self.assertGreaterEqual(res["voiceEndSec"] - res["voiceStartSec"], 2.30)
        self.assertLessEqual(dialogue.duration(out_path), 3.60)
        # Verify the quiet final syllable still has audible energy in the aligned WAV
        with wave.open(str(out_path), "rb") as wf:
            out_sr = wf.getframerate()
            out_ch = wf.getnchannels()
            raw = wf.readframes(wf.getnframes())
        out_s = struct.unpack(f"<{len(raw)//2}h", raw)[::out_ch]
        tail_t0 = int((res["voiceStartSec"] + 2.15 / res["atempo"]) * out_sr)
        tail_t1 = int((res["voiceStartSec"] + 2.30 / res["atempo"]) * out_sr)
        tail_slice = out_s[tail_t0:tail_t1]
        self.assertTrue(tail_slice)
        tail_rms = math.sqrt(sum(s * s for s in tail_slice) / len(tail_slice)) / 32768.0
        self.assertGreater(tail_rms, 0.015)


if __name__ == "__main__":
    unittest.main()
