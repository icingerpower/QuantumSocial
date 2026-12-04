#!/usr/bin/env python3
"""Step 2 of double-step TikTok statistics retrieval: logged-in TikTok Studio analytics.

Uses the account's dedicated persistent Chrome profile (~/.cache/quantumsocial/publish-tiktok-<handle>)
to fetch rich per-video analytics from TikTok Studio (/aweme/v2/data/insight/):
  - views, likes, comments, shares, saves
  - new followers / subscribers attributed to the video (follows)
  - gender split: female_percent, male_percent (0..100)
  - total watch time (watch_time_seconds), average watch time (avg_watch_seconds),
    watched full video % (avg_watch_percent, 0..100)
  - unique viewers / reached audience (unique_viewers), new viewers % (new_viewer_percent)
  - For You algorithmic traffic % (for_you_percent)

Login / CAPTCHA pause system (same UX as publish_tiktok.py):
  - First probes TikTok Studio in headless Chrome so an already-logged-in profile
    enriches all videos silently without popping up a browser window.
  - If login or verification is required:
      * When allowInteractiveLogin is true: opens a visible Chrome window with an
        orange pause banner and waits passively until the user logs in / solves
        verification (closing Chrome cancels Step 2 cleanly without losing Step 1).
      * When allowInteractiveLogin is false: exits cleanly with login_required=true.

Usage:
    fetch_account_analytics_tiktok.py <request-json-file>
"""

from __future__ import annotations

import datetime
import json
import os
import re
import sys
import tempfile
import time
from typing import Any, Dict, List, Optional, Tuple

TIKTOK_ANALYTICS_URL = "https://www.tiktok.com/tiktokstudio/analytics"
CACHE_ROOT = os.path.expanduser("~/.cache/quantumsocial")
LOG_PATH = os.path.join(CACHE_ROOT, "tiktok_analytics.log")

HANDLE_RE = re.compile(r"/@([A-Za-z0-9._-]+)")
POST_ID_RE = re.compile(r"/(?:video|photo)/(\d+)")
SHORT_CODE_RE = re.compile(
    r"(?:#\s*qs[-_]?|\bqs[-_]?)([0-9a-hjkmnp-tv-z]{4,})\b", re.IGNORECASE
)

