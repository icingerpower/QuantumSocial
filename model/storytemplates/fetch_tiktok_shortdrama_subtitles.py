#!/usr/bin/env python3
"""Fetches timed WebVTT subtitles and series metadata from a TikTok Short Drama
(or single TikTok video) URL via a dedicated persistent Chrome session.

Usage:
    fetch_tiktok_shortdrama_subtitles.py <request-json-file>
    fetch_tiktok_shortdrama_subtitles.py --url <tiktok-url> [--start-episode 1]
        [--max-episodes 5] [--language en] [--output-srt out.srt]
        [--profile-dir /path] [--login-only]

Request JSON keys:
    url:                TikTok Short Drama or video URL (required unless loginOnly=true)
    startEpisode:       int >= 1 (default: parsed from URL, else 1)
    maxEpisodes:        int >= 0 (default: 5; 0 = all accessible episodes)
    preferredLanguage:  str (default: "" -> original caption, else matching prefix e.g. "en", "fr")
    outputSrtPath:      optional path to write stitched .srt file
    profileDir:         dedicated Chrome profile dir (default: ~/.cache/quantumsocial/story-template-tiktok)
    loginOnly:          bool (default: false; opens Chrome so user can sign in / switch account)
    adWaitMaxSec:       int (default: 65; max seconds to wait for native ad countdown/Skip button)
    fixtureJsonPaths:   optional list of local API JSON paths for offline deterministic tests

Human-in-the-loop guarantees:
    - Uses an isolated persistent Chrome profile separate from publishing profiles.
    - Never bypasses login, CAPTCHAs, DRM, or paid/coin paywalls.
    - Pauses passively with NO timeout whenever login or verification is required.
    - Handles native interstitial ads cleanly by waiting for TikTok's own Skip/Close
      control to become clickable (or pausing for human interaction if needed), and
      stops cleanly at paid/locked episodes.

Stdout contract (single JSON line on exit; diagnostics go to stderr):
    {
      "ok": bool,
      "url": str,
      "kind": "shortdrama" | "video" | "login",
      "dramaId": str,
      "seriesTitle": str,
      "seriesDescription": str,
      "seriesThemes": [str],
      "authorHandle": str,
      "totalEpisodeCount": int,
      "fetchedEpisodes": [
        {
          "episodeNumber": int,
          "videoId": str,
          "durationSec": float,
          "offsetSec": float,
          "language": str,
          "cueCount": int,
          "isPreview": bool,
          "source": str
        }
      ],
      "skippedEpisodes": [int],
      "stoppedReason": str,
      "adsEncountered": int,
      "totalDurationSec": float,
      "srtPath": str,
      "srtContent": str,
      "profileDir": str,
      "logFile": str,
      "error": str | null
    }
"""

from __future__ import annotations

import argparse
import datetime
import html
import json
import os
import re
import sys
import time
import urllib.parse
import xml.etree.ElementTree as ET
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Tuple

CACHE_ROOT = os.path.expanduser("~/.cache/quantumsocial")
DEFAULT_PROFILE_DIR = os.path.join(CACHE_ROOT, "story-template-tiktok")
LOG_DIR = os.environ.get("QS_STORY_TEMPLATE_LOG_DIR") or os.path.join(CACHE_ROOT, "story_template_logs")

SHORTDRAMA_EP_RE = re.compile(r"/shortdrama/episode/(\d+)(?:/(\d+))?", re.IGNORECASE)
SHORTDRAMA_ID_RE = re.compile(r"/shortdrama/(?:series/|drama/)?(\d+)", re.IGNORECASE)
STANDARD_VIDEO_RE = re.compile(r"/@[^/]+/video/(\d+)", re.IGNORECASE)
GENERIC_VIDEO_RE = re.compile(r"/video/(\d+)", re.IGNORECASE)
YOUTUBE_ID_RE = re.compile(r"(?:v=|/shorts/|youtu\.be/|/embed/)([A-Za-z0-9_-]{11})")
RANGE_TAB_RE = re.compile(r"^(\d+)\s*[-–—]\s*(\d+)$")
VTT_TIME_RE = re.compile(
    r"^\s*(?:(\d{1,2}):)?(\d{2}):(\d{2})[.,](\d{1,3})\s*-->\s*(?:(\d{1,2}):)?(\d{2}):(\d{2})[.,](\d{1,3})"
)
VTT_TAG_RE = re.compile(r"<[^>]+>")


class Logger:
    def __init__(self, tag: str = "tiktok_drama") -> None:
        os.makedirs(LOG_DIR, exist_ok=True)
        stamp = datetime.datetime.now().strftime("%Y%m%d_%H%M%S")
        safe = re.sub(r"[^A-Za-z0-9_-]", "", tag or "tiktok_drama")
        self.base_path = os.path.join(LOG_DIR, f"{safe}_{stamp}")
        self.log_file = self.base_path + ".log"

    def emit(self, stage: str, message: str) -> None:
        ts = datetime.datetime.now().strftime("%H:%M:%S")
        line = f"[{ts}] [{stage}] {message}"
        try:
            sys.stderr.write(line + "\n")
            sys.stderr.flush()
        except Exception:
            pass
        try:
            with open(self.log_file, "a", encoding="utf-8") as fh:
                fh.write(line + "\n")
        except OSError:
            pass


def parse_tiktok_url(raw_url: str) -> Dict[str, Any]:
    text = (raw_url or "").strip()
    if not text:
        return {
            "kind": "unknown",
            "drama_id": "",
            "episode_number": 1,
            "video_id": "",
            "canonical_url": "",
        }
    if not re.match(r"^https?://", text, re.IGNORECASE):
        text = "https://" + text
    parsed = urllib.parse.urlparse(text)
    host = (parsed.netloc or "").lower()
    path = parsed.path or ""
    query = urllib.parse.parse_qs(parsed.query)

    if "youtube.com" in host or "youtu.be" in host:
        m_yt = YOUTUBE_ID_RE.search(text)
        if m_yt:
            vid_id = m_yt.group(1)
            return {
                "kind": "youtube",
                "drama_id": "",
                "episode_number": 1,
                "video_id": vid_id,
                "canonical_url": f"https://www.youtube.com/watch?v={vid_id}",
            }

    m_ep = SHORTDRAMA_EP_RE.search(path)
    if m_ep:
        drama_id = m_ep.group(1)
        ep_num = int(m_ep.group(2)) if m_ep.group(2) else 1
        ep_num = max(1, ep_num)
        return {
            "kind": "shortdrama",
            "drama_id": drama_id,
            "episode_number": ep_num,
            "video_id": "",
            "canonical_url": f"https://www.tiktok.com/shortdrama/episode/{drama_id}/{ep_num}",
        }

    m_drama = SHORTDRAMA_ID_RE.search(path)
    if m_drama:
        drama_id = m_drama.group(1)
        ep_q = query.get("episode") or query.get("ep") or []
        ep_num = int(ep_q[0]) if ep_q and ep_q[0].isdigit() else 1
        return {
            "kind": "shortdrama",
            "drama_id": drama_id,
            "episode_number": max(1, ep_num),
            "video_id": "",
            "canonical_url": f"https://www.tiktok.com/shortdrama/episode/{drama_id}/{max(1, ep_num)}",
        }

    m_vid = STANDARD_VIDEO_RE.search(path) or GENERIC_VIDEO_RE.search(path)
    if m_vid:
        return {
            "kind": "video",
            "drama_id": "",
            "episode_number": 1,
            "video_id": m_vid.group(1),
            "canonical_url": text,
        }

    return {
        "kind": "unknown",
        "drama_id": "",
        "episode_number": 1,
        "video_id": "",
        "canonical_url": text,
    }


def _hms_to_sec(h: Optional[str], m: str, s: str, ms: str) -> float:
    hours = int(h) if h else 0
    mins = int(m)
    secs = int(s)
    ms_padded = (ms + "000")[:3]
    return hours * 3600.0 + mins * 60.0 + secs + int(ms_padded) / 1000.0


def format_srt_timestamp(sec: float) -> str:
    clamped = max(0.0, float(sec))
    total_ms = int(round(clamped * 1000.0))
    hours = total_ms // 3_600_000
    rem = total_ms % 3_600_000
    mins = rem // 60_000
    rem %= 60_000
    secs = rem // 1_000
    ms = rem % 1_000
    return f"{hours:02d}:{mins:02d}:{secs:02d},{ms:03d}"


def parse_vtt_cues(raw_text: str) -> List[Tuple[float, float, str]]:
    """Parses WebVTT or SRT text into sorted, deduplicated (startSec, endSec, text) cues."""
    if not raw_text:
        return []
    text = raw_text.lstrip("\ufeff").replace("\r\n", "\n").replace("\r", "\n")
    blocks = re.split(r"\n{2,}", text)
    cues: List[Tuple[float, float, str]] = []
    for block in blocks:
        lines = [ln.strip() for ln in block.split("\n") if ln.strip()]
        if not lines:
            continue
        head_upper = lines[0].upper()
        if head_upper.startswith("WEBVTT") or head_upper.startswith("NOTE") or head_upper.startswith("STYLE") or head_upper.startswith("REGION"):
            continue
        time_idx = -1
        m_time = None
        for idx, ln in enumerate(lines[:2]):
            m = VTT_TIME_RE.match(ln)
            if m:
                time_idx = idx
                m_time = m
                break
        if m_time is None:
            continue
        start_sec = _hms_to_sec(m_time.group(1), m_time.group(2), m_time.group(3), m_time.group(4))
        end_sec = _hms_to_sec(m_time.group(5), m_time.group(6), m_time.group(7), m_time.group(8))
        if end_sec <= start_sec:
            end_sec = start_sec + 0.5
        body_lines = []
        for ln in lines[time_idx + 1:]:
            cleaned = html.unescape(VTT_TAG_RE.sub("", ln)).strip()
            if cleaned:
                body_lines.append(cleaned)
        cue_text = "\n".join(body_lines).strip()
        if not cue_text:
            continue
        # Deduplicate exact duplicate adjacent cues
        if cues and abs(cues[-1][0] - start_sec) < 0.05 and cues[-1][2] == cue_text:
            if end_sec > cues[-1][1]:
                cues[-1] = (cues[-1][0], end_sec, cue_text)
            continue
        cues.append((start_sec, end_sec, cue_text))

    cues.sort(key=lambda c: (c[0], c[1]))
    return cues


