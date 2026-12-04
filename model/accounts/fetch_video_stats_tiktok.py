#!/usr/bin/env python3
"""Fetches the stats of one TikTok video.

Two sources, selected by argv[2]:

- "public": headless Chromium on the video page; play/digg/comment/share
  counts are read from the JSON embedded in the page's initial state.
- "analytics": TikTok Studio's per-video analytics page, which is only
  visible to the video's owner. Uses a persistent browser profile at
  ~/.cache/quantumsocial/tiktok-profile — first run opens a VISIBLE
  window and waits (up to 5 minutes) for a human to log in, the session
  is remembered afterwards (same approach as fetch_stats_pinterest.py).
  The dashboard is label-based and localized, so numbers are matched
  next to a small table of known English/French labels; anything not
  found is simply reported as null.

Prints a single JSON line to stdout:
    {"views": <int|null>, "likes": <int|null>, "comments": <int|null>,
     "shares": <int|null>, "impressions": <int|null>,
     "watch_time_seconds": <int|null>, "avg_watch_percent": <float|null>,
     "follows": <int|null>, "error": <string|null>}

Usage: fetch_video_stats_tiktok.py <video-url> <public|analytics>
"""
import json
import os
import re
import sys
import time
import urllib.request

USER_AGENT = (
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
    "(KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36"
)

CACHE_ROOT = os.path.expanduser("~/.cache/quantumsocial")


def _resolve_profile_dir(video_url):
    m = re.search(r"/@([A-Za-z0-9._-]+)", video_url or "")
    if m:
        safe = re.sub(r"[^A-Za-z0-9._-]", "_", m.group(1).lower())
        cand = os.path.join(CACHE_ROOT, f"publish-tiktok-{safe}")
        if os.path.isdir(cand):
            return cand
    if os.path.isdir(CACHE_ROOT):
        for name in sorted(os.listdir(CACHE_ROOT)):
            if name.startswith("publish-tiktok-"):
                return os.path.join(CACHE_ROOT, name)
    return os.path.join(CACHE_ROOT, "tiktok-profile")

LOGGED_OUT_MARKERS = ("Log in", "Se connecter")
LOGIN_WAIT_TIMEOUT_S = 300
LOGIN_POLL_INTERVAL_S = 2

# Analytics dashboard labels (English / French) -> output field.
ANALYTICS_LABELS = {
    "views": ("Video views", "Vues de la vid"),
    "likes": ("Likes", "J'aime", "J’aime"),
    "comments": ("Comments", "Commentaires"),
    "shares": ("Shares", "Partages"),
    "follows": ("New followers", "Nouveaux abonn"),
    "avg_watch_percent": ("Watched full video", "vidéo en entier"),
}


def _emit(error=None, **stats):
    result = {"views": None, "likes": None, "comments": None, "shares": None,
              "saves": None, "impressions": None, "watch_time_seconds": None,
              "avg_watch_seconds": None, "avg_watch_percent": None,
              "follows": None, "unique_viewers": None,
              "female_percent": None, "male_percent": None,
              "new_viewer_percent": None, "for_you_percent": None,
              "error": error}
    result.update(stats)
    print(json.dumps(result))


def _parse_human_number(text):
    """Parses formats like "58.2K", "1,13 M", "1,234" into an approximate int."""
    if not text:
        return None
    text = text.replace("\xa0", " ").strip()
    m = re.search(r"([\d][\d.,\s]*)\s*([kKmMbB])?", text)
    if not m:
        return None
    number_part, suffix = m.group(1), (m.group(2) or "").upper()
    if suffix:
        normalized = number_part.strip().replace(" ", "").replace(",", ".")
        try:
            value = float(normalized)
        except ValueError:
            return None
        scale = {"K": 1_000, "M": 1_000_000, "B": 1_000_000_000}[suffix]
        return int(round(value * scale))
    digits = re.sub(r"[.,\s]", "", number_part)
    return int(digits) if digits.isdigit() else None


def _embedded_count(html, key):
    """Reads "key":123 or "key":"123" from the page's embedded JSON."""
    m = re.search(r'"%s":\s*"?(\d+)"?' % key, html)
    return int(m.group(1)) if m else None