INSIGHT_TYPES = [
    "video_info",
    "video_view_realtime",
    "video_total_duration_realtime",
    "video_per_duration_realtime",
    "video_finish_rate_realtime",
    "video_new_follower_realtime",
    "video_new_followers",
    "video_traffic_source_percent_realtime",
    "video_uv",
    "video_viewer_new_viewer_percent",
    "video_viewer_gender_percent_realtime",
]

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

    const captchaSels = [
        '#captcha-verify-container-main-page',
        '.captcha_verify_container',
        '[id*="captcha-verify"]',
        '[class*="secsdk-captcha"]',
        'iframe[src*="captcha"]',
        'iframe[src*="secsdk"]'
    ];
    for (const sel of captchaSels) {
        for (const el of document.querySelectorAll(sel)) {
            if (vis(el, 140, 60)) {
                return { kind: 'captcha', reason: 'TikTok verification challenge visible (' + sel + ')' };
            }
        }
    }

    const loginSels = ['#loginContainer', '#login-modal', '[data-e2e="login-modal"]'];
    for (const sel of loginSels) {
        for (const el of document.querySelectorAll(sel)) {
            if (vis(el, 180, 100)) {
                return { kind: 'login', reason: 'TikTok login modal visible (' + sel + ')' };
            }
        }
    }

    const bodyTxt = (document.body ? document.body.innerText : '').slice(0, 3000);
    if (/connecte-toi à tiktok|log in to tiktok|utiliser un code qr|use qr code/i.test(bodyTxt)
        && !/données analytiques|analytics|vues de vidéo|video views/i.test(bodyTxt)) {
        return { kind: 'login', reason: 'TikTok login screen visible' };
    }
    return null;
}
"""


def _log(stage: str, message: str) -> None:
    ts = datetime.datetime.now().strftime("%H:%M:%S")
    line = f"[{ts}] [{stage}] {message}"
    try:
        sys.stderr.write(line + "\n")
        sys.stderr.flush()
    except Exception:
        pass
    try:
        os.makedirs(os.path.dirname(LOG_PATH), exist_ok=True)
        with open(LOG_PATH, "a", encoding="utf-8") as fh:
            fh.write(f"{datetime.datetime.now().strftime('%Y-%m-%d')} {line}\n")
    except OSError:
        pass


def _finish(
    posts: Optional[List[Dict[str, Any]]] = None,
    login_required: bool = False,
    cancelled: bool = False,
    error: Optional[str] = None,
) -> int:
    payload = {
        "posts": posts or [],
        "login_required": login_required,
        "cancelled": cancelled,
        "log_file": LOG_PATH,
        "error": error,
    }
    print(json.dumps(payload, ensure_ascii=False), flush=True)
    return 0


def _extract_expected_handle(profile_url: str) -> str:
    m = HANDLE_RE.search(profile_url or "")
    return m.group(1).lower() if m else ""


def _extract_post_id(post_url: str) -> Optional[str]:
    m = POST_ID_RE.search(post_url or "")
    return m.group(1) if m else None


def _extract_short_code(text: str) -> Optional[str]:
    if not text:
        return None
    m = SHORT_CODE_RE.search(text)
    return ("QS-" + m.group(1).upper()) if m else None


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


def _resolve_profile_dir(expected_handle: str) -> str:
    safe_handle = re.sub(r"[^A-Za-z0-9._-]", "_", expected_handle or "default")
    dedicated_dir = os.path.join(CACHE_ROOT, f"publish-tiktok-{safe_handle}")
    if os.path.isdir(dedicated_dir):
        return dedicated_dir
    legacy_dir = os.path.join(CACHE_ROOT, "tiktok-profile")
    if os.path.isdir(legacy_dir) and _active_lock_pid(legacy_dir) is None:
        return legacy_dir
    if os.path.isdir(CACHE_ROOT) and not expected_handle:
        for name in sorted(os.listdir(CACHE_ROOT)):
            if name.startswith("publish-tiktok-"):
                return os.path.join(CACHE_ROOT, name)
    return dedicated_dir


def _launch_context(playwright: Any, profile_dir: str, headless: bool) -> Any:
    os.makedirs(profile_dir, exist_ok=True)
    base_kwargs: Dict[str, Any] = {
        "headless": headless,
        "viewport": {"width": 1340, "height": 900},
        "ignore_default_args": ["--enable-automation"],
        "args": [
            "--disable-blink-features=AutomationControlled",
            "--no-first-run",
            "--no-default-browser-check",
        ],
    }
    for channel, label in (("chrome", "Google Chrome"), (None, "Playwright Chromium")):
        kwargs = dict(base_kwargs)
        if channel:
            kwargs["channel"] = channel
        try:
            _log("BROWSER", f"Launching {label} ({'headless' if headless else 'visible'}) with profile {profile_dir}...")
            ctx = playwright.chromium.launch_persistent_context(profile_dir, **kwargs)
            ctx.add_init_script(
                "Object.defineProperty(navigator, 'webdriver', {get: () => undefined});"
            )
            return ctx
        except Exception as exc:
            _log("BROWSER", f"Could not launch {label}: {exc}")
    raise RuntimeError(f"Failed to launch Chrome/Chromium for profile {profile_dir}")


def _update_banner(page: Any, text: str, is_paused: bool = False) -> None:
    try:
        page.evaluate(
            """([msg, paused]) => {
                if (!document.body) return;
                let b = document.getElementById('__qs_stats_banner');
                if (!b) {
                    b = document.createElement('div');
                    b.id = '__qs_stats_banner';
                    b.style.cssText = 'position:fixed;top:10px;right:14px;z-index:2147483647;'
                        + 'padding:8px 14px;border-radius:8px;font:600 13px/1.4 system-ui,sans-serif;'
                        + 'box-shadow:0 4px 14px rgba(0,0,0,0.35);pointer-events:none;max-width:540px;';
                    document.body.appendChild(b);
                }
                b.style.background = paused ? 'rgba(146, 64, 14, 0.95)' : 'rgba(15, 23, 42, 0.92)';
                b.style.color = paused ? '#fef3c7' : '#f8fafc';
                b.style.border = paused ? '1px solid #f59e0b' : '1px solid rgba(148,163,184,0.4)';
                b.textContent = msg;
            }""",
            [text, is_paused],
        )
    except Exception:
        pass


def _detect_logged_in_handles(page: Any) -> List[str]:
    try:
        handles = page.evaluate(
            """async () => {
                const found = new Set();
                if (location.origin.includes('tiktok.com')) {
                    try {
                        const resp = await fetch('/passport/web/account/info/', { credentials: 'include' });
                        if (resp.ok) {
                            const j = await resp.json();
                            const u = j && j.data && (j.data.username || j.data.unique_id || '');
                            if (u) found.add(String(u).toLowerCase());
                        }
                    } catch (_) {}
                }
                for (const a of document.querySelectorAll('a[href*="/@"]')) {
                    const m = (a.getAttribute('href') || '').match(/\\/@([A-Za-z0-9._-]+)/);
                    if (m && m[1]) found.add(m[1].toLowerCase());
                }
                return Array.from(found);
            }"""
        )
        return handles if isinstance(handles, list) else []
    except Exception:
        return []


def _check_gate(page: Any) -> Optional[Dict[str, str]]:
    try:
        gate = page.evaluate(DETECT_GATE_JS)
        return gate if isinstance(gate, dict) else None
    except Exception:
        return None


def _wait_for_human_gate(
    context: Any,
    page: Any,
    expected_handle: str,
) -> Tuple[Optional[Any], Optional[str], bool]:
    """Pauses passively while login, CAPTCHA, or wrong-account is active.
    Returns (page, error_msg, was_cancelled)."""
    gate = _check_gate(page)
    handles = _detect_logged_in_handles(page) if not gate else []
    mismatch = bool(expected_handle and handles and expected_handle not in handles)

    if not gate and not mismatch:
        return page, None, False

    if gate:
        kind = gate.get("kind", "login")
        reason = gate.get("reason", "User action required")
    else:
        kind = "account"
        reason = f"Logged into @{handles[0]} instead of @{expected_handle}"

    _log(
        "HUMAN-GATE",
        f"PAUSED ({kind}): {reason}. Please complete login/account switch in the opened Chrome window "
        "(timeout is paused; closing Chrome cancels Step 2 without losing Step 1 public stats).",
    )
    _update_banner(
        page,
        f"QuantumSocial Analytics PAUSED: {reason} — complete in Chrome to continue",
        is_paused=True,
    )

    was_login = kind in ("login", "account")
    clear_ticks = 0
    while True:
        time.sleep(1.0)
        open_pages = [p for p in context.pages if not p.is_closed()]
        if not open_pages:
            return None, "Chrome window was closed by user while waiting for TikTok Studio login.", True
        page = open_pages[0]
        cur_gate = _check_gate(page)
        if cur_gate is not None:
            clear_ticks = 0
            if cur_gate.get("kind") == "login":
                was_login = True
            _update_banner(
                page,
                f"QuantumSocial Analytics PAUSED: {cur_gate.get('reason', 'Login required')} — complete in Chrome to continue",
                is_paused=True,
            )
            continue

        if expected_handle:
            cur_handles = _detect_logged_in_handles(page)
            if cur_handles and expected_handle not in cur_handles:
                clear_ticks = 0
                _update_banner(
                    page,
                    f"QuantumSocial Analytics PAUSED: Chrome is logged into @{cur_handles[0]}, expected @{expected_handle} — switch account to continue",
                    is_paused=True,
                )
                continue

        clear_ticks += 1
        if clear_ticks >= 3:
            break

    _log("HUMAN-GATE", "Login / verification cleared! Resuming TikTok Studio analytics retrieval...")
    if was_login and "tiktokstudio/analytics" not in (page.url or "").lower():
        page.goto(TIKTOK_ANALYTICS_URL, wait_until="domcontentloaded", timeout=45000)
        page.wait_for_timeout(2500)
    return page, None, False


def _to_int(val: Any) -> Optional[int]:
    if val is None or isinstance(val, bool):
        return None
    if isinstance(val, (int, float)):
        return int(round(val))
    if isinstance(val, str):
        s = val.strip()
        if s.isdigit():
            return int(s)
    return None


def _to_float(val: Any) -> Optional[float]:
    if val is None or isinstance(val, bool):
        return None
    if isinstance(val, (int, float)):
        return float(val)
    if isinstance(val, str):
        try:
            return float(val.strip().replace(",", "."))
        except ValueError:
            return None
    return None


def _extract_status_val(obj: Any) -> Any:
    """Safely extracts value from TikTok insight wrapper objects with status==0."""
    if not isinstance(obj, dict):
        return None
    if "value" in obj and isinstance(obj["value"], dict):
        inner = obj["value"]
        if inner.get("status", 0) == 0:
            return inner.get("value")
        return None
    if obj.get("status", 0) == 0:
        return obj.get("value")
    return None


def _parse_insight_payload(post_url: str, data: Dict[str, Any]) -> Dict[str, Any]:
    vi = data.get("video_info") if isinstance(data.get("video_info"), dict) else {}
    vi_stats = vi.get("statistics") if isinstance(vi.get("statistics"), dict) else {}

    caption = str(vi.get("desc") or "").strip()
    publish_date = _to_int(vi.get("create_time"))

    views = _to_int(_extract_status_val(data.get("realtime_total_video_views")))
    if views is None:
        views = _to_int(vi_stats.get("play_count"))
    likes = _to_int(vi_stats.get("digg_count"))
    comments = _to_int(vi_stats.get("comment_count"))
    shares = _to_int(vi_stats.get("share_count"))
    saves = _to_int(vi_stats.get("collect_count"))

    watch_time_seconds = _to_int(_extract_status_val(data.get("video_total_duration_realtime")))
    avg_watch_seconds = _to_float(_extract_status_val(data.get("video_per_duration_realtime")))
    if avg_watch_seconds is not None:
        avg_watch_seconds = round(avg_watch_seconds, 2)

    finish_raw = _to_float(_extract_status_val(data.get("video_finish_rate_realtime")))
    avg_watch_percent = round(finish_raw * 100.0, 2) if finish_raw is not None else None

    follows = _to_int(_extract_status_val(data.get("realtime_new_followers")))
    if follows is None:
        follows = _to_int(_extract_status_val(data.get("video_new_followers")))

    unique_viewers = _to_int(_extract_status_val(data.get("video_uv")))

    new_viewer_raw = _to_float(_extract_status_val(data.get("video_viewer_new_viewer_percent")))
    new_viewer_percent = round(new_viewer_raw * 100.0, 1) if new_viewer_raw is not None else None

    female_percent: Optional[float] = None
    male_percent: Optional[float] = None
    gender_list = _extract_status_val(data.get("video_viewer_gender_percent_realtime"))
    if isinstance(gender_list, list):
        for entry in gender_list:
            if not isinstance(entry, dict):
                continue
            k = str(entry.get("key") or "").lower()
            v = _to_float(entry.get("value"))
            if v is None:
                continue
            if "female" in k:
                female_percent = round(v * 100.0, 1)
            elif "male" in k:
                male_percent = round(v * 100.0, 1)

    for_you_percent: Optional[float] = None
    search_percent: Optional[float] = None
    traffic_list = _extract_status_val(data.get("video_traffic_source_percent_realtime"))
    if isinstance(traffic_list, list):
        for entry in traffic_list:
            if not isinstance(entry, dict):
                continue
            k = str(entry.get("key") or "").strip().lower()
            v = _to_float(entry.get("value"))
            if v is None:
                continue
            if k in ("for you", "pour toi", "fyp", "for_you"):
                for_you_percent = round(v * 100.0, 1)
            elif "search" in k or "recherche" in k:
                search_percent = round(v * 100.0, 1)

    return {
        "url": post_url,
        "short_code": _extract_short_code(caption),
        "caption": caption or None,
        "publish_date": publish_date,
        "source": "analytics",
        "views": views,
        "likes": likes,
        "comments": comments,
        "shares": shares,
        "saves": saves,
        "impressions": None,
        "watch_time_seconds": watch_time_seconds,
        "avg_watch_seconds": avg_watch_seconds,
        "avg_watch_percent": avg_watch_percent,
        "follows": follows,
        "unique_viewers": unique_viewers,
        "female_percent": female_percent,
        "male_percent": male_percent,
        "new_viewer_percent": new_viewer_percent,
        "for_you_percent": for_you_percent,
        "search_percent": search_percent,
    }


def _fetch_one_via_api(page: Any, aweme_id: str) -> Tuple[int, Optional[Dict[str, Any]]]:
    res = page.evaluate(
        """async ([vid, types]) => {
            const reqs = types.map(t => ({ insigh_type: t, aweme_id: vid }));
            const url = '/aweme/v2/data/insight/?aid=1988&app_name=tiktok_creator_center&device_platform=web_pc&type_requests='
                + encodeURIComponent(JSON.stringify(reqs));
            try {
                const r = await fetch(url, { credentials: 'include' });
                const txt = await r.text();
                let j = null;
                try { j = JSON.parse(txt); } catch (_) {}
                return { status: r.status, json: j };
            } catch (e) {
                return { status: 0, json: null, err: String(e) };
            }
        }""",
        [aweme_id, INSIGHT_TYPES],
    )
    return int(res.get("status") or 0), res.get("json")


def _run_override_fixture(playwright: Any, override_url: str, post_urls: List[str]) -> int:
    """Offline test fixture mode: loads override_url in headless Chromium and reads JSON."""
    tmp_dir = tempfile.mkdtemp(prefix="qs-tiktok-analytics-test-")
    ctx = playwright.chromium.launch_persistent_context(tmp_dir, headless=True)
    try:
        page = ctx.pages[0] if ctx.pages else ctx.new_page()
        page.goto(override_url, wait_until="domcontentloaded", timeout=15000)
        page.wait_for_timeout(200)
        gate = _check_gate(page)
        if gate:
            _log("HUMAN-GATE", f"Fixture requires login ({gate.get('reason')}); returning login_required.")
            return _finish(posts=[], login_required=True, error=gate.get("reason"))
        payload = page.evaluate(
            """() => {
                if (window.__QS_TEST_ANALYTICS__) return window.__QS_TEST_ANALYTICS__;
                const el = document.getElementById('qs-analytics-json');
                if (el) {
                    try { return JSON.parse(el.textContent || '{}'); } catch (_) {}
                }
                return null;
            }"""
        )
        if isinstance(payload, dict):
            posts = payload.get("posts") if isinstance(payload.get("posts"), list) else []
            if post_urls:
                allowed = set(post_urls)
                filtered = [p for p in posts if p.get("url") in allowed]
                if filtered:
                    posts = filtered
            return _finish(
                posts=posts,
                login_required=bool(payload.get("login_required", False)),
                error=payload.get("error"),
            )
        return _finish(posts=[], error="Test analytics fixture did not provide __QS_TEST_ANALYTICS__.")
    finally:
        ctx.close()


def main() -> int:
    if len(sys.argv) < 2 or not os.path.isfile(sys.argv[1]):
        return _finish(error="Usage: fetch_account_analytics_tiktok.py <request-json-file>")

    try:
        with open(sys.argv[1], encoding="utf-8") as fh:
            req = json.load(fh)
    except Exception as exc:
        return _finish(error=f"Could not read analytics request JSON: {exc}")

    profile_url = str(req.get("profileUrl") or "").strip()
    raw_post_urls = [str(u).strip() for u in (req.get("postUrls") or []) if str(u).strip()]
    allow_interactive = bool(req.get("allowInteractiveLogin", True))
    force_headless = bool(req.get("headless", False)) or os.environ.get("QS_ANALYTICS_HEADLESS", "0") == "1"
    override_url = str(req.get("analyticsUrlOverride") or "").strip()

    # Deduplicate concrete post URLs while preserving order
    seen_ids = set()
    targets: List[Tuple[str, str]] = []
    for u in raw_post_urls:
        pid = _extract_post_id(u)
        if pid and pid not in seen_ids:
            seen_ids.add(pid)
            targets.append((u, pid))

    expected_handle = _extract_expected_handle(profile_url)
    _log(
        "INIT",
        f"Starting Step-2 TikTok Studio Analytics for @{expected_handle or 'unknown'} "
        f"({len(targets)} video(s), allowInteractiveLogin={allow_interactive}, forceHeadless={force_headless})",
    )

    if not targets and not override_url:
        _log("INIT", "No concrete published TikTok post URLs to enrich; skipping Step 2.")
        return _finish(posts=[])

    try:
        from playwright.sync_api import sync_playwright
    except ImportError:
        return _finish(error="Playwright is not installed for python3 (pip install playwright).")

    if override_url:
        try:
            with sync_playwright() as pw:
                return _run_override_fixture(pw, override_url, [u for u, _ in targets])
        except Exception as exc:
            return _finish(error=str(exc))

    profile_dir = _resolve_profile_dir(expected_handle)
    lock_pid = _active_lock_pid(profile_dir)
    if lock_pid is not None:
        if not allow_interactive or force_headless:
            msg = f"Chrome profile for @{expected_handle or 'tiktok'} is currently open (PID {lock_pid}); skipping Step 2 analytics."
            _log("BROWSER", msg)
            return _finish(posts=[], login_required=False, error=msg)
        _log(
            "BROWSER",
            f"Chrome window for @{expected_handle or 'tiktok'} (PID {lock_pid}) is currently open — "
            "close it when ready and Step 2 analytics will continue automatically...",
        )
        while _active_lock_pid(profile_dir) is not None:
            time.sleep(1.0)
        time.sleep(0.5)

    try:
        with sync_playwright() as pw:
            # Phase 1: Try silent headless probe first — if already logged in, zero popup!
            use_visible = False
            ctx = _launch_context(pw, profile_dir, headless=True)
            page = None
            try:
                page = ctx.pages[0] if ctx.pages else ctx.new_page()
                _log("NAVIGATION", f"Checking TikTok Studio session (headless) at {TIKTOK_ANALYTICS_URL}...")
                page.goto(TIKTOK_ANALYTICS_URL, wait_until="domcontentloaded", timeout=35000)
                page.wait_for_timeout(2800)

                gate = _check_gate(page)
                handles = _detect_logged_in_handles(page) if not gate else []
                mismatch = bool(expected_handle and handles and expected_handle not in handles)

                # Quick probe on the first video to verify the insight API works cleanly in headless
                api_ok = False
                if not gate and not mismatch and targets:
                    st_code, probe_json = _fetch_one_via_api(page, targets[0][1])
                    if st_code == 200 and isinstance(probe_json, dict) and probe_json.get("status_code") == 0:
                        api_ok = True
                    else:
                        _log("AUTH", f"Headless insight API probe returned HTTP={st_code}, status_code={probe_json.get('status_code') if isinstance(probe_json, dict) else None}.")

                if gate or mismatch or not api_ok:
                    reason = (
                        gate.get("reason", "Login required") if gate
                        else (f"Logged into @{handles[0]}, expected @{expected_handle}" if mismatch
                              else "TikTok Studio session requires interactive verification/login")
                    )
                    ctx.close()
                    ctx = None
                    if not allow_interactive or force_headless:
                        _log("AUTH", f"Step 2 skipped (non-interactive): {reason}")
                        return _finish(posts=[], login_required=True, error=f"TikTok Studio login required: {reason}")
                    _log("AUTH", f"Headless check needs user action ({reason}) — opening visible Chrome window in pause mode...")
                    use_visible = True
            except Exception as exc:
                _log("BROWSER", f"Headless probe failed ({exc}); {'falling back to visible Chrome' if allow_interactive and not force_headless else 'aborting'}.")
                if ctx is not None:
                    try:
                        ctx.close()
                    except Exception:
                        pass
                    ctx = None
                if not allow_interactive or force_headless:
                    return _finish(posts=[], login_required=True, error=str(exc))
                use_visible = True

            # Phase 2: Open visible Chrome & pause if login/CAPTCHA/account-switch was needed
            if use_visible:
                ctx = _launch_context(pw, profile_dir, headless=False)
                page = ctx.pages[0] if ctx.pages else ctx.new_page()
                _log("NAVIGATION", f"Opening visible TikTok Studio at {TIKTOK_ANALYTICS_URL}...")
                page.goto(TIKTOK_ANALYTICS_URL, wait_until="domcontentloaded", timeout=45000)
                page.wait_for_timeout(2500)
                page, gate_err, was_cancelled = _wait_for_human_gate(ctx, page, expected_handle)
                if gate_err or page is None:
                    try:
                        ctx.close()
                    except Exception:
                        pass
                    return _finish(posts=[], login_required=not was_cancelled, cancelled=was_cancelled, error=gate_err)

            # Now we have an authenticated page in `ctx` (either headless or visible)!
            results: List[Dict[str, Any]] = []
            try:
                total = len(targets)
                for idx, (post_url, aweme_id) in enumerate(targets, start=1):
                    if use_visible:
                        _update_banner(
                            page,
                            f"QuantumSocial Analytics: fetching {idx}/{total} (video {aweme_id})...",
                            is_paused=False,
                        )
                    st_code, payload = _fetch_one_via_api(page, aweme_id)
                    if (st_code != 200 or not isinstance(payload, dict) or payload.get("status_code") != 0) and use_visible:
                        # Check if a CAPTCHA or session gate popped mid-batch
                        page, gate_err, was_cancelled = _wait_for_human_gate(ctx, page, expected_handle)
                        if gate_err or page is None:
                            _log("HUMAN-GATE", f"Stopped at {idx}/{total}: {gate_err}")
                            return _finish(
                                posts=results,
                                login_required=not was_cancelled,
                                cancelled=was_cancelled,
                                error=gate_err,
                            )
                        st_code, payload = _fetch_one_via_api(page, aweme_id)

                    if st_code == 200 and isinstance(payload, dict) and payload.get("status_code") == 0:
                        parsed = _parse_insight_payload(post_url, payload)
                        results.append(parsed)
                        _log(
                            "ANALYTICS",
                            f"[{idx}/{total}] {aweme_id}: views={parsed['views']} follows={parsed['follows']} "
                            f"F={parsed['female_percent']}%/M={parsed['male_percent']}% "
                            f"watch={parsed['avg_watch_seconds']}s full={parsed['avg_watch_percent']}% "
                            f"FYP={parsed['for_you_percent']}%",
                        )
                    else:
                        sc = payload.get("status_code") if isinstance(payload, dict) else None
                        _log("ANALYTICS", f"[{idx}/{total}] {aweme_id}: skipped (HTTP={st_code}, status_code={sc})")

                    if idx < total:
                        time.sleep(0.22)
            finally:
                if ctx is not None:
                    try:
                        ctx.close()
                    except Exception:
                        pass

            _log("DONE", f"Step-2 TikTok Studio Analytics complete: enriched {len(results)}/{len(targets)} video(s).")
            return _finish(posts=results)
    except Exception as exc:
        _log("ERROR", f"Unexpected error in Step-2 TikTok analytics: {exc}")
        return _finish(posts=[], error=str(exc))


if __name__ == "__main__":
    sys.exit(main())