def is_matching_youtube_timedtext_url(url: str, expected_video_id: str) -> bool:
    """Returns True only if `url` is a YouTube timedtext endpoint for `expected_video_id`.

    Pre-roll and mid-roll YouTube ads fire `/api/timedtext?v=<AD_VIDEO_ID>...` with a
    different `v=` parameter than the target video; this filter strictly rejects them.
    """
    vid = (expected_video_id or "").strip()
    if not vid or not url:
        return False
    try:
        parsed = urllib.parse.urlparse(url)
    except Exception:
        return False
    if "timedtext" not in (parsed.path or "").lower():
        return False
    qs = urllib.parse.parse_qs(parsed.query)
    return vid in qs.get("v", [])


def build_youtube_json3_url(base_url: str) -> str:
    """Returns a YouTube timedtext `baseUrl` normalized with `fmt=json3`."""
    if not base_url:
        return ""
    parts = urllib.parse.urlsplit(base_url)
    pairs = [
        (k, v)
        for k, v in urllib.parse.parse_qsl(parts.query, keep_blank_values=True)
        if k.lower() != "fmt"
    ]
    pairs.append(("fmt", "json3"))
    return urllib.parse.urlunsplit((parts.scheme, parts.netloc, parts.path, urllib.parse.urlencode(pairs), parts.fragment))


def select_best_youtube_caption_track(
    tracks: Sequence[Dict[str, Any]],
    pref_lang: str = "",
) -> Optional[Dict[str, Any]]:
    """Selects the best caption track from `ytInitialPlayerResponse` captionTracks."""
    pref = (pref_lang or "").strip().lower()
    pref_base = pref.split("-")[0] if pref else ""
    best: Optional[Dict[str, Any]] = None
    best_score = -10_000
    for tr in tracks or []:
        if not isinstance(tr, dict):
            continue
        base_url = str(tr.get("baseUrl") or "").strip()
        if not base_url:
            continue
        lc = str(tr.get("languageCode") or "").strip().lower()
        lc_base = lc.split("-")[0] if lc else ""
        kind = str(tr.get("kind") or "").strip().lower()
        score = 0
        if pref:
            if lc == pref:
                score += 100
            elif lc_base and lc_base == pref_base:
                score += 80
        else:
            if lc == "en" or lc_base == "en":
                score += 40
        if kind != "asr":
            score += 25
        if "tlang=" not in base_url.lower():
            score += 10
        if score > best_score:
            best_score = score
            best = tr
    return best


def _parse_youtube_xml_cues(raw_text: str) -> List[Tuple[float, float, str]]:
    """Parses YouTube timedtext XML (srv3 `<p t= d=>` or legacy `<text start= dur=>`)."""
    try:
        root = ET.fromstring(raw_text)
    except Exception:
        return []
    cues: List[Tuple[float, float, str]] = []
    p_nodes = root.findall(".//p")
    if p_nodes:
        for node in p_nodes:
            t_attr = node.attrib.get("t")
            if t_attr is None:
                continue
            try:
                t_start = float(t_attr) / 1000.0
                d_sec = float(node.attrib.get("d") or 2000.0) / 1000.0
            except ValueError:
                continue
            txt = "".join(node.itertext()).replace("\n", " ")
            txt = html.unescape(re.sub(r"\s+", " ", txt)).strip()
            if txt.startswith(">>"):
                txt = "- " + txt.lstrip(">").strip()
            if not txt or txt.lower() in ("[music]", "[applause]"):
                continue
            t_end = max(t_start + 0.2, t_start + d_sec)
            if cues and abs(cues[-1][0] - t_start) < 0.05 and cues[-1][2] == txt:
                continue
            cues.append((t_start, t_end, txt))
    else:
        for node in root.findall(".//text"):
            s_attr = node.attrib.get("start")
            if s_attr is None:
                continue
            try:
                t_start = float(s_attr)
                d_sec = float(node.attrib.get("dur") or 2.0)
            except ValueError:
                continue
            txt = "".join(node.itertext()).replace("\n", " ")
            txt = html.unescape(re.sub(r"\s+", " ", txt)).strip()
            if txt.startswith(">>"):
                txt = "- " + txt.lstrip(">").strip()
            if not txt or txt.lower() in ("[music]", "[applause]"):
                continue
            t_end = max(t_start + 0.2, t_start + d_sec)
            if cues and abs(cues[-1][0] - t_start) < 0.05 and cues[-1][2] == txt:
                continue
            cues.append((t_start, t_end, txt))
    cues.sort(key=lambda c: (c[0], c[1]))
    return cues


def parse_youtube_json3_cues(raw_text: str) -> List[Tuple[float, float, str]]:
    """Parses YouTube timedtext JSON3, XML (srv3/transcript), or WebVTT into sorted cues."""
    if not raw_text:
        return []
    try:
        data = json.loads(raw_text)
    except Exception:
        if raw_text.lstrip().startswith("<"):
            xml_cues = _parse_youtube_xml_cues(raw_text)
            if xml_cues:
                return xml_cues
        return parse_vtt_cues(raw_text)
    cues: List[Tuple[float, float, str]] = []
    for ev in data.get("events") or []:
        segs = ev.get("segs") or []
        txt = "".join(str(s.get("utf8") or "") for s in segs).replace("\n", " ")
        txt = html.unescape(re.sub(r"\s+", " ", txt)).strip()
        # Strip YouTube auto-caption speaker chevrons ">> " cleanly into standard "- " turn marker
        if txt.startswith(">>"):
            txt = "- " + txt.lstrip(">").strip()
        if not txt or txt.lower() in ("[music]", "[applause]"):
            continue
        t_start = float(ev.get("tStartMs") or 0) / 1000.0
        d_ms = float(ev.get("dDurationMs") or 2000) / 1000.0
        t_end = max(t_start + 0.2, t_start + d_ms)
        if cues and abs(cues[-1][0] - t_start) < 0.05 and cues[-1][2] == txt:
            continue
        cues.append((t_start, t_end, txt))
    cues.sort(key=lambda c: (c[0], c[1]))
    return cues


def parse_youtube_timestamp_sec(ts_text: str) -> Optional[float]:
    """Parses a YouTube transcript timestamp like '0:00', '12:34', or '1:02:05' into seconds."""
    cleaned = re.sub(r"[^\d:]", "", (ts_text or "").strip())
    if not cleaned:
        return None
    parts = [p for p in cleaned.split(":") if p != ""]
    if len(parts) not in (2, 3):
        return None
    try:
        nums = [int(p) for p in parts]
    except ValueError:
        return None
    if len(nums) == 2:
        return float(nums[0] * 60 + nums[1])
    return float(nums[0] * 3600 + nums[1] * 60 + nums[2])


def parse_youtube_transcript_segments(
    segments: Sequence[Dict[str, Any]],
    video_duration_sec: float = 0.0,
) -> List[Tuple[float, float, str]]:
    """Converts YouTube 'Show transcript' panel `{timestamp, text}` items into timed cues."""
    parsed: List[Tuple[float, str]] = []
    for seg in segments or []:
        if not isinstance(seg, dict):
            continue
        t_sec = parse_youtube_timestamp_sec(str(seg.get("timestamp") or ""))
        if t_sec is None:
            continue
        txt = html.unescape(re.sub(r"\s+", " ", str(seg.get("text") or ""))).strip()
        if txt.startswith(">>"):
            txt = "- " + txt.lstrip(">").strip()
        if not txt or txt.lower() in ("[music]", "[applause]"):
            continue
        if parsed and abs(parsed[-1][0] - t_sec) < 0.05 and parsed[-1][1] == txt:
            continue
        parsed.append((t_sec, txt))
    parsed.sort(key=lambda item: item[0])
    cues: List[Tuple[float, float, str]] = []
    for idx, (t_start, txt) in enumerate(parsed):
        if idx + 1 < len(parsed):
            nxt = parsed[idx + 1][0]
            t_end = max(t_start + 0.5, min(nxt, t_start + 15.0)) if nxt > t_start else t_start + 4.0
        else:
            if video_duration_sec > t_start + 0.5:
                t_end = min(float(video_duration_sec), t_start + 10.0)
            else:
                t_end = t_start + 4.0
        cues.append((t_start, t_end, txt))
    return cues


def pick_best_youtube_timedtext_blob(
    blobs: Sequence[Tuple[str, str, str]],
    pref_lang: str = "",
) -> Tuple[List[Tuple[float, float, str]], str]:
    """Picks the highest-quality parsed cue list from captured `(lang, url, raw_text)` blobs."""
    pref = (pref_lang or "").strip().lower()
    pref_base = pref.split("-")[0] if pref else ""
    best_cues: List[Tuple[float, float, str]] = []
    best_lang = pref_lang or "en"
    best_score = -10_000.0
    for lang, url, txt in blobs:
        cues = parse_youtube_json3_cues(txt)
        if not cues:
            continue
        lc = (lang or "").strip().lower()
        lc_base = lc.split("-")[0] if lc else ""
        url_l = (url or "").lower()
        score = 0.0
        if pref:
            if lc == pref:
                score += 100.0
            elif lc_base and lc_base == pref_base:
                score += 80.0
        elif lc == "en" or lc_base == "en":
            score += 40.0
        if "kind=asr" not in url_l:
            score += 20.0
        if "tlang=" not in url_l:
            score += 10.0
        # Break ties / reward fuller transcripts
        score += min(len(cues), 500) * 0.05
        if score > best_score:
            best_score = score
            best_cues = cues
            best_lang = lang or best_lang
    return best_cues, best_lang