def _labeled_number(text, labels):
    """Finds a number directly before or after one of the given labels."""
    for label in labels:
        m = re.search(r"([\d][\d.,\s]*[kKmM]?%?)\s*\n?\s*" + re.escape(label), text)
        if not m:
            m = re.search(re.escape(label) + r"\s*\n?\s*([\d][\d.,\s]*[kKmM]?%?)", text)
        if m:
            return m.group(1)
    return None


def _fetch_public_http(url):
    """Fast HTTP fetch (~0.3s) parsing __UNIVERSAL_DATA_FOR_REHYDRATION__ without launching Chromium."""
    req = urllib.request.Request(
        url,
        headers={
            "User-Agent": USER_AGENT,
            "Accept": "text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8",
            "Accept-Language": "en-US,en;q=0.9",
        },
    )
    with urllib.request.urlopen(req, timeout=12) as resp:
        html = resp.read().decode("utf-8", errors="ignore")
    m = re.search(
        r'<script[^>]+id="__UNIVERSAL_DATA_FOR_REHYDRATION__"[^>]*>(.*?)</script>',
        html,
        re.DOTALL,
    )
    if m:
        try:
            data = json.loads(m.group(1))
            item = (
                data.get("__DEFAULT_SCOPE__", {})
                .get("webapp.video-detail", {})
                .get("itemInfo", {})
                .get("itemStruct")
            )
            if isinstance(item, dict):
                st = item.get("stats") or item.get("statsV2") or {}
                def _ival(k):
                    v = st.get(k)
                    if isinstance(v, (int, float)):
                        return int(v)
                    if isinstance(v, str) and v.strip().isdigit():
                        return int(v.strip())
                    return None
                views = _ival("playCount")
                likes = _ival("diggCount")
                comments = _ival("commentCount")
                shares = _ival("shareCount")
                saves = _ival("collectCount")
                if any(x is not None for x in (views, likes, comments, shares, saves)):
                    return {
                        "views": views,
                        "likes": likes,
                        "comments": comments,
                        "shares": shares,
                        "saves": saves,
                    }
        except Exception:
            pass
    views = _embedded_count(html, "playCount")
    likes = _embedded_count(html, "diggCount")
    comments = _embedded_count(html, "commentCount")
    shares = _embedded_count(html, "shareCount")
    saves = _embedded_count(html, "collectCount")
    if any(x is not None for x in (views, likes, comments, shares, saves)):
        return {
            "views": views,
            "likes": likes,
            "comments": comments,
            "shares": shares,
            "saves": saves,
        }
    return None


def _fetch_public(playwright, url):
    # Try lightweight HTTP first (~0.3s) so refreshing dozens of videos never
    # stalls launching dozens of Chromium instances.
    try:
        fast = _fetch_public_http(url)
        if fast is not None:
            _emit(**fast)
            return 0
    except Exception:
        pass

    browser = playwright.chromium.launch(headless=True)
    try:
        context = browser.new_context(user_agent=USER_AGENT)
        page = context.new_page()
        page.goto(url, wait_until="domcontentloaded", timeout=30000)
        page.wait_for_timeout(3000)
        html = page.content()
    finally:
        browser.close()

    _emit(
        views=_embedded_count(html, "playCount"),
        likes=_embedded_count(html, "diggCount"),
        comments=_embedded_count(html, "commentCount"),
        shares=_embedded_count(html, "shareCount"),
        saves=_embedded_count(html, "collectCount"),
    )
    return 0


