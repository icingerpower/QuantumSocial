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


if __name__ == "__main__":
    unittest.main()
