#!/usr/bin/env python3
"""Offline unit tests for fetch_tiktok_shortdrama_subtitles.py."""

from __future__ import annotations

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import fetch_tiktok_shortdrama_subtitles as mod


class TestFetchTiktokShortDrama(unittest.TestCase):
    def test_parse_tiktok_url_variants(self) -> None:
        r1 = mod.parse_tiktok_url("https://www.tiktok.com/shortdrama/episode/7706238379142173748/3?lang=fr")
        self.assertEqual(r1["kind"], "shortdrama")
        self.assertEqual(r1["drama_id"], "7706238379142173748")
        self.assertEqual(r1["episode_number"], 3)
        self.assertEqual(r1["canonical_url"], "https://www.tiktok.com/shortdrama/episode/7706238379142173748/3")

        r2 = mod.parse_tiktok_url("tiktok.com/shortdrama/7706238379142173748?episode=5")
        self.assertEqual(r2["kind"], "shortdrama")
        self.assertEqual(r2["drama_id"], "7706238379142173748")
        self.assertEqual(r2["episode_number"], 5)

        r3 = mod.parse_tiktok_url("https://www.tiktok.com/@novadrama/video/7706237924316122369")
        self.assertEqual(r3["kind"], "video")
        self.assertEqual(r3["video_id"], "7706237924316122369")

        r4 = mod.parse_tiktok_url("https://example.com/not-tiktok")
        self.assertEqual(r4["kind"], "unknown")

        r5 = mod.parse_tiktok_url("https://www.youtube.com/watch?v=MBNDhlx5hsg&t=12s")
        self.assertEqual(r5["kind"], "youtube")
        self.assertEqual(r5["video_id"], "MBNDhlx5hsg")
        self.assertEqual(r5["canonical_url"], "https://www.youtube.com/watch?v=MBNDhlx5hsg")

        r6 = mod.parse_tiktok_url("https://youtu.be/MBNDhlx5hsg")
        self.assertEqual(r6["kind"], "youtube")
        self.assertEqual(r6["video_id"], "MBNDhlx5hsg")

    def test_youtube_json3_and_cold_open_loop_detector(self) -> None:
        # Build a synthetic story with:
        #   0..18s: flash-forward cold-open lifted from 100..118s
        #   20..120s: true chronological story (replaying the cold-open at 100..118s)
        #   150..270s: full-story compilation loop repeat
        story_cues = [
            (0.5, 5.0, ">> Mr. Richard you actually know this mechanic?"),
            (6.0, 12.0, ">> No way Mr. Richard knows some broke mechanic in coveralls."),
            (13.0, 18.0, ">> Your acting is insane you could be in Hollywood right now."),
            (20.0, 26.0, ">> I am the founder and chairman of Maple Airlines going to New York."),
            (28.0, 35.0, ">> I spent three hours fixing the engine on the tarmac before boarding."),
            (40.0, 48.0, ">> Sir you have the wrong cabin first class is not for mechanics."),
            (50.0, 58.0, ">> My ticket is first class seat one A and I paid for it."),
            (62.0, 72.0, ">> Security come to first class we have a passenger who refuses to move."),
            (76.0, 86.0, ">> Take this hundred dollars and walk to economy right now buddy."),
            (90.0, 96.0, ">> Mr. Richard thank goodness you arrived please handle this intruder."),
            (100.0, 105.0, ">> Mr. Richard you actually know this mechanic?"),
            (106.0, 111.0, ">> No way Mr. Richard knows some broke mechanic in coveralls."),
            (113.0, 118.0, ">> Your acting is insane you could be in Hollywood right now."),
            (122.0, 130.0, ">> Chairman I am stepping off the plane right now please go ahead."),
        ]
        # Repeat the full story starting at +150s to simulate YouTube compilation loop padding
        full_events = []
        for offset in (0.0, 150.0):
            for s, e, t in story_cues:
                full_events.append({
                    "tStartMs": int((s + offset) * 1000),
                    "dDurationMs": int((e - s) * 1000),
                    "segs": [{"utf8": t}],
                })
        raw_json3 = json.dumps({"events": full_events})
        parsed = mod.parse_youtube_json3_cues(raw_json3)
        self.assertEqual(len(parsed), len(story_cues) * 2)
        self.assertTrue(parsed[0][2].startswith("- "))

        trimmed, info = mod.detect_loop_and_cold_open(parsed)
        self.assertEqual(len(trimmed), len(story_cues))
        self.assertGreater(info["loopTrimmedAtSec"], 140.0)
        self.assertTrue(info["detected"])
        self.assertAlmostEqual(info["trueBeginSec"], 20.0, places=1)
        self.assertLessEqual(info["previewEndSec"], info["trueBeginSec"])
        self.assertGreaterEqual(info["replayStartSec"], 99.0)
        self.assertLessEqual(info["replayEndSec"], 120.0)

    def test_youtube_ad_timedtext_filter_and_track_selection(self) -> None:
        # Target video timedtext URL passes; pre-roll ad timedtext URL with different v= is rejected.
        self.assertTrue(
            mod.is_matching_youtube_timedtext_url(
                "https://www.youtube.com/api/timedtext?v=xGfs24mPZY0&lang=en&fmt=json3",
                "xGfs24mPZY0",
            )
        )
        self.assertFalse(
            mod.is_matching_youtube_timedtext_url(
                "https://www.youtube.com/api/timedtext?v=OralBAd1234&lang=fr&fmt=json3",
                "xGfs24mPZY0",
            )
        )
        self.assertFalse(
            mod.is_matching_youtube_timedtext_url(
                "https://www.youtube.com/api/timedtext?lang=fr&fmt=json3",
                "xGfs24mPZY0",
            )
        )
        self.assertFalse(
            mod.is_matching_youtube_timedtext_url(
                "https://www.youtube.com/watch?v=xGfs24mPZY0",
                "xGfs24mPZY0",
            )
        )

        # Direct captionTracks selection prefers requested language & manual captions over ASR
        tracks = [
            {
                "baseUrl": "https://www.youtube.com/api/timedtext?v=xGfs24mPZY0&lang=en&kind=asr",
                "languageCode": "en",
                "kind": "asr",
            },
            {
                "baseUrl": "https://www.youtube.com/api/timedtext?v=xGfs24mPZY0&lang=fr",
                "languageCode": "fr",
                "kind": "",
            },
            {
                "baseUrl": "https://www.youtube.com/api/timedtext?v=xGfs24mPZY0&lang=en",
                "languageCode": "en",
                "kind": "",
            },
        ]
        en_manual = mod.select_best_youtube_caption_track(tracks, "")
        self.assertIsNotNone(en_manual)
        self.assertEqual(en_manual["languageCode"], "en")
        self.assertEqual(en_manual["kind"], "")

        fr_pref = mod.select_best_youtube_caption_track(tracks, "fr")
        self.assertIsNotNone(fr_pref)
        self.assertEqual(fr_pref["languageCode"], "fr")

        normalized = mod.build_youtube_json3_url("https://www.youtube.com/api/timedtext?v=xGfs24mPZY0&fmt=srv3&lang=en")
        self.assertIn("fmt=json3", normalized)
        self.assertNotIn("fmt=srv3", normalized)

        # XML fallback parsing (srv3 & legacy transcript)
        srv3 = '<timedtext><body><p t="1500" d="2500"><s>&gt;&gt; Hello</s><s> there.</s></p></body></timedtext>'
        cues_srv3 = mod.parse_youtube_json3_cues(srv3)
        self.assertEqual(len(cues_srv3), 1)
        self.assertAlmostEqual(cues_srv3[0][0], 1.5, places=2)
        self.assertEqual(cues_srv3[0][2], "- Hello there.")

        legacy_xml = '<transcript><text start="2.0" dur="3.5">First line &amp; test.</text></transcript>'
        cues_legacy = mod.parse_youtube_json3_cues(legacy_xml)
        self.assertEqual(len(cues_legacy), 1)
        self.assertAlmostEqual(cues_legacy[0][0], 2.0, places=2)
        self.assertEqual(cues_legacy[0][2], "First line & test.")

        # pick_best_youtube_timedtext_blob picks richer / preferred language blob
        short_blob = json.dumps({"events": [{"tStartMs": 0, "dDurationMs": 2000, "segs": [{"utf8": "Hi"}]}]})
        rich_blob = json.dumps(
            {
                "events": [
                    {"tStartMs": i * 3000, "dDurationMs": 2500, "segs": [{"utf8": f"Line {i}"}]}
                    for i in range(10)
                ]
            }
        )
        best_cues, best_lang = mod.pick_best_youtube_timedtext_blob(
            [
                ("fr", "https://www.youtube.com/api/timedtext?v=xGfs24mPZY0&lang=fr&kind=asr", short_blob),
                ("en", "https://www.youtube.com/api/timedtext?v=xGfs24mPZY0&lang=en", rich_blob),
            ],
            "",
        )
        self.assertEqual(best_lang, "en")
        self.assertEqual(len(best_cues), 10)

        # YouTube transcript panel DOM segment parser
        self.assertAlmostEqual(mod.parse_youtube_timestamp_sec("0:00"), 0.0, places=2)
        self.assertAlmostEqual(mod.parse_youtube_timestamp_sec("42:35"), 2555.0, places=2)
        self.assertAlmostEqual(mod.parse_youtube_timestamp_sec("1:02:05"), 3725.0, places=2)
        self.assertIsNone(mod.parse_youtube_timestamp_sec("not-a-time"))

        tr_cues = mod.parse_youtube_transcript_segments(
            [
                {"timestamp": "0:00", "text": "I have never been good at pretending."},
                {"timestamp": "0:10", "text": ">> Elena, hold this for me."},
                {"timestamp": "0:19", "text": "[Music]"},
                {"timestamp": "0:24", "text": "No one asked me again."},
            ],
            video_duration_sec=30.0,
        )
        self.assertEqual(len(tr_cues), 3)
        self.assertAlmostEqual(tr_cues[0][0], 0.0, places=2)
        self.assertAlmostEqual(tr_cues[0][1], 10.0, places=2)
        self.assertEqual(tr_cues[1][2], "- Elena, hold this for me.")
        self.assertAlmostEqual(tr_cues[2][0], 24.0, places=2)
        self.assertAlmostEqual(tr_cues[2][1], 30.0, places=2)

    def test_parse_vtt_cues_and_dedup(self) -> None:
        vtt = """WEBVTT

NOTE ignored comment

00:00:01.420 --> 00:00:04.440 align:start
<i>I'm Jack</i>, the founder of Maple Airlines.

00:00:01.430 --> 00:00:04.500
I'm Jack, the founder of Maple Airlines.

00:10.500 --> 00:12.000
Sir, wrong cabin &amp; seat.
"""
        cues = mod.parse_vtt_cues(vtt)
        self.assertEqual(len(cues), 2)
        self.assertAlmostEqual(cues[0][0], 1.42, places=2)
        self.assertAlmostEqual(cues[0][1], 4.50, places=2)
        self.assertEqual(cues[0][2], "I'm Jack, the founder of Maple Airlines.")
        self.assertAlmostEqual(cues[1][0], 10.5, places=2)
        self.assertEqual(cues[1][2], "Sir, wrong cabin & seat.")

    def test_select_caption_track_preference(self) -> None:
        video_obj = {
            "claInfo": {
                "captionInfos": [
                    {
                        "captionFormat": "webvtt",
                        "language": "fra-FR",
                        "languageCode": "fr",
                        "isOriginalCaption": False,
                        "url": "https://cdn.example/fr.vtt",
                    },
                    {
                        "captionFormat": "webvtt",
                        "language": "eng-US",
                        "languageCode": "en",
                        "isOriginalCaption": True,
                        "url": "https://cdn.example/en.vtt",
                        "urlList": ["https://cdn.example/en.vtt", "https://backup.example/en.vtt"],
                    },
                ]
            }
        }
        auto_track = mod.select_caption_track(video_obj, "")
        self.assertIsNotNone(auto_track)
        self.assertEqual(auto_track["language"], "eng-US")
        self.assertEqual(len(auto_track["urls"]), 2)

        fr_track = mod.select_caption_track(video_obj, "fr")
        self.assertIsNotNone(fr_track)
        self.assertEqual(fr_track["language"], "fra-FR")

    def test_stitch_episodes_to_srt_offsets(self) -> None:
        episodes = [
            {
                "episodeNumber": 2,
                "videoId": "v2",
                "durationSec": 62.0,
                "language": "eng-US",
                "isPreview": True,
                "source": "api_item_list",
                "cues": [(0.5, 2.5, "May I see your pass?")],
            },
            {
                "episodeNumber": 1,
                "videoId": "v1",
                "durationSec": 51.0,
                "language": "eng-US",
                "isPreview": True,
                "source": "api_item_list",
                "cues": [(1.0, 4.0, "I'm the chairman."), (45.0, 49.0, "That's what I paid for.")],
            },
        ]
        srt, total_dur, summaries = mod.stitch_episodes_to_srt(episodes)
        self.assertEqual(len(summaries), 2)
        self.assertEqual(summaries[0]["episodeNumber"], 1)
        self.assertAlmostEqual(summaries[0]["offsetSec"], 0.0, places=2)
        self.assertEqual(summaries[1]["episodeNumber"], 2)
        self.assertAlmostEqual(summaries[1]["offsetSec"], 51.0, places=2)
        self.assertAlmostEqual(total_dur, 113.0, places=2)
        self.assertIn("00:00:51,500 --> 00:00:53,500", srt)
        self.assertIn("May I see your pass?", srt)

    def test_fixture_cli_end_to_end(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            detail = {
                "dramaInfo": {
                    "dramaID": "7706238379142173748",
                    "dramaName": "The Overalls Chairman",
                    "description": "Hidden identity airplane drama.",
                    "numVideos": 35,
                    "themes": [{"tagVal": "Mistaken Identities"}],
                    "author": {"user": {"uniqueId": "studio_test"}},
                }
            }
            item_list = {
                "totalEpisodeCount": 35,
                "itemList": [
                    {
                        "id": "ep1_id",
                        "dramaInfo": {"DramaVideoData": {"EpisodeNumber": 1, "IsPreview": True}},
                        "video": {
                            "duration": 50,
                            "playAddr": "https://cdn/ep1.mp4",
                            "claInfo": {
                                "captionInfos": [
                                    {
                                        "captionFormat": "webvtt",
                                        "language": "eng-US",
                                        "languageCode": "en",
                                        "isOriginalCaption": True,
                                        "url": "https://cdn/ep1.vtt",
                                    }
                                ]
                            },
                        },
                    },
                    {
                        "id": "ep2_id",
                        "dramaInfo": {"DramaVideoData": {"EpisodeNumber": 2, "IsPreview": False}},
                        "video": {
                            "duration": 60,
                            "playAddr": "https://cdn/ep2.mp4",
                            "claInfo": {
                                "captionInfos": [
                                    {
                                        "captionFormat": "webvtt",
                                        "language": "eng-US",
                                        "languageCode": "en",
                                        "isOriginalCaption": True,
                                        "url": "https://cdn/ep2.vtt",
                                    }
                                ]
                            },
                        },
                    },
                ],
            }
            f_detail = root / "detail.json"
            f_list = root / "list.json"
            f_req = root / "req.json"
            f_srt = root / "out.srt"
            f_detail.write_text(json.dumps(detail), encoding="utf-8")
            f_list.write_text(json.dumps(item_list), encoding="utf-8")
            f_req.write_text(
                json.dumps(
                    {
                        "url": "https://www.tiktok.com/shortdrama/episode/7706238379142173748/1",
                        "startEpisode": 1,
                        "maxEpisodes": 2,
                        "outputSrtPath": str(f_srt),
                        "fixtureJsonPaths": [str(f_detail), str(f_list)],
                        "fixtureVttByEpisode": {
                            "1": "WEBVTT\n\n00:00:01.000 --> 00:00:04.000\nFirst class seat 1A.\n",
                            "2": "WEBVTT\n\n00:00:02.000 --> 00:00:05.000\nEconomy is in the back.\n",
                        },
                    }
                ),
                encoding="utf-8",
            )
            script = Path(__file__).resolve().parent / "fetch_tiktok_shortdrama_subtitles.py"
            proc = subprocess.run([sys.executable, str(script), str(f_req)], capture_output=True, text=True, check=True)
            payload = json.loads(proc.stdout.strip().splitlines()[-1])
            self.assertTrue(payload["ok"])
            self.assertEqual(payload["seriesTitle"], "The Overalls Chairman")
            self.assertEqual(payload["totalEpisodeCount"], 35)
            self.assertEqual(len(payload["fetchedEpisodes"]), 2)
            self.assertAlmostEqual(payload["totalDurationSec"], 110.0, places=2)
            self.assertTrue(f_srt.exists())
            self.assertIn("00:00:52,000 --> 00:00:55,000", f_srt.read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