def _fetch_analytics(playwright, url):
    video_id_m = re.search(r"/(?:video|photo)/(\d+)", url)
    if not video_id_m:
        _emit(error="Could not extract the video id from the URL "
                    "(expected .../video/<digits> or .../photo/<digits>).")
        return 1
    aweme_id = video_id_m.group(1)

    # Reuse the shared Step-2 TikTok Studio insight fetcher (headless-first +
    # interactive Chrome pause banner if login/CAPTCHA is required).
    from fetch_account_analytics_tiktok import (
        TIKTOK_ANALYTICS_URL,
        _check_gate,
        _detect_logged_in_handles,
        _extract_expected_handle,
        _fetch_one_via_api,
        _launch_context,
        _parse_insight_payload,
        _resolve_profile_dir,
        _wait_for_human_gate,
    )

    expected_handle = _extract_expected_handle(url)
    profile_dir = _resolve_profile_dir(expected_handle)
    payload = None

    ctx = _launch_context(playwright, profile_dir, headless=True)
    need_visible = False
    try:
        page = ctx.pages[0] if ctx.pages else ctx.new_page()
        page.goto(TIKTOK_ANALYTICS_URL, wait_until="domcontentloaded", timeout=30000)
        page.wait_for_timeout(2500)
        gate = _check_gate(page)
        handles = _detect_logged_in_handles(page) if not gate else []
        mismatch = bool(expected_handle and handles and expected_handle not in handles)
        if not gate and not mismatch:
            st_code, data = _fetch_one_via_api(page, aweme_id)
            if st_code == 200 and isinstance(data, dict) and data.get("status_code") == 0:
                payload = _parse_insight_payload(url, data)
            else:
                need_visible = True
        else:
            need_visible = True
    except Exception:
        need_visible = True
    finally:
        try:
            ctx.close()
        except Exception:
            pass

    if need_visible:
        ctx = _launch_context(playwright, profile_dir, headless=False)
        try:
            page = ctx.pages[0] if ctx.pages else ctx.new_page()
            page.goto(TIKTOK_ANALYTICS_URL, wait_until="domcontentloaded", timeout=45000)
            page.wait_for_timeout(2500)
            page, gate_err, _ = _wait_for_human_gate(ctx, page, expected_handle)
            if gate_err or page is None:
                _emit(error=gate_err or "TikTok Studio login cancelled.")
                return 1
            st_code, data = _fetch_one_via_api(page, aweme_id)
            if st_code == 200 and isinstance(data, dict) and data.get("status_code") == 0:
                payload = _parse_insight_payload(url, data)
            else:
                _emit(error=f"TikTok Studio analytics request failed (HTTP={st_code}).")
                return 1
        except Exception as exc:  # noqa: BLE001
            _emit(error=str(exc))
            return 1
        finally:
            try:
                ctx.close()
            except Exception:
                pass

    if not payload:
        _emit(error="No TikTok Studio analytics data returned for this video.")
        return 1

    _emit(
        views=payload.get("views"),
        likes=payload.get("likes"),
        comments=payload.get("comments"),
        shares=payload.get("shares"),
        saves=payload.get("saves"),
        watch_time_seconds=payload.get("watch_time_seconds"),
        avg_watch_seconds=payload.get("avg_watch_seconds"),
        avg_watch_percent=payload.get("avg_watch_percent"),
        follows=payload.get("follows"),
        unique_viewers=payload.get("unique_viewers"),
        female_percent=payload.get("female_percent"),
        male_percent=payload.get("male_percent"),
        new_viewer_percent=payload.get("new_viewer_percent"),
        for_you_percent=payload.get("for_you_percent"),
    )
    return 0


def main():
    if len(sys.argv) != 3 or sys.argv[2] not in ("public", "analytics"):
        _emit(error="usage: fetch_video_stats_tiktok.py <url> <public|analytics>")
        return 1

    if sys.argv[2] == "public":
        # Fast-path without even importing/starting Playwright (~0.3s total).
        try:
            fast = _fetch_public_http(sys.argv[1])
            if fast is not None:
                _emit(**fast)
                return 0
        except Exception:
            pass

    try:
        from playwright.sync_api import sync_playwright
    except ImportError:
        _emit(error="Playwright is not installed "
                    "(pip install playwright && playwright install chromium)")
        return 1

    try:
        with sync_playwright() as p:
            if sys.argv[2] == "public":
                return _fetch_public(p, sys.argv[1])
            return _fetch_analytics(p, sys.argv[1])
    except Exception as exc:  # noqa: BLE001 - report any failure to the caller
        _emit(error=str(exc))
        return 1


if __name__ == "__main__":
    sys.exit(main())