def detect_loop_and_cold_open(
    cues: Sequence[Tuple[float, float, str]],
) -> Tuple[List[Tuple[float, float, str]], Dict[str, Any]]:
    """Detects full-video compilation loops (trimming to 1 unique story) and
    flash-forward cold-open previews (returning trueBeginSec + replay range)."""
    info: Dict[str, Any] = {
        "detected": False,
        "previewStartSec": 0.0,
        "previewEndSec": 0.0,
        "trueBeginSec": 0.0,
        "replayStartSec": 0.0,
        "replayEndSec": 0.0,
        "loopTrimmedAtSec": 0.0,
        "matchedPhraseCount": 0,
    }
    if len(cues) < 8:
        return list(cues), info

    stream: List[Tuple[float, float, int, str]] = []
    for ci, (s, e, t) in enumerate(cues):
        clean = re.sub(r"\[[^\]]+\]", " ", t).lower()
        for w in re.findall(r"[a-z0-9']+", clean):
            stream.append((s, e, ci, w))
    k = 4
    if len(stream) < k * 6:
        return list(cues), info

    shingles: Dict[Tuple[str, ...], List[int]] = {}
    for i in range(len(stream) - k + 1):
        key = tuple(stream[i + d][3] for d in range(k))
        shingles.setdefault(key, []).append(i)

    full_dur = cues[-1][1]
    unique_end = full_dur
    if full_dur >= 240.0:
        offset_votes: Dict[int, int] = {}
        for i in range(len(stream) - k + 1):
            t0 = stream[i][0]
            if t0 > 120.0:
                break
            key = tuple(stream[i + d][3] for d in range(k))
            for j in shingles.get(key, []):
                delta = stream[j][0] - t0
                if delta < 120.0:
                    continue
                b = int(round(delta / 5.0)) * 5
                offset_votes[b] = offset_votes.get(b, 0) + 1
        best_bucket = 0
        for b in sorted(offset_votes.keys()):
            if offset_votes[b] < 25:
                continue
            early_hits = 0
            mid_hits = 0
            for i in range(len(stream) - k + 1):
                t0 = stream[i][0]
                if t0 > 110.0:
                    break
                key = tuple(stream[i + d][3] for d in range(k))
                for j in shingles.get(key, []):
                    if abs((stream[j][0] - t0) - b) <= 8.0:
                        if t0 < 35.0:
                            early_hits += 1
                        elif t0 >= 45.0:
                            mid_hits += 1
                        break
            if early_hits >= 4 and mid_hits >= 8:
                best_bucket = b
                break
        if best_bucket > 0:
            unique_end = float(best_bucket)
            info["loopTrimmedAtSec"] = round(unique_end, 2)

    trimmed = [c for c in cues if c[0] < unique_end - 0.5] if unique_end < full_dur else list(cues)
    opening_cap = min(90.0, unique_end * 0.30)
    hits: List[Tuple[float, float, int, float, float]] = []
    for i in range(len(stream) - k + 1):
        t0 = stream[i][0]
        if t0 > opening_cap:
            break
        key = tuple(stream[i + d][3] for d in range(k))
        for j in shingles.get(key, []):
            lt = stream[j][0]
            if lt >= unique_end - 2.0 or (lt - t0) < max(20.0, opening_cap * 0.5):
                continue
            hits.append((t0, stream[i + k - 1][1], stream[i + k - 1][2], lt, stream[j + k - 1][1]))
            break

    if len(hits) >= 3:
        hits.sort(key=lambda x: x[3])
        best_s, best_e, cur_s = 0, 0, 0
        for idx in range(1, len(hits) + 1):
            if idx == len(hits) or hits[idx][3] - hits[idx - 1][3] > 60.0:
                if (idx - cur_s) > (best_e - best_s):
                    best_s, best_e = cur_s, idx
                cur_s = idx
        cluster = hits[best_s:best_e]
        if len(cluster) >= 3:
            p_start = min(x[0] for x in cluster)
            p_end = max(x[1] for x in cluster)
            max_ci = max(x[2] for x in cluster)
            r_start = min(x[3] for x in cluster)
            r_end = max(x[4] for x in cluster)
            if p_start <= 20.0 and p_end < r_start - 10.0:
                tb = round(trimmed[max_ci + 1][0], 2) if (max_ci + 1) < len(trimmed) else round(p_end, 2)
                info.update({
                    "detected": True,
                    "previewStartSec": 0.0,
                    "previewEndSec": round(min(p_end, tb), 2),
                    "trueBeginSec": tb,
                    "replayStartSec": round(r_start, 2),
                    "replayEndSec": round(r_end, 2),
                    "matchedPhraseCount": len(cluster),
                })

    return trimmed, info


def extract_drama_metadata(detail_body: Dict[str, Any]) -> Dict[str, Any]:
    di = detail_body.get("dramaInfo") if isinstance(detail_body, dict) else None
    if not isinstance(di, dict):
        return {}
    author = di.get("author") or {}
    user = author.get("user") if isinstance(author, dict) else {}
    themes = []
    for t in di.get("themes") or []:
        if isinstance(t, dict):
            val = (t.get("tagVal") or t.get("tagKey") or "").strip()
            if val:
                themes.append(val)
    total_dur = 0.0
    try:
        total_dur = float(di.get("totalDuration") or 0)
    except (ValueError, TypeError):
        total_dur = 0.0
    return {
        "dramaId": str(di.get("dramaID") or ""),
        "seriesTitle": str(di.get("dramaName") or "").strip(),
        "seriesDescription": str(di.get("description") or "").strip(),
        "seriesThemes": themes,
        "authorHandle": str((user or {}).get("uniqueId") or "").strip(),
        "totalEpisodeCount": int(di.get("numVideos") or 0),
        "seriesTotalDurationSec": total_dur,
        "metadataLanguageCode": str(di.get("metadataLanguageCode") or "").strip(),
        "isLimitedFree": bool(di.get("isLimitedFree", False)),
    }


def _normalize_caption_tracks(video_obj: Dict[str, Any]) -> List[Dict[str, Any]]:
    tracks: List[Dict[str, Any]] = []
    if not isinstance(video_obj, dict):
        return tracks

    cla = video_obj.get("claInfo")
    if isinstance(cla, dict):
        for cap in cla.get("captionInfos") or []:
            if not isinstance(cap, dict):
                continue
            fmt = str(cap.get("captionFormat") or "").lower()
            urls: List[str] = []
            primary = str(cap.get("url") or "").strip()
            if primary:
                urls.append(primary)
            for u in cap.get("urlList") or []:
                us = str(u or "").strip()
                if us and us not in urls:
                    urls.append(us)
            if not urls:
                continue
            tracks.append({
                "format": fmt or "webvtt",
                "language": str(cap.get("language") or cap.get("languageCode") or "").strip(),
                "languageCode": str(cap.get("languageCode") or "").strip().lower(),
                "isOriginal": bool(cap.get("isOriginalCaption", False)),
                "isAutoGen": bool(cap.get("isAutoGen", False)),
                "urls": urls,
            })

    if not tracks:
        for sub in video_obj.get("subtitleInfos") or []:
            if not isinstance(sub, dict):
                continue
            url = str(sub.get("Url") or sub.get("url") or "").strip()
            if not url:
                continue
            lang = str(sub.get("LanguageCodeName") or sub.get("language") or "").strip()
            lang_code = lang.split("-", 1)[0].lower() if lang else ""
            tracks.append({
                "format": str(sub.get("Format") or sub.get("format") or "webvtt").lower(),
                "language": lang,
                "languageCode": lang_code,
                "isOriginal": True,
                "isAutoGen": str(sub.get("Source") or "").upper() == "ASR",
                "urls": [url],
            })
    return tracks


def select_caption_track(video_obj: Dict[str, Any], preferred_lang: str = "") -> Optional[Dict[str, Any]]:
    """Selects the best WebVTT/SRT subtitle track for an episode."""
    tracks = _normalize_caption_tracks(video_obj)
    if not tracks:
        return None

    vtt_tracks = [t for t in tracks if t.get("format") in ("webvtt", "vtt", "srt", "")] or tracks
    pref = (preferred_lang or "").strip().lower()
    pref_prefix = pref.split("-", 1)[0] if pref else ""

    def score(track: Dict[str, Any]) -> Tuple[int, int, int, int]:
        lang = (track.get("language") or "").lower()
        code = (track.get("languageCode") or "").lower()
        exact_pref = 1 if pref and (lang == pref or code == pref) else 0
        prefix_pref = 1 if pref_prefix and (code == pref_prefix or lang.startswith(pref_prefix + "-")) else 0
        is_orig = 1 if track.get("isOriginal") else 0
        is_en = 1 if (code == "en" or lang.startswith("eng")) else 0
        is_vtt = 1 if track.get("format") in ("webvtt", "vtt", "srt") else 0
        if pref:
            return (exact_pref, prefix_pref, is_orig, is_vtt)
        return (is_orig, is_en, is_vtt, 0)

    return max(vtt_tracks, key=score)


def extract_episode_record(item: Dict[str, Any], source_label: str) -> Optional[Dict[str, Any]]:
    if not isinstance(item, dict):
        return None
    vid = item.get("video") or {}
    if not isinstance(vid, dict):
        return None
    drama_data = ((item.get("dramaInfo") or {}).get("DramaVideoData") or {})
    ep_num = drama_data.get("EpisodeNumber")
    if ep_num is None:
        ep_num = 1
    try:
        ep_num = int(ep_num)
    except (ValueError, TypeError):
        ep_num = 1

    try:
        duration_sec = float(vid.get("duration") or 0.0)
    except (ValueError, TypeError):
        duration_sec = 0.0

    tracks = _normalize_caption_tracks(vid)
    return {
        "episodeNumber": ep_num,
        "videoId": str(item.get("id") or vid.get("id") or ""),
        "durationSec": max(0.0, duration_sec),
        "isPreview": bool(drama_data.get("IsPreview", False)),
        "previewType": drama_data.get("PreviewType"),
        "hasPlayAddr": bool(vid.get("playAddr")),
        "desc": str(item.get("desc") or "").strip(),
        "video": vid,
        "captionTracks": tracks,
        "source": source_label,
    }


def extract_episodes_from_item_list(body: Dict[str, Any], source_label: str = "api_item_list") -> Tuple[Dict[int, Dict[str, Any]], int]:
    """Extracts episode records from `/api/drama/episode/item_list/` JSON."""
    out: Dict[int, Dict[str, Any]] = {}
    if not isinstance(body, dict):
        return out, 0
    total_count = int(body.get("totalEpisodeCount") or 0)
    for it in body.get("itemList") or []:
        rec = extract_episode_record(it, source_label)
        if rec is not None:
            ep = rec["episodeNumber"]
            # Prefer records that actually have caption tracks / playAddr
            prev = out.get(ep)
            if prev is None or (len(rec["captionTracks"]) > len(prev["captionTracks"])):
                out[ep] = rec
    return out, total_count


def extract_episode_from_item_detail(body: Dict[str, Any], fallback_ep_num: int = 1) -> Optional[Dict[str, Any]]:
    if not isinstance(body, dict):
        return None
    item = (body.get("itemInfo") or {}).get("itemStruct")
    if not isinstance(item, dict):
        return None
    rec = extract_episode_record(item, "api_item_detail")
    if rec is not None and rec["episodeNumber"] == 1 and fallback_ep_num > 1:
        drama_data = ((item.get("dramaInfo") or {}).get("DramaVideoData") or {})
        if drama_data.get("EpisodeNumber") is None:
            rec["episodeNumber"] = fallback_ep_num
    return rec


