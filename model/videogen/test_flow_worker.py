#!/usr/bin/env python3
"""Unit tests for generate_video_flow.py helper logic."""
import os
import tempfile
import unittest

import generate_video_flow as flow


class FlowWorkerHelpersTest(unittest.TestCase):
    def test_aspect_ratio_detection(self):
        self.assertEqual(flow._detect_aspect_ratio("A sleek shot", {"videoFormatLabel": "vertical (9:16)"}), "9:16")
        self.assertEqual(flow._detect_aspect_ratio("A sleek shot", {"videoFormatLabel": "horizontal (16:9)"}), "16:9")
        self.assertEqual(flow._detect_aspect_ratio("Widescreen 16:9 cinema shot", {}), "16:9")
        self.assertEqual(flow._detect_aspect_ratio("TikTok portrait clip", {}), "9:16")

    def test_desired_generation_mode(self):
        self.assertEqual(flow._desired_generation_mode([]), "text_to_video")
        with tempfile.TemporaryDirectory() as tmp:
            raw_prod = os.path.join(tmp, "leopard_heel.jpg")
            composed = os.path.join(tmp, "generation_source.png")
            img2 = os.path.join(tmp, "b.png")
            for p in (raw_prod, composed, img2):
                with open(p, "wb") as f:
                    f.write(b"png")
            # Auto: raw product -> Ingredients (no white cutout on Frame 0), composed -> Frames
            self.assertEqual(flow._desired_generation_mode([raw_prod], {"imageInputMode": "auto"}), "ingredients_to_video")
            self.assertEqual(flow._desired_generation_mode([composed], {"imageInputMode": "auto"}), "frames_to_video")
            self.assertEqual(flow._desired_generation_mode([composed, img2], {"imageInputMode": "auto"}), "frames_to_video")
            self.assertEqual(flow._desired_generation_mode([raw_prod, img2], {"imageInputMode": "auto"}), "ingredients_to_video")
            # Explicit overrides
            self.assertEqual(flow._desired_generation_mode([composed], {"imageInputMode": "ingredients"}), "ingredients_to_video")
            self.assertEqual(flow._desired_generation_mode([raw_prod], {"imageInputMode": "frames"}), "frames_to_video")
            self.assertEqual(flow._desired_generation_mode([raw_prod, img2], {"imageInputMode": "start_end_frames"}), "start_end_frames")

    def test_duration_and_timeline_helpers(self):
        self.assertEqual(flow._omni_slider_value_for_duration(3), 0)
        self.assertEqual(flow._omni_slider_value_for_duration(8), 5)
        self.assertEqual(flow._omni_slider_value_for_duration(15), 12)
        self.assertEqual(flow._omni_slider_value_for_duration(20), 12)
        self.assertEqual(flow._veo_lite_duration_label(4), "4 s")
        self.assertEqual(flow._veo_lite_duration_label(6), "6 s")
        self.assertEqual(flow._veo_lite_duration_label(12), "8 s")
        self.assertAlmostEqual(flow._parse_total_duration_seconds("Durée totale :\n00:08:00"), 8.0)
        self.assertAlmostEqual(flow._parse_total_duration_seconds("Total duration: 00:14:50"), 14.5)
        self.assertIsNone(flow._parse_total_duration_seconds("no duration here"))

    def test_clean_prompt_for_flow(self):
        self.assertEqual(
            flow._clean_prompt_for_flow("Generate a video: Smooth close-up pan."),
            "Smooth close-up pan.",
        )
        self.assertEqual(
            flow._clean_prompt_for_flow("Create video - Golden hour runway walk."),
            "Golden hour runway walk.",
        )
        self.assertEqual(
            flow._clean_prompt_for_flow("Already clean prompt"),
            "Already clean prompt",
        )

    def test_quota_detection(self):
        self.assertIsNotNone(flow._quota_in("You've reached your usage limit. Try again tomorrow."))
        self.assertIsNotNone(flow._quota_in("Balance: 0 credits remaining"))
        self.assertIsNotNone(flow._quota_in("Solde : 0 crédits restants"))
        self.assertIsNotNone(flow._quota_in("Not enough credits to generate this clip"))
        # Cost badges like "0 crédits" on free models must NOT trigger quota exhaustion!
        self.assertIsNone(flow._quota_in("Cost: 0 crédits"))
        self.assertIsNone(flow._quota_in("Balance: 50 credits remaining"))
        self.assertIsNone(flow._quota_in("Balance: 1000 AI credits"))

    def test_capacity_rejection_and_progress(self):
        self.assertIsNotNone(flow._capacity_in("Servers are experiencing unusually high traffic"))
        self.assertIsNotNone(flow._rejection_in("This prompt violates our safety policy."))
        self.assertIsNotNone(flow._rejection_in("Cette génération pourrait enfreindre nos règles. Veuillez essayer avec un autre prompt."))
        self.assertTrue(flow._has_progress_indicator("Generating your clip 42%"))
        self.assertTrue(flow._has_progress_indicator("33\xa0%"))
        self.assertFalse(flow._has_progress_indicator("Ready to start a new project"))
        self.assertEqual(flow._normalize_flow_url("https://labs.google/fx/tools/flow"), "https://flow.google.com/")

    def test_valid_video_bytes(self):
        mp4 = b"\x00\x00\x00\x18ftypmp42" + b"\x00" * 2048
        webm = b"\x1aE\xdf\xa3" + b"\x00" * 2048
        junk = b"<html>not a video</html>" * 100
        self.assertTrue(flow._is_valid_video_bytes(mp4))
        self.assertTrue(flow._is_valid_video_bytes(webm))
        self.assertFalse(flow._is_valid_video_bytes(junk))
        self.assertFalse(flow._is_valid_video_bytes(b"short"))

    def test_credits_cost_parsing(self):
        self.assertEqual(flow._parse_generation_credits_cost("La génération utilisera 12\u00a0crédits"), 12)
        self.assertEqual(flow._parse_generation_credits_cost("La génération utilisera 0 crédits"), 0)
        self.assertEqual(flow._parse_generation_credits_cost("This generation will use 5 credits"), 5)
        self.assertIsNone(flow._parse_generation_credits_cost("No credit line here"))
        # Veo 3.1 Ingredients requires 8s duration, while Frames supports 4s/6s/8s
        self.assertEqual(flow._effective_veo_lite_duration("ingredients_to_video", 4, True), 8)
        self.assertEqual(flow._effective_veo_lite_duration("ingredients_to_video", 6, True), 8)
        self.assertEqual(flow._effective_veo_lite_duration("frames_to_video", 4, True), 4)
        self.assertEqual(flow._effective_veo_lite_duration("start_end_frames", 6, True), 6)


if __name__ == "__main__":
    unittest.main()