def stitch_episodes_to_srt(
    episodes_with_cues: Sequence[Dict[str, Any]],
) -> Tuple[str, float, List[Dict[str, Any]]]:
    """Stitches per-episode cue lists into one contiguous SRT timeline.

    Each input dict has:
      episodeNumber, videoId, durationSec, language, isPreview, source, cues=[(start, end, text)]
    Returns:
      (srt_content, total_duration_sec, fetched_episode_summaries)
    """
    ordered = sorted(episodes_with_cues, key=lambda e: int(e.get("episodeNumber") or 0))
    srt_blocks: List[str] = []
    summaries: List[Dict[str, Any]] = []
    cue_index = 1
    offset_sec = 0.0
    last_cue_end = 0.0

    for ep in ordered:
        cues = list(ep.get("cues") or [])
        declared_dur = float(ep.get("durationSec") or 0.0)
        max_local_end = max((c[1] for c in cues), default=0.0)
        ep_dur = max(declared_dur, max_local_end + 0.5) if (declared_dur > 0.0 or max_local_end > 0.0) else 0.0

        ep_cue_count = 0
        for local_start, local_end, text in cues:
            g_start = offset_sec + max(0.0, float(local_start))
            g_end = offset_sec + max(float(local_start) + 0.2, float(local_end))
            if g_start < last_cue_end:
                g_start = last_cue_end
            if g_end <= g_start:
                g_end = g_start + 0.25
            srt_blocks.append(
                f"{cue_index}\n"
                f"{format_srt_timestamp(g_start)} --> {format_srt_timestamp(g_end)}\n"
                f"{text}\n"
            )
            cue_index += 1
            ep_cue_count += 1
            last_cue_end = g_end

        summaries.append({
            "episodeNumber": int(ep.get("episodeNumber") or 0),
            "videoId": str(ep.get("videoId") or ""),
            "durationSec": round(ep_dur, 3),
            "offsetSec": round(offset_sec, 3),
            "language": str(ep.get("language") or ""),
            "cueCount": ep_cue_count,
            "isPreview": bool(ep.get("isPreview", False)),
            "source": str(ep.get("source") or ""),
        })
        offset_sec = max(offset_sec + ep_dur, last_cue_end)

    return ("\n".join(srt_blocks).strip() + ("\n" if srt_blocks else ""), round(offset_sec, 3), summaries)


def _active_lock_pid(profile_dir: str) -> Optional[int]:
    lock_path = os.path.join(profile_dir, "SingletonLock")
    if not os.path.lexists(lock_path):
        return None
    try:
        target = os.readlink(lock_path)
        m = re.search(r"-([0-9]+)$", target)
        if m:
            pid = int(m.group(1))
            os.kill(pid, 0)
            return pid
    except OSError:
        return None
    return None


def _has_tiktok_session_cookie(context: Any) -> bool:
    try:
        cookies = context.cookies(["https://www.tiktok.com"])
    except Exception:
        return False
    session_names = {"sessionid", "sessionid_ss", "sid_tt", "uid_tt"}
    for c in cookies:
        if c.get("name") in session_names and (c.get("value") or "").strip():
            return True
    return False


DETECT_GATE_JS = r"""
() => {
    const url = (location.href || '').toLowerCase();
    if (url.includes('/login') || url.includes('passport.tiktok.com')) {
        return { kind: 'login', reason: 'TikTok login page (' + location.pathname + ')' };
    }
    if (url.includes('tiktok.com/verify') || url.includes('secsdk')) {
        return { kind: 'captcha', reason: 'TikTok verification URL' };
    }
    const vis = (el, minW = 120, minH = 40) => {
        if (!el) return false;
        const st = window.getComputedStyle(el);
        if (!st || st.display === 'none' || st.visibility === 'hidden' || parseFloat(st.opacity) < 0.05) return false;
        const r = el.getBoundingClientRect();
        return r.width >= minW && r.height >= minH;
    };
    for (const sel of [
        '#captcha-verify-container-main-page',
        '.captcha_verify_container',
        '[id*="captcha-verify"]',
        '[class*="secsdk-captcha"]',
        'iframe[src*="captcha"]',
        'iframe[src*="secsdk"]'
    ]) {
        for (const el of document.querySelectorAll(sel)) {
            if (vis(el, 140, 60)) {
                return { kind: 'captcha', reason: 'TikTok verification challenge visible (' + sel + ')' };
            }
        }
    }
    for (const sel of ['#loginContainer', '#login-modal', '[data-e2e="login-modal"]']) {
        for (const el of document.querySelectorAll(sel)) {
            if (vis(el, 180, 100)) {
                return { kind: 'login', reason: 'TikTok login modal visible (' + sel + ')' };
            }
        }
    }
    return null;
}
"""

DETECT_AD_OR_PAYWALL_JS = r"""
() => {
    const vis = (el, minW = 24, minH = 16) => {
        if (!el) return false;
        const st = window.getComputedStyle(el);
        if (!st || st.display === 'none' || st.visibility === 'hidden' || parseFloat(st.opacity) < 0.05) return false;
        const r = el.getBoundingClientRect();
        return r.width >= minW && r.height >= minH;
    };

    const skipRe = /^(skip ad|skip|passer l'annonce|ignorer l'annonce|passer|fermer l'annonce|close ad|continue watching|continuer)$/i;
    const watchAdRe = /(watch ad|watch an ad|regarder une pub|regarder une annonce|free with ad|gratuit avec pub|débloquer avec une pub|unlock with ad)/i;
    const paywallRe = /(unlock with coins|débloquer avec des pièces|recharge|recharger des pièces|buy coins|acheter des pièces|subscribe to watch|abonnez-vous pour regarder|episode locked|épisode verrouillé)/i;
    const adCountdownRe = /(ad\s*[:·•-]?\s*\d+\s*s|annonce\s*[:·•-]?\s*\d+\s*s|skip in\s*\d+|passer dans\s*\d+|reward in\s*\d+|récompense dans\s*\d+)/i;

    let skipBtn = null;
    let watchAdBtn = null;
    let countdownText = '';
    let paywallText = '';

    for (const el of document.querySelectorAll('button, [role="button"], a')) {
        if (!vis(el)) continue;
        const txt = (el.innerText || '').trim().replace(/\s+/g, ' ');
        if (!txt || txt.length > 80) continue;
        const disabled = Boolean(el.disabled || el.getAttribute('aria-disabled') === 'true');
        if (skipRe.test(txt) && !disabled) {
            const r = el.getBoundingClientRect();
            skipBtn = { text: txt, x: Math.round(r.left + r.width / 2), y: Math.round(r.top + r.height / 2) };
            break;
        }
        if (watchAdRe.test(txt) && !disabled && !watchAdBtn) {
            const r = el.getBoundingClientRect();
            watchAdBtn = { text: txt, x: Math.round(r.left + r.width / 2), y: Math.round(r.top + r.height / 2) };
        }
    }

    // Check centered modals / player overlays (avoid matching top navbar "Obtenir des Pièces")
    const vw = window.innerWidth || 1380;
    const vh = window.innerHeight || 920;
    for (const el of document.querySelectorAll('div, span, p, h2, h3')) {
        if (!vis(el, 40, 16)) continue;
        const r = el.getBoundingClientRect();
        if (r.top < 75) continue; // Ignore top navigation bar ("Get Coins")
        const txt = (el.innerText || '').trim().replace(/\s+/g, ' ');
        if (!txt || txt.length > 160) continue;
        if (!countdownText && adCountdownRe.test(txt)) {
            countdownText = txt;
        }
        if (!paywallText && paywallRe.test(txt) && r.top > 120 && r.left < vw * 0.8 && r.bottom < vh) {
            paywallText = txt;
        }
    }

    return {
        skipBtn,
        watchAdBtn,
        countdownText,
        paywallText
    };
}
"""


def _set_banner(page: Any, text: str, paused: bool = False) -> None:
    try:
        page.evaluate(
            """([msg, paused]) => {
                if (!document.body) return;
                let b = document.getElementById('__qs_story_dna_banner');
                if (!b) {
                    b = document.createElement('div');
                    b.id = '__qs_story_dna_banner';
                    b.style.cssText = 'position:fixed;top:10px;right:14px;z-index:2147483647;'
                        + 'padding:9px 15px;border-radius:8px;font:600 13px/1.4 system-ui,sans-serif;'
                        + 'box-shadow:0 4px 14px rgba(0,0,0,0.4);pointer-events:none;max-width:540px;';
                    document.body.appendChild(b);
                }
                b.style.background = paused ? 'rgba(146, 64, 14, 0.96)' : 'rgba(15, 23, 42, 0.92)';
                b.style.color = paused ? '#fef3c7' : '#f8fafc';
                b.style.border = paused ? '1px solid #f59e0b' : '1px solid rgba(148,163,184,0.4)';
                b.textContent = msg;
            }""",
            [text, paused],
        )
    except Exception:
        pass


def _wait_for_login_and_clear_gates(
    context: Any,
    page: Any,
    require_login: bool,
    headless: bool,
    logger: Logger,
) -> Tuple[Optional[Any], Optional[str]]:
    """Pauses passively with NO timeout while login or verification challenge is visible."""
    announced = False
    clear_ticks = 0
    while True:
        open_pages = [p for p in context.pages if not p.is_closed()]
        if not open_pages:
            return None, "Chrome window was closed by user while waiting for TikTok login/verification."
        page = open_pages[0]

        logged_in = _has_tiktok_session_cookie(context)
        try:
            gate = page.evaluate(DETECT_GATE_JS)
        except Exception:
            gate = {"kind": "loading", "reason": "Page navigating"}

        if gate is None and (logged_in or not require_login):
            clear_ticks += 1
            if clear_ticks >= 2:
                if announced:
                    logger.emit("HUMAN-GATE", "TikTok session active and verification cleared! Resuming...")
                return page, None
        else:
            clear_ticks = 0
            reason = (gate or {}).get("reason") or "TikTok login required to unlock Short Drama episodes"
            if headless:
                return page, f"Blocked in headless mode: {reason}"
            if not announced:
                logger.emit(
                    "HUMAN-GATE",
                    f"PAUSED: {reason}. Complete login/verification in the Chrome window "
                    "(timeout is paused; closing Chrome cancels).",
                )
                announced = True
            _set_banner(
                page,
                f"QuantumSocial Story DNA PAUSED: {reason} — complete in Chrome to continue",
                paused=True,
            )
        time.sleep(1.0)


def _handle_native_ad_if_present(
    context: Any,
    page: Any,
    ad_wait_max_sec: int,
    logger: Logger,
) -> Tuple[str, int]:
    """Waits cleanly for native interstitial/rewarded ads (never bypasses).

    Returns (status, ads_count_increment):
      status in {"none", "ad_cleared", "paywall", "closed"}
    """
    ads_seen = 0
    try:
        state = page.evaluate(DETECT_AD_OR_PAYWALL_JS)
    except Exception:
        return "none", 0

    if not state:
        return "none", 0

    if state.get("paywallText") and not state.get("watchAdBtn") and not state.get("countdownText") and not state.get("skipBtn"):
        logger.emit("PAYWALL", f"Paid/coin lock detected: {state['paywallText']!r}")
        return "paywall", 0

    if not (state.get("skipBtn") or state.get("countdownText") or state.get("watchAdBtn")):
        return "none", 0

    ads_seen = 1
    logger.emit(
        "AD",
        f"Native ad/interstitial detected (skip={bool(state.get('skipBtn'))}, "
        f"countdown={state.get('countdownText')!r}, watchAd={bool(state.get('watchAdBtn'))}).",
    )
    deadline = time.monotonic() + max(10, int(ad_wait_max_sec))
    clicked_watch_ad = False

    while True:
        if not [p for p in context.pages if not p.is_closed()]:
            return "closed", ads_seen
        try:
            cur = page.evaluate(DETECT_AD_OR_PAYWALL_JS)
        except Exception:
            cur = None
        if not cur:
            return "ad_cleared", ads_seen

        if cur.get("skipBtn"):
            btn = cur["skipBtn"]
            logger.emit("AD", f"Clicking native Skip/Continue button: {btn['text']!r}")
            try:
                page.mouse.click(btn["x"], btn["y"])
                time.sleep(2.0)
            except Exception as exc:
                logger.emit("AD", f"Skip click error: {exc}")
            return "ad_cleared", ads_seen

        if cur.get("watchAdBtn") and not clicked_watch_ad:
            btn = cur["watchAdBtn"]
            logger.emit("AD", f"Clicking native Watch-Ad-to-Unlock button: {btn['text']!r}")
            try:
                page.mouse.click(btn["x"], btn["y"])
                clicked_watch_ad = True
                time.sleep(2.0)
            except Exception as exc:
                logger.emit("AD", f"Watch-Ad click error: {exc}")
            continue

        if cur.get("countdownText"):
            _set_banner(page, f"QuantumSocial: Waiting for native ad countdown ({cur['countdownText']})...", paused=False)
            if time.monotonic() >= deadline:
                _set_banner(
                    page,
                    "QuantumSocial PAUSED: Native ad still active — dismiss/complete in Chrome to continue",
                    paused=True,
                )
            time.sleep(1.0)
            continue

        if cur.get("paywallText"):
            return "paywall", ads_seen

        return "ad_cleared", ads_seen


def _download_vtt_text(context: Any, urls: Sequence[str], logger: Logger) -> str:
    headers = {
        "Referer": "https://www.tiktok.com/",
        "Accept": "text/vtt,text/plain,*/*",
    }
    for url in urls:
        if not url:
            continue
        try:
            resp = context.request.get(url, headers=headers, timeout=20000)
            if resp.ok:
                txt = resp.text()
                if txt and ("-->" in txt or "WEBVTT" in txt[:120]):
                    return txt
        except Exception as exc:
            logger.emit("SUBTITLE", f"Subtitle mirror fetch failed ({url[:80]}): {exc}")
    return ""


def _discover_sidebar_range_tabs(page: Any) -> List[Tuple[int, int, str]]:
    try:
        raw = page.evaluate(
            r"""() => {
                const seen = new Set();
                const out = [];
                for (const btn of document.querySelectorAll('button, [role="tab"], [role="button"]')) {
                    const txt = (btn.innerText || '').trim().replace(/\s+/g, ' ');
                    if (/^\d+\s*[-–—]\s*\d+$/.test(txt) && !seen.has(txt)) {
                        seen.add(txt);
                        out.push(txt);
                    }
                }
                return out;
            }"""
        )
    except Exception:
        return []
    tabs: List[Tuple[int, int, str]] = []
    for label in raw or []:
        m = RANGE_TAB_RE.match(label.strip())
        if m:
            tabs.append((int(m.group(1)), int(m.group(2)), label.strip()))
    tabs.sort(key=lambda t: t[0])
    return tabs


def _finish(payload: Dict[str, Any]) -> int:
    print(json.dumps(payload, ensure_ascii=False), flush=True)
    return 0


def _run_fixture_mode(req: Dict[str, Any], logger: Logger) -> int:
    parsed_url = parse_tiktok_url(str(req.get("url") or ""))
    start_ep = max(1, int(req.get("startEpisode") or parsed_url["episode_number"] or 1))
    max_eps = max(0, int(req.get("maxEpisodes") if req.get("maxEpisodes") is not None else 5))
    pref_lang = str(req.get("preferredLanguage") or "").strip()
    out_srt_path = str(req.get("outputSrtPath") or "").strip()

    drama_meta: Dict[str, Any] = {}
    ep_records: Dict[int, Dict[str, Any]] = {}
    total_ep_count = 0

    for fp in req.get("fixtureJsonPaths") or []:
        raw = json.loads(Path(fp).read_text(encoding="utf-8"))
        body = json.loads(raw["body"]) if isinstance(raw, dict) and isinstance(raw.get("body"), str) else raw
        if isinstance(body, dict):
            if "dramaInfo" in body:
                drama_meta.update(extract_drama_metadata(body))
            if "itemList" in body:
                recs, cnt = extract_episodes_from_item_list(body, "fixture_item_list")
                ep_records.update(recs)
                total_ep_count = max(total_ep_count, cnt)
            if "itemInfo" in body:
                rec = extract_episode_from_item_detail(body, start_ep)
                if rec:
                    ep_records[rec["episodeNumber"]] = rec

    end_ep = (start_ep + max_eps - 1) if max_eps > 0 else max(ep_records.keys(), default=start_ep)
    episodes_with_cues: List[Dict[str, Any]] = []
    skipped: List[int] = []
    fixture_vtt_map: Dict[str, str] = req.get("fixtureVttByEpisode") or {}

    for ep_num in range(start_ep, end_ep + 1):
        rec = ep_records.get(ep_num)
        if not rec:
            skipped.append(ep_num)
            continue
        track = select_caption_track(rec["video"], pref_lang)
        vtt_text = fixture_vtt_map.get(str(ep_num), "")
        cues = parse_vtt_cues(vtt_text)
        if not cues:
            skipped.append(ep_num)
            continue
        episodes_with_cues.append({
            "episodeNumber": ep_num,
            "videoId": rec["videoId"],
            "durationSec": rec["durationSec"],
            "language": (track or {}).get("language", ""),
            "isPreview": rec["isPreview"],
            "source": rec["source"],
            "cues": cues,
        })

    srt_content, total_dur, summaries = stitch_episodes_to_srt(episodes_with_cues)
    if out_srt_path and srt_content:
        Path(out_srt_path).parent.mkdir(parents=True, exist_ok=True)
        Path(out_srt_path).write_text(srt_content, encoding="utf-8")

    return _finish({
        "ok": bool(summaries),
        "url": parsed_url["canonical_url"] or str(req.get("url") or ""),
        "kind": parsed_url["kind"],
        "dramaId": drama_meta.get("dramaId") or parsed_url["drama_id"],
        "seriesTitle": drama_meta.get("seriesTitle", ""),
        "seriesDescription": drama_meta.get("seriesDescription", ""),
        "seriesThemes": drama_meta.get("seriesThemes", []),
        "authorHandle": drama_meta.get("authorHandle", ""),
        "totalEpisodeCount": max(total_ep_count, int(drama_meta.get("totalEpisodeCount") or 0), len(ep_records)),
        "fetchedEpisodes": summaries,
        "skippedEpisodes": skipped,
        "stoppedReason": "",
        "adsEncountered": 0,
        "totalDurationSec": total_dur,
        "srtPath": out_srt_path if (out_srt_path and srt_content) else "",
        "srtContent": srt_content,
        "profileDir": str(req.get("profileDir") or DEFAULT_PROFILE_DIR),
        "logFile": logger.log_file,
        "error": None if summaries else "No episode subtitles extracted from fixture.",
    })


def run_fetch(req: Dict[str, Any]) -> int:
    logger = Logger("tiktok_shortdrama")
    if req.get("fixtureJsonPaths"):
        return _run_fixture_mode(req, logger)

    login_only = bool(req.get("loginOnly", False))
    raw_url = str(req.get("url") or "").strip()
    parsed_url = parse_tiktok_url(raw_url)
    if not login_only and parsed_url["kind"] == "unknown":
        return _finish({
            "ok": False,
            "url": raw_url,
            "kind": "unknown",
            "error": "Please provide a valid TikTok Short Drama URL (https://www.tiktok.com/shortdrama/episode/<id>/<ep>) or TikTok video URL.",
            "logFile": logger.log_file,
        })

    profile_dir = os.path.expanduser(str(req.get("profileDir") or DEFAULT_PROFILE_DIR))
    headless = bool(req.get("headless", False))
    start_ep = max(1, int(req.get("startEpisode") or parsed_url["episode_number"] or 1))
    max_eps = max(0, int(req.get("maxEpisodes") if req.get("maxEpisodes") is not None else 5))
    pref_lang = str(req.get("preferredLanguage") or "").strip()
    out_srt_path = str(req.get("outputSrtPath") or "").strip()
    ad_wait_max_sec = max(10, int(req.get("adWaitMaxSec") or 65))

    os.makedirs(profile_dir, exist_ok=True)
    lock_pid = _active_lock_pid(profile_dir)
    if lock_pid is not None:
        logger.emit(
            "BROWSER",
            f"TikTok Story Template Chrome session (PID {lock_pid}) is already open — "
            "close that Chrome window to continue...",
        )
        while _active_lock_pid(profile_dir) is not None:
            time.sleep(1.0)
        time.sleep(0.5)

    try:
        from playwright.sync_api import sync_playwright
    except Exception as exc:
        return _finish({
            "ok": False,
            "url": raw_url,
            "kind": parsed_url["kind"],
            "profileDir": profile_dir,
            "logFile": logger.log_file,
            "error": f"Playwright is not installed in Python ({exc}). Run: python3 -m pip install playwright",
        })

    drama_meta: Dict[str, Any] = {}
    ep_records: Dict[int, Dict[str, Any]] = {}
    captured_vtts_by_url: Dict[str, str] = {}
    total_ep_count = 0
    ads_encountered = 0
    stopped_reason = ""

    with sync_playwright() as pw:
        launch_kwargs: Dict[str, Any] = {
            "headless": headless,
            "viewport": {"width": 1380, "height": 920},
            "ignore_default_args": ["--enable-automation"],
            "args": [
                "--disable-blink-features=AutomationControlled",
                "--no-first-run",
                "--no-default-browser-check",
            ],
        }
        ctx = None
        for channel, label in [("chrome", "Google Chrome"), (None, "Playwright Chromium")]:
            kw = dict(launch_kwargs)
            if channel:
                kw["channel"] = channel
            try:
                logger.emit("BROWSER", f"Launching {label} (profile: {profile_dir})...")
                ctx = pw.chromium.launch_persistent_context(profile_dir, **kw)
                break
            except Exception as exc:
                logger.emit("BROWSER", f"{label} launch failed: {exc}")
        if ctx is None:
            return _finish({
                "ok": False,
                "url": raw_url,
                "kind": parsed_url["kind"],
                "profileDir": profile_dir,
                "logFile": logger.log_file,
                "error": "Could not launch Chrome or Chromium for TikTok session.",
            })

        try:
            page = ctx.pages[0] if ctx.pages else ctx.new_page()

            if login_only:
                target = parsed_url["canonical_url"] or "https://www.tiktok.com/login"
                logger.emit("LOGIN", f"Opening TikTok session window at {target} ...")
                page.goto(target, wait_until="domcontentloaded", timeout=60000)
                page.wait_for_timeout(1500)
                _set_banner(
                    page,
                    "QuantumSocial TikTok Session: Sign in or switch accounts here, then close this Chrome window when finished.",
                    paused=True,
                )
                while [p for p in ctx.pages if not p.is_closed()]:
                    time.sleep(0.8)
                logged_in_now = _has_tiktok_session_cookie(ctx)
                return _finish({
                    "ok": True,
                    "url": target,
                    "kind": "login",
                    "dramaId": "",
                    "seriesTitle": "",
                    "seriesDescription": "",
                    "seriesThemes": [],
                    "authorHandle": "",
                    "totalEpisodeCount": 0,
                    "fetchedEpisodes": [],
                    "skippedEpisodes": [],
                    "stoppedReason": "login_session_updated" if logged_in_now else "window_closed",
                    "adsEncountered": 0,
                    "totalDurationSec": 0.0,
                    "srtPath": "",
                    "srtContent": "",
                    "profileDir": profile_dir,
                    "logFile": logger.log_file,
                    "error": None,
                })

            if parsed_url["kind"] == "youtube":
                yt_url = parsed_url["canonical_url"]
                target_vid_id = parsed_url["video_id"]
                yt_blobs: List[Tuple[str, str, str]] = []
                yt_ads_encountered = 0

                def on_yt_resp(resp: Any) -> None:
                    nonlocal yt_ads_encountered
                    try:
                        parsed_resp = urllib.parse.urlparse(resp.url)
                        if "timedtext" not in (parsed_resp.path or "").lower():
                            return
                        qs_resp = urllib.parse.parse_qs(parsed_resp.query)
                        if not is_matching_youtube_timedtext_url(resp.url, target_vid_id):
                            other_v = (qs_resp.get("v") or ["?"])[0]
                            yt_ads_encountered += 1
                            logger.emit(
                                "AD",
                                f"Ignored YouTube timedtext for unrelated/ad video v={other_v} (expected v={target_vid_id})",
                            )
                            return
                        txt = resp.text()
                        if len(txt) > 50:
                            lang_val = (qs_resp.get("tlang") or qs_resp.get("lang") or [""])[0]
                            yt_blobs.append((lang_val, resp.url, txt))
                            logger.emit(
                                "API",
                                f"Captured YouTube timedtext for {target_vid_id} ({len(txt)} chars, lang={lang_val or '?'})",
                            )
                    except Exception:
                        pass

                page.on("response", on_yt_resp)
                logger.emit("NAVIGATION", f"Opening YouTube video {yt_url} ...")
                page.goto(yt_url, wait_until="domcontentloaded", timeout=60000)
                page.wait_for_timeout(3000)

                for label in ("Reject all", "Tout refuser", "Accept all", "Tout accepter"):
                    try:
                        btn = page.locator(f'button:has-text("{label}")').first
                        if btn.count() > 0 and btn.is_visible():
                            btn.click(timeout=3000)
                            page.wait_for_timeout(2000)
                            break
                    except Exception:
                        pass

                # Read video metadata + target video's captionTracks directly from ytInitialPlayerResponse
                # (immune to pre-roll ads, because ytInitialPlayerResponse belongs to the requested video).
                yt_meta: Dict[str, Any] = {}
                caption_tracks: List[Dict[str, Any]] = []
                meta_deadline = time.monotonic() + 5.0
                while time.monotonic() < meta_deadline:
                    try:
                        yt_meta = page.evaluate(
                            """(expectedId) => {
                                const pr = window.ytInitialPlayerResponse || {};
                                const vd = pr.videoDetails || {};
                                const tracks = (
                                    pr.captions
                                    && pr.captions.playerCaptionsTracklistRenderer
                                    && Array.isArray(pr.captions.playerCaptionsTracklistRenderer.captionTracks)
                                ) ? pr.captions.playerCaptionsTracklistRenderer.captionTracks : [];
                                return {
                                    videoId: vd.videoId || '',
                                    matchesExpected: !expectedId || (vd.videoId === expectedId),
                                    title: vd.title || document.title || '',
                                    author: vd.author || '',
                                    lengthSeconds: Number(vd.lengthSeconds || 0),
                                    description: (vd.shortDescription || '').slice(0, 800),
                                    captionTracks: tracks.map(t => ({
                                        baseUrl: t.baseUrl || '',
                                        languageCode: t.languageCode || '',
                                        kind: t.kind || '',
                                        vssId: t.vssId || '',
                                    })),
                                };
                            }""",
                            target_vid_id,
                        )
                        if yt_meta.get("matchesExpected") and (yt_meta.get("captionTracks") or yt_meta.get("title")):
                            caption_tracks = yt_meta.get("captionTracks") or []
                            break
                    except Exception:
                        pass
                    page.wait_for_timeout(400)

                raw_cues: List[Tuple[float, float, str]] = []
                detected_lang = pref_lang or "en"

                # Primary strategy: directly fetch the target video's captionTrack URL inside page context
                best_track = select_best_youtube_caption_track(caption_tracks, pref_lang)
                if best_track is not None:
                    direct_url = build_youtube_json3_url(str(best_track.get("baseUrl") or ""))
                    track_lang = str(best_track.get("languageCode") or "")
                    logger.emit(
                        "API",
                        f"Attempting direct captionTrack fetch for {target_vid_id} "
                        f"(lang={track_lang or '?'}, kind={best_track.get('kind') or 'manual'})",
                    )
                    try:
                        direct_txt = page.evaluate(
                            """async (u) => {
                                try {
                                    const r = await fetch(u, { credentials: 'include' });
                                    if (!r.ok) return '';
                                    return await r.text();
                                } catch (e) {
                                    return '';
                                }
                            }""",
                            direct_url,
                        )
                        if isinstance(direct_txt, str) and len(direct_txt) > 50:
                            direct_cues = parse_youtube_json3_cues(direct_txt)
                            if direct_cues:
                                raw_cues = direct_cues
                                detected_lang = track_lang or detected_lang
                                logger.emit(
                                    "SUBTITLE",
                                    f"Fetched {len(raw_cues)} YouTube cues directly from captionTracks (lang={detected_lang}).",
                                )
                    except Exception as exc:
                        logger.emit("SUBTITLE", f"Direct YouTube captionTrack fetch warning: {exc}")

                # Secondary strategy (immune to pre-roll ads, PO-tokens, and empty hl= auto-dub tracks):
                # Open YouTube's built-in "Show transcript" / "Afficher la transcription" panel and read
                # all timestamped segments directly from the DOM.
                if not raw_cues:
                    try:
                        for expand_sel in (
                            "tp-yt-paper-button#expand",
                            "#description-inline-expander #expand",
                            "ytd-text-inline-expander #expand",
                        ):
                            try:
                                eloc = page.locator(expand_sel).first
                                if eloc.count() > 0 and eloc.is_visible():
                                    eloc.click(timeout=2500)
                                    page.wait_for_timeout(900)
                                    break
                            except Exception:
                                pass

                        transcript_clicked = False
                        for tr_sel in (
                            "ytd-video-description-transcript-section-renderer button",
                            "button:has-text('Show transcript')",
                            "button:has-text('Afficher la transcription')",
                            "button[aria-label*='transcript' i]",
                            "button[aria-label*='transcription' i]",
                        ):
                            try:
                                tloc = page.locator(tr_sel).first
                                if tloc.count() > 0:
                                    tloc.scroll_into_view_if_needed(timeout=3000)
                                    tloc.click(timeout=3000)
                                    transcript_clicked = True
                                    logger.emit("API", f"Opened YouTube transcript panel ({tr_sel}).")
                                    break
                            except Exception:
                                pass

                        if transcript_clicked:
                            tr_deadline = time.monotonic() + 8.0
                            dom_segments: List[Dict[str, str]] = []
                            while time.monotonic() < tr_deadline:
                                dom_segments = page.evaluate(
                                    """() => {
                                        const nodes = document.querySelectorAll(
                                            'transcript-segment-view-model, ytd-transcript-segment-renderer'
                                        );
                                        if (!nodes.length) return [];
                                        const out = [];
                                        for (const n of nodes) {
                                            const tsEl = n.querySelector(
                                                '.ytwTranscriptSegmentViewModelTimestamp, .segment-timestamp, [class*="Timestamp"]:not([class*="A11y"])'
                                            );
                                            const txtEl = n.querySelector(
                                                'span.ytAttributedStringHost, span[role="text"], yt-formatted-string.segment-text, .segment-text'
                                            );
                                            const ts = (tsEl ? tsEl.textContent : '').trim();
                                            const txt = (txtEl ? txtEl.textContent : '').trim();
                                            if (ts && txt) out.push({ timestamp: ts, text: txt });
                                        }
                                        return out;
                                    }"""
                                ) or []
                                if dom_segments:
                                    break
                                page.wait_for_timeout(400)

                            if dom_segments:
                                tr_cues = parse_youtube_transcript_segments(
                                    dom_segments,
                                    video_duration_sec=float(yt_meta.get("lengthSeconds") or 0),
                                )
                                if tr_cues:
                                    raw_cues = tr_cues
                                    if best_track and best_track.get("languageCode"):
                                        detected_lang = str(best_track.get("languageCode"))
                                    logger.emit(
                                        "SUBTITLE",
                                        f"Extracted {len(raw_cues)} YouTube cues from transcript panel "
                                        f"(dur={raw_cues[-1][1]:.1f}s, lang={detected_lang}).",
                                    )
                    except Exception as exc:
                        logger.emit("SUBTITLE", f"YouTube transcript panel warning: {exc}")

                # Fallback strategy: if direct fetch & transcript panel yielded 0 cues,
                # wait/skip any pre-roll ad and let the YouTube player itself request timedtext for target_vid_id.
                if not raw_cues and not yt_blobs:
                    ad_deadline = time.monotonic() + min(max(ad_wait_max_sec, 15), 45)
                    ad_logged = False
                    while time.monotonic() < ad_deadline:
                        if yt_blobs:
                            break
                        try:
                            ad_showing = bool(
                                page.evaluate(
                                    """() => {
                                        const p = document.querySelector('#movie_player, .html5-video-player');
                                        return Boolean(p && (p.classList.contains('ad-showing') || p.classList.contains('ad-interrupting')));
                                    }"""
                                )
                            )
                        except Exception:
                            ad_showing = False
                        if not ad_showing:
                            break
                        if not ad_logged:
                            yt_ads_encountered = max(yt_ads_encountered, 1)
                            logger.emit("AD", "YouTube pre-roll ad is playing; waiting/skipping before requesting video captions...")
                            ad_logged = True
                        for skip_sel in (
                            "button.ytp-skip-ad-button",
                            "button.ytp-ad-skip-button",
                            "button.ytp-ad-skip-button-modern",
                            ".ytp-skip-ad-button",
                            ".ytp-ad-skip-button-modern",
                        ):
                            try:
                                sbtn = page.locator(skip_sel).first
                                if sbtn.count() > 0 and sbtn.is_visible():
                                    sbtn.click(timeout=2000)
                                    logger.emit("AD", f"Clicked YouTube ad skip button ({skip_sel}).")
                                    page.wait_for_timeout(1200)
                                    break
                            except Exception:
                                pass
                        page.wait_for_timeout(800)

                    if not yt_blobs:
                        try:
                            cc = page.locator("button.ytp-subtitles-button").first
                            if cc.count() > 0:
                                pressed = (cc.get_attribute("aria-pressed") or "").lower() == "true"
                                if pressed:
                                    # Toggle off then on so the player issues a fresh timedtext request for the main video
                                    cc.click(timeout=4000)
                                    page.wait_for_timeout(600)
                                cc.click(timeout=4000)
                                wait_cc = time.monotonic() + 7.0
                                while time.monotonic() < wait_cc and not yt_blobs:
                                    page.wait_for_timeout(350)
                        except Exception as exc:
                            logger.emit("SUBTITLE", f"YouTube CC click warning: {exc}")

                if not raw_cues and yt_blobs:
                    raw_cues, detected_lang = pick_best_youtube_timedtext_blob(yt_blobs, pref_lang)
                    logger.emit(
                        "SUBTITLE",
                        f"Selected {len(raw_cues)} YouTube cues from intercepted timedtext (lang={detected_lang}).",
                    )

                trimmed_cues, cold_info = detect_loop_and_cold_open(raw_cues)
                if cold_info.get("loopTrimmedAtSec", 0) > 0:
                    logger.emit("ANALYSIS", f"Detected compilation loop; trimmed to unique story ({cold_info['loopTrimmedAtSec']}s).")
                if cold_info.get("detected"):
                    logger.emit(
                        "ANALYSIS",
                        f"Detected cold-open flash-forward: preview 0.0s-{cold_info['previewEndSec']}s "
                        f"replays at {cold_info['replayStartSec']}s-{cold_info['replayEndSec']}s; "
                        f"true beginning at {cold_info['trueBeginSec']}s.",
                    )
                ep_dur = trimmed_cues[-1][1] if trimmed_cues else float(yt_meta.get("lengthSeconds") or 0)
                srt_content, total_dur, summaries = stitch_episodes_to_srt([
                    {
                        "episodeNumber": 1,
                        "videoId": target_vid_id,
                        "durationSec": ep_dur,
                        "language": detected_lang or pref_lang or "en",
                        "isPreview": False,
                        "source": "youtube_timedtext",
                        "cues": trimmed_cues,
                    }
                ]) if trimmed_cues else ("", 0.0, [])
                if out_srt_path and srt_content:
                    Path(out_srt_path).parent.mkdir(parents=True, exist_ok=True)
                    Path(out_srt_path).write_text(srt_content, encoding="utf-8")
                return _finish({
                    "ok": bool(summaries),
                    "url": yt_url,
                    "kind": "youtube",
                    "dramaId": "",
                    "seriesTitle": str(yt_meta.get("title") or "").strip(),
                    "seriesDescription": str(yt_meta.get("description") or "").strip(),
                    "seriesThemes": [],
                    "authorHandle": str(yt_meta.get("author") or "").strip(),
                    "totalEpisodeCount": 1,
                    "fetchedEpisodes": summaries,
                    "skippedEpisodes": [],
                    "stoppedReason": "",
                    "adsEncountered": yt_ads_encountered,
                    "totalDurationSec": total_dur,
                    "coldOpenPreview": cold_info,
                    "srtPath": out_srt_path if (out_srt_path and srt_content) else "",
                    "srtContent": srt_content,
                    "profileDir": profile_dir,
                    "logFile": logger.log_file,
                    "error": None if summaries else "No YouTube captions could be captured for this video.",
                })

            def on_response(resp: Any) -> None:
                nonlocal total_ep_count
                try:
                    url = resp.url
                    path_l = (urllib.parse.urlparse(url).path or "").lower()
                    if "/api/drama/detail" in path_l:
                        body = json.loads(resp.text())
                        meta = extract_drama_metadata(body)
                        if meta:
                            drama_meta.update({k: v for k, v in meta.items() if v})
                            logger.emit(
                                "API",
                                f"Series: {drama_meta.get('seriesTitle')!r} "
                                f"({drama_meta.get('totalEpisodeCount', 0)} episodes)",
                            )
                    elif "/api/drama/episode/item_list" in path_l:
                        body = json.loads(resp.text())
                        recs, cnt = extract_episodes_from_item_list(body, "api_item_list")
                        if cnt:
                            total_ep_count = max(total_ep_count, cnt)
                        for ep_k, rec in recs.items():
                            prev = ep_records.get(ep_k)
                            if prev is None or len(rec["captionTracks"]) >= len(prev["captionTracks"]):
                                ep_records[ep_k] = rec
                        with_subs = sum(1 for r in recs.values() if r["captionTracks"])
                        logger.emit(
                            "API",
                            f"Captured episode/item_list: {len(recs)} episodes "
                            f"({with_subs} with WebVTT captions; total cached={len(ep_records)})",
                        )
                    elif "/api/item/detail" in path_l:
                        body = json.loads(resp.text())
                        rec = extract_episode_from_item_detail(body, start_ep)
                        if rec is not None:
                            ep_k = rec["episodeNumber"]
                            prev = ep_records.get(ep_k)
                            if prev is None or len(rec["captionTracks"]) >= len(prev["captionTracks"]):
                                ep_records[ep_k] = rec
                            logger.emit(
                                "API",
                                f"Captured item/detail for Ep {ep_k} "
                                f"(dur={rec['durationSec']}s, captions={len(rec['captionTracks'])})",
                            )
                    else:
                        ctype = (resp.headers.get("content-type") or "").lower()
                        if "vtt" in ctype or path_l.endswith(".vtt"):
                            txt = resp.text()
                            if "WEBVTT" in txt[:120] or "-->" in txt[:400]:
                                captured_vtts_by_url[url] = txt
                except Exception:
                    pass

            page.on("response", on_response)

            # Build navigation target URL
            nav_url = parsed_url["canonical_url"]
            if parsed_url["kind"] == "shortdrama" and parsed_url["drama_id"]:
                nav_url = f"https://www.tiktok.com/shortdrama/episode/{parsed_url['drama_id']}/{start_ep}"

            was_logged_in = _has_tiktok_session_cookie(ctx)
            logger.emit("NAVIGATION", f"Opening {nav_url} (session_cookie={was_logged_in})...")
            page.goto(nav_url, wait_until="domcontentloaded", timeout=60000)
            page.wait_for_timeout(2500)

            page, gate_err = _wait_for_login_and_clear_gates(
                ctx, page, require_login=(parsed_url["kind"] == "shortdrama"), headless=headless, logger=logger
            )
            if gate_err or page is None:
                return _finish({
                    "ok": False,
                    "url": nav_url,
                    "kind": parsed_url["kind"],
                    "profileDir": profile_dir,
                    "logFile": logger.log_file,
                    "error": gate_err or "Browser closed.",
                })

            # If user JUST logged in, reload the target URL so TikTok serves authenticated
            # episode/item_list & subtitle URLs instead of logged-out previews!
            if not was_logged_in:
                ep_records.clear()
                logger.emit("NAVIGATION", f"Reloading {nav_url} with authenticated session...")
                page.goto(nav_url, wait_until="domcontentloaded", timeout=60000)

            _set_banner(page, "QuantumSocial Story DNA: Reading series & episode subtitles...", paused=False)

            # Wait up to 15s for initial API data (item_list or item_detail)
            # IMPORTANT: Use page.wait_for_timeout(...) rather than time.sleep(...)
            # so Playwright's event loop delivers on_response callbacks immediately!
            wait_deadline = time.monotonic() + 15.0
            while time.monotonic() < wait_deadline:
                if ep_records and any(r["captionTracks"] for r in ep_records.values()):
                    break
                page.wait_for_timeout(350)
                # Re-check gate if CAPTCHA popped up during load
                try:
                    if page.evaluate(DETECT_GATE_JS):
                        page, gate_err = _wait_for_login_and_clear_gates(
                            ctx, page, require_login=False, headless=headless, logger=logger
                        )
                        if gate_err or page is None:
                            return _finish({
                                "ok": False, "url": nav_url, "kind": parsed_url["kind"],
                                "profileDir": profile_dir, "logFile": logger.log_file, "error": gate_err,
                            })
                        wait_deadline = time.monotonic() + 12.0
                except Exception:
                    pass

            # Determine desired episode range
            known_total = max(total_ep_count, int(drama_meta.get("totalEpisodeCount") or 0), len(ep_records), start_ep)
            if parsed_url["kind"] == "video":
                target_episodes = [1]
            else:
                if max_eps > 0:
                    end_ep = min(known_total, start_ep + max_eps - 1) if known_total >= start_ep else (start_ep + max_eps - 1)
                else:
                    end_ep = known_total
                target_episodes = list(range(start_ep, max(start_ep, end_ep) + 1))

            # Tier 1: Click sidebar range tabs ("1-24", "25-35", ...) overlapping target_episodes
            if parsed_url["kind"] == "shortdrama" and target_episodes:
                tabs = _discover_sidebar_range_tabs(page)
                if tabs:
                    logger.emit("PAGINATION", f"Sidebar episode ranges found: {[t[2] for t in tabs]}")
                t_lo, t_hi = target_episodes[0], target_episodes[-1]
                for lo, hi, label in tabs:
                    if hi < t_lo or lo > t_hi:
                        continue
                    needed_in_range = [e for e in range(max(lo, t_lo), min(hi, t_hi) + 1) if e not in ep_records or not ep_records[e]["captionTracks"]]
                    if not needed_in_range:
                        continue
                    logger.emit("PAGINATION", f"Clicking sidebar range tab {label!r} to load episodes {needed_in_range[0]}..{needed_in_range[-1]}...")
                    _set_banner(page, f"QuantumSocial Story DNA: Loading episode range {label}...", paused=False)
                    try:
                        tab_btn = page.locator("button", has_text=label).first
                        if tab_btn.count() > 0:
                            tab_btn.click(timeout=5000)
                            # Wait up to 8s for new episodes in this range to arrive
                            tab_deadline = time.monotonic() + 8.0
                            while time.monotonic() < tab_deadline:
                                if all(e in ep_records for e in needed_in_range):
                                    break
                                page.wait_for_timeout(300)
                    except Exception as exc:
                        logger.emit("PAGINATION", f"Range tab {label!r} click failed: {exc}")

            # Tier 2: Interactive fallback for any target episode still missing captions
            # (e.g., ad-gated unlock episodes or series requiring direct episode visit)
            if parsed_url["kind"] == "shortdrama":
                missing_eps = [e for e in target_episodes if e not in ep_records or not ep_records[e]["captionTracks"]]
                if missing_eps:
                    logger.emit("FALLBACK", f"Episodes still missing captions after range scan: {missing_eps}. Visiting sequentially...")
                for ep_num in missing_eps:
                    # Skip if an earlier episode visit already loaded this range's item_list
                    if ep_num in ep_records and ep_records[ep_num]["captionTracks"]:
                        continue
                    _set_banner(page, f"QuantumSocial Story DNA: Visiting Episode {ep_num}...", paused=False)
                    # Check/switch sidebar range tab first if visible
                    for lo, hi, label in _discover_sidebar_range_tabs(page):
                        if lo <= ep_num <= hi:
                            try:
                                tab_btn = page.locator("button", has_text=label).first
                                if tab_btn.count() > 0:
                                    tab_btn.click(timeout=3000)
                                    page.wait_for_timeout(800)
                            except Exception:
                                pass
                            break
                    if ep_num in ep_records and ep_records[ep_num]["captionTracks"]:
                        continue

                    clicked = False
                    try:
                        ep_btn = page.locator(f'button:text-is("{ep_num}")').first
                        if ep_btn.count() > 0 and ep_btn.is_visible():
                            ep_btn.click(timeout=5000)
                            clicked = True
                    except Exception:
                        pass
                    if not clicked:
                        ep_url = f"https://www.tiktok.com/shortdrama/episode/{parsed_url['drama_id']}/{ep_num}"
                        page.goto(ep_url, wait_until="domcontentloaded", timeout=45000)
                    page.wait_for_timeout(3000)

                    # Pause on CAPTCHA/login if triggered
                    page, gate_err = _wait_for_login_and_clear_gates(
                        ctx, page, require_login=False, headless=headless, logger=logger
                    )
                    if gate_err or page is None:
                        stopped_reason = gate_err or "browser_closed"
                        break

                    # Handle native ads / stop cleanly on paywall
                    ad_status, ad_inc = _handle_native_ad_if_present(ctx, page, ad_wait_max_sec, logger)
                    ads_encountered += ad_inc
                    if ad_status == "closed":
                        stopped_reason = "browser_closed_during_ad"
                        break
                    if ad_status == "paywall":
                        stopped_reason = f"paywall_reached_at_episode_{ep_num}"
                        logger.emit("PAYWALL", f"Stopping cleanly at Episode {ep_num} (paid/coin locked).")
                        break
                    if ad_status == "ad_cleared":
                        page.wait_for_timeout(2500)

            # Download WebVTT subtitles for every collected target episode
            episodes_with_cues: List[Dict[str, Any]] = []
            skipped_eps: List[int] = []

            for ep_num in target_episodes:
                rec = ep_records.get(ep_num)
                if not rec:
                    skipped_eps.append(ep_num)
                    continue
                track = select_caption_track(rec["video"], pref_lang)
                if not track:
                    logger.emit("SUBTITLE", f"Episode {ep_num}: no WebVTT caption track in API metadata.")
                    skipped_eps.append(ep_num)
                    continue
                _set_banner(
                    page,
                    f"QuantumSocial Story DNA: Downloading subtitles for Episode {ep_num}/{target_episodes[-1]} ({track['language']})...",
                    paused=False,
                )
                vtt_text = ""
                for u in track["urls"]:
                    if u in captured_vtts_by_url:
                        vtt_text = captured_vtts_by_url[u]
                        break
                if not vtt_text:
                    vtt_text = _download_vtt_text(ctx, track["urls"], logger)
                cues = parse_vtt_cues(vtt_text)
                if not cues:
                    logger.emit("SUBTITLE", f"Episode {ep_num}: downloaded track had 0 parseable cues.")
                    skipped_eps.append(ep_num)
                    continue
                logger.emit(
                    "SUBTITLE",
                    f"Episode {ep_num}: downloaded {len(cues)} cues ({track['language']}, dur={rec['durationSec']}s).",
                )
                episodes_with_cues.append({
                    "episodeNumber": ep_num,
                    "videoId": rec["videoId"],
                    "durationSec": rec["durationSec"],
                    "language": track["language"],
                    "isPreview": rec["isPreview"],
                    "source": rec["source"],
                    "cues": cues,
                })

            srt_content, total_dur, summaries = stitch_episodes_to_srt(episodes_with_cues)
            if out_srt_path and srt_content:
                Path(out_srt_path).parent.mkdir(parents=True, exist_ok=True)
                Path(out_srt_path).write_text(srt_content, encoding="utf-8")
                logger.emit("DONE", f"Wrote stitched SRT ({len(summaries)} episodes, {total_dur:.1f}s) to {out_srt_path}")

            return _finish({
                "ok": bool(summaries),
                "url": nav_url,
                "kind": parsed_url["kind"],
                "dramaId": drama_meta.get("dramaId") or parsed_url["drama_id"],
                "seriesTitle": drama_meta.get("seriesTitle", ""),
                "seriesDescription": drama_meta.get("seriesDescription", ""),
                "seriesThemes": drama_meta.get("seriesThemes", []),
                "authorHandle": drama_meta.get("authorHandle", ""),
                "totalEpisodeCount": max(total_ep_count, int(drama_meta.get("totalEpisodeCount") or 0), len(ep_records)),
                "fetchedEpisodes": summaries,
                "skippedEpisodes": skipped_eps,
                "stoppedReason": stopped_reason,
                "adsEncountered": ads_encountered,
                "totalDurationSec": total_dur,
                "srtPath": out_srt_path if (out_srt_path and srt_content) else "",
                "srtContent": srt_content,
                "profileDir": profile_dir,
                "logFile": logger.log_file,
                "error": None if summaries else (
                    stopped_reason or "No timed subtitles could be retrieved from this TikTok URL."
                ),
            })
        finally:
            try:
                ctx.close()
            except Exception:
                pass


def main(argv: Sequence[str]) -> int:
    if len(argv) == 1 and os.path.isfile(argv[0]):
        try:
            req = json.loads(Path(argv[0]).read_text(encoding="utf-8"))
        except Exception as exc:
            return _finish({"ok": False, "error": f"Failed to read request JSON: {exc}"})
        return run_fetch(req)

    parser = argparse.ArgumentParser(description="Fetch TikTok Short Drama / Video timed subtitles.")
    parser.add_argument("--url", default="", help="TikTok Short Drama or video URL")
    parser.add_argument("--start-episode", type=int, default=0, help="Starting episode number (0=from URL)")
    parser.add_argument("--max-episodes", type=int, default=5, help="Max episodes to fetch (0=all accessible)")
    parser.add_argument("--language", default="", help="Preferred language code (e.g. en, fr; empty=original)")
    parser.add_argument("--output-srt", default="", help="Path to write stitched .srt")
    parser.add_argument("--profile-dir", default=DEFAULT_PROFILE_DIR, help="Persistent Chrome profile directory")
    parser.add_argument("--login-only", action="store_true", help="Open Chrome to sign in / switch account")
    parser.add_argument("--headless", action="store_true", help="Run headless (offline/CI only)")
    parser.add_argument("--ad-wait-max-sec", type=int, default=65, help="Max wait for native ad countdown")
    ns = parser.parse_args(argv)

    req: Dict[str, Any] = {
        "url": ns.url,
        "maxEpisodes": ns.max_episodes,
        "preferredLanguage": ns.language,
        "outputSrtPath": ns.output_srt,
        "profileDir": ns.profile_dir,
        "loginOnly": ns.login_only,
        "headless": ns.headless,
        "adWaitMaxSec": ns.ad_wait_max_sec,
    }
    if ns.start_episode > 0:
        req["startEpisode"] = ns.start_episode
    return run_fetch(req)


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
