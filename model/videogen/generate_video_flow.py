#!/usr/bin/env python3
"""Generates one video with Google Flow (https://flow.google.com/) via browser.

Google Flow operates on an AI-credit quota separate from the Gemini web app's
daily video cap. Running this worker alongside generate_video_gemini.py lets
QuantumSocial combine both quotas (sequential failover or weighted split).

Browser strategy (reuses the same signed-in Google profile as Gemini so no
second login is required when system Chrome is already open):
1. system Chrome with the user's DEFAULT profile (~/.config/google-chrome):
   reuses the existing Google session when Chrome is closed;
2. fallback: system Chrome with the shared dedicated profile at
   ~/.cache/quantumsocial/gemini-profile (already signed into the user's
   Google account from Gemini; VideoGeneratorRouter stops the other worker
   before switching so the profile lock never collides);
3. last resort: Playwright's bundled Chromium with the same dedicated profile.

Live Google Flow (flow.google.com) workflow verified end-to-end:
- Open https://flow.google.com/ (or resume a project URL when continuing).
- Dismiss cookie banner ("J'ai compris" / "Understood"), click "Create with
  Google Flow" if redirected to /about, wait for login if signed out.
- Click "Nouveau projet" / "New project" (for fresh runs) and dismiss any
  "What's new" onboarding modal ("Commencer" / "Get started").
- Close the right Flow Agent side panel and toggle "Agent Flow" / "Flow Agent"
  OFF so the direct generation bar is active.
- Open the settings popover ("Déclencheur des paramètres" / Settings trigger):
    * Select "Vidéo" / "Video"
    * Select "Images" / "Frames" (1 image) or "Ingrédients" / "Ingredients"
      (0 or 2+ images)
    * Select aspect ratio "9:16" or "16:9"
    * Select preferred model (e.g. "Omni 1.2 Flash", "Veo 3.1 - Lite")
    * Select outputs per prompt ("x1" by default to minimize credit burn)
- Attach input image(s) via "Début"/"Start" (Frames mode) or "+" (Ingredients
  mode) -> "Importer un..."/"Upload" -> accept one-time upload rights modal
  ("J'accepte"/"I agree") -> click "Ajouter au prompt"/"Add to prompt".
- Fill the ProseMirror prompt textbox and click the submit button.
- Wait for a new generated video card ("play_circle") on the project grid
  (resetting stall clock while progress % badges like "33 %" are visible).
- Open the new video card, click Download ("Télécharger le contenu multimédia")
  -> "720p" ("Taille d'origine" / "Original size"), and capture the MP4 blob
  directly via gemini_downloads.install_video_capture (avoiding Chrome's native
  download UI crash) with Playwright download fallback.

Prints a single JSON line to stdout per request:
    {"video": <path|null>, "error": <str|null>, "rejected": <bool>,
     "retryable": <bool>, "browserLost": <bool>, "conversationUrl": <str|null>,
     "promptSubmitted": <bool>, "quotaExceeded": <bool>}
Diagnostics are written to stderr and /tmp/quantumsocial/flow_*.log.
"""
import base64
import hashlib
import json
import os
import re
import sys
import time
import uuid

from gemini_downloads import install_video_capture
from quota_reset_parser import extract_quota_context, parse_quota_reset

# Reuse QuantumSocial's dedicated Google profile so users already signed into
# Gemini are automatically signed into Google Flow without a second login.
PROFILE_DIR = os.path.expanduser("~/.cache/quantumsocial/gemini-profile")
SYSTEM_CHROME_PROFILE = os.path.expanduser("~/.config/google-chrome")
DEFAULT_FLOW_URL = "https://flow.google.com/"

LOGGED_OUT_MARKERS = ("Sign in", "Sign in with Google", "Log in", "Connexion", "Se connecter",
                      "Se connecter avec Google", "Connexion avec Google")
LOGIN_WAIT_TIMEOUT_S = 300
LOGIN_POLL_INTERVAL_S = 2

QUOTA_MARKERS = (
    "reached your usage limit",
    "you've reached your usage limit",
    "usage limit reached",
    "out of credits",
    "no credits remaining",
    "not enough credits",
    "insufficient credits",
    "no more credits",
    "no credits left",
    "daily credit limit",
    "monthly credit limit",
    "reached your daily limit",
    "daily generation limit",
    "limit reached",
    "crédits insuffisants",
    "plus de crédits",
    "limite d'utilisation",
    "limite quotidienne",
    "aucun crédit restant",
    "upgrade to get more credits",
    "top up credits",
    "passer à une offre supérieure pour obtenir plus de crédits",
)

# Note: do NOT match bare "0 credits" / "0 crédits" because Flow displays
# generation cost as "0 crédits" on free/Ultra-discounted models! Only match
# explicit remaining-balance exhaustion with a non-digit boundary.
ZERO_REMAINING_RE = re.compile(
    r"(?<!\d)0\s+(?:ai\s+)?(?:credits?\s+(?:remaining|left)|crédits?\s+restants?)\b",
    re.IGNORECASE,
)

CAPACITY_MARKERS = (
    "unusually high traffic",
    "at full capacity",
    "high traffic right now",
    "high demand",
    "temporarily overloaded",
    "servers are busy",
    "please try again in a few moments",
    "try again later",
    "trafic inhabituellement élevé",
    "à pleine capacité",
    "serveurs sont surchargés",
    "temporairement indisponible",
)

VERIFY_RESET = "Reopen the composer after verification."
UNSUPPORTED_REFERENCE = "Google Flow does not support reference photos of minors."
REFERENCE_FAILURE_MARKERS = (
    "doesn't support uploading or referencing photos of minors",
    "does not support uploading or referencing photos of minors",
    "ne permet pas d'importer ni de référencer des photos de mineurs",
    "ne prend pas en charge l'importation de photos de mineurs",
    "ne permet pas d'importer des photos de mineurs",
    "can't upload photos of minors",
    "doesn't support photos of minors",
)

AUDIO_FAILURE_ERROR = "Google Flow audio generation failed."
AUDIO_FAILURE_MARKERS = (
    "audio generation failed",
    "failed to generate audio",
    "échec de la génération de l'audio",
    "échec de la génération de l’audio",
)

REJECTION_MARKERS = AUDIO_FAILURE_MARKERS + (
    "violates",
    "might violate",
    "may violate",
    "could violate",
    "against our policy",
    "safety policy",
    "content policy",
    "usage policy",
    "couldn't generate",
    "could not generate",
    "failed to generate",
    "unable to generate",
    "can't generate",
    "cannot generate",
    "blocked by safety",
    "result was blocked",
    "prominent person",
    "prominent people",
    "real people",
    "public figures",
    "try another prompt",
    "try a different prompt",
    "try with another prompt",
    "will be refunded",
    "unsafe content",
    "contraire à",
    "enfreindre nos règles",
    "pourrait enfreindre",
    "règles de sécurité",
    "impossible de générer",
    "échec de la génération",
    "essayer avec un autre prompt",
    "essayez une autre invite",
    "vous sera remboursée",
)

PROGRESS_MARKERS = (
    "generating",
    "queued",
    "in queue",
    "rendering",
    "processing",
    "creating video",
    "génération en cours",
    "en file d'attente",
    "traitement",
)

# Match both English "42%" and French "42 %" (including "0 %" and "100 %").
PERCENT_RE = re.compile(r"\b(?:100|\d{1,2})\s?%")
# Real Flow tile progress badges appear on their own line ("42%", "42 %"),
# never embedded inside a prose prompt sentence like "Clean top 18% margin".
PERCENT_BADGE_RE = re.compile(r"(?m)^\s*(?:100|\d{1,2})\s?%\s*$")

IMPERATIVE_PREFIX_RE = re.compile(
    r"^\s*(?:generate\s+(?:a\s+)?video\s*[:\-–—]\s*|create\s+(?:a\s+)?video\s*[:\-–—]\s*)",
    re.IGNORECASE,
)

CREATE_ENTRY_NAMES = (
    "Create with Google Flow",
    "Créer avec Google Flow",
    "Create with Flow",
    "Créer avec Flow",
)

NEW_PROJECT_NAMES = (
    "Nouveau projet",
    "New project",
)

COOKIE_ACCEPT_NAMES = ("J'ai compris", "Understood", "Got it")
CONSENT_ACCEPT_NAMES = ("J'accepte", "I agree", "Accept", "Agree")
ADD_TO_PROMPT_NAMES = ("Ajouter au prompt", "Add to prompt", "Use image", "Utiliser")
UPLOAD_MEDIA_NAMES = (
    "Importer un élément multimédia",
    "Importer un",
    "Upload media",
    "Upload image",
    "Upload",
)
START_FRAME_NAMES = ("Début", "Start", "First frame", "Première image")
END_FRAME_NAMES = ("Fin", "End", "Last frame", "Dernière image")
EXTEND_MENU_NAMES = ("Prolonger", "Extend")
TOTAL_DURATION_RE = re.compile(
    r"(?:Durée totale|Total duration)\s*[:：]?\s*(\d{2}):(\d{2})(?::(\d{2}))?",
    re.IGNORECASE,
)

LOG_DIR = "/tmp/quantumsocial"
LOG_PATH = os.path.join(LOG_DIR, time.strftime("flow_%Y%m%d_%H%M%S.log"))
CHROME_LOG_PATH = LOG_PATH[:-4] + "_chrome.log"

_SYSTEM_PROFILE_IN_USE = False


def _log(message):
    try:
        os.makedirs(LOG_DIR, exist_ok=True)
        with open(LOG_PATH, "a", encoding="utf-8") as handle:
            handle.write(time.strftime("%H:%M:%S ") + message + "\n")
    except OSError:
        pass


def _dump_state(page, tag):
    """Best-effort forensic dump next to the log: screenshot + page text."""
    base = LOG_PATH[:-4] + "_" + tag + "_" + uuid.uuid4().hex[:8]
    try:
        _log(f"dump[{tag}]: url={page.url}")
    except Exception:
        pass
    try:
        page.screenshot(path=base + ".png", full_page=False, timeout=5000)
    except Exception:
        pass
    try:
        text = page.locator("body").inner_text(timeout=3000)
        with open(base + ".txt", "w", encoding="utf-8") as handle:
            handle.write(text[:20000])
    except Exception:
        pass


def _respond(result):
    sys.stdout.write(json.dumps(result) + "\n")
    sys.stdout.flush()


def _is_target_closed_error(exc):
    msg = str(exc).lower()
    return any(tok in msg for tok in (
        "target closed",
        "target page, context or browser has been closed",
        "browser has been closed",
        "context has been closed",
        "connection closed",
        "crashed",
    ))


def _recover_page(context):
    try:
        for p in list(context.pages):
            if not p.is_closed():
                return p
        return context.new_page()
    except Exception:
        return None


def _detect_aspect_ratio(prompt, settings):
    """Return '9:16' (portrait) or '16:9' (landscape) from settings or prompt."""
    fmt = str((settings or {}).get("videoFormatLabel") or "").lower()
    combined = f"{fmt}\n{prompt or ''}".lower()
    if any(tok in combined for tok in ("9:16", "vertical", "portrait", "tiktok", "shorts", "reels")):
        return "9:16"
    if any(tok in combined for tok in ("16:9", "horizontal", "landscape", "widescreen")):
        return "16:9"
    return "9:16"


def _desired_generation_mode(image_paths, settings=None):
    """Map input images + imageInputMode setting to Google Flow's generation mode.

    Modes returned:
      - 'text_to_video'        (0 images)
      - 'ingredients_to_video' (Ingrédients: 1+ subject/product reference images,
                                does NOT lock Frame 0 to a white cutout)
      - 'frames_to_video'      (Images / Début: 1 composed starting frame)
      - 'start_end_frames'     (Images / Début + Fin: 2 keyframe transition)
    """
    valid = [p for p in (image_paths or []) if p and os.path.isfile(p)]
    if not valid:
        return "text_to_video"

    pref = str((settings or {}).get("imageInputMode") or "auto").strip().lower()
    if pref in ("ingredients", "subject_reference"):
        return "ingredients_to_video"
    if pref in ("start_end_frames", "start_end"):
        return "start_end_frames" if len(valid) >= 2 else "frames_to_video"
    if pref in ("frames", "composed_start_frame"):
        return "frames_to_video"

    # Auto mode: composed scenes (generation_source.png / step1_last_frame.png / start_frame)
    # use Frames (Début) even if a secondary reference image was appended; raw product cutouts
    # or multi-product inputs use Ingrédients so Frame 0 starts cleanly in-scene instead of on a white cutout!
    first_base = os.path.basename(valid[0]).lower()
    if any(tok in first_base for tok in ("generation_source", "last_frame", "start_frame")):
        return "frames_to_video"
    return "ingredients_to_video"


def _parse_total_duration_seconds(text):
    """Parse Flow's 'Durée totale : HH:MM:SS' or 'MM:SS:FF' indicator into seconds."""
    m = TOTAL_DURATION_RE.search(text or "")
    if not m:
        return None
    a, b, c = int(m.group(1)), int(m.group(2)), int(m.group(3)) if m.group(3) else 0
    # Flow displays MM:SS:FF (e.g. 00:08:00 = 8.0s, 00:14:00 = 14.0s)
    return a * 60 + b + (c / 100.0)


def _omni_slider_value_for_duration(duration_sec):
    """Map target seconds (3..15) to Omni 1.2 Flash slider value (0..12)."""
    sec = max(3, min(15, int(duration_sec)))
    return sec - 3


def _veo_lite_duration_label(duration_sec):
    """Snap target seconds to Veo 3.1 - Lite's supported radio buttons (4 s / 6 s / 8 s)."""
    sec = int(duration_sec)
    if sec <= 5:
        return "4 s"
    if sec <= 7:
        return "6 s"
    return "8 s"


def _clean_prompt_for_flow(prompt):
    """Strip Gemini chat imperative prefix if present; Flow is already a video box."""
    text = (prompt or "").strip()
    cleaned = IMPERATIVE_PREFIX_RE.sub("", text).strip()
    return cleaned or text


def _prompt_variant(prompt, attempt):
    base = prompt.strip()
    if attempt <= 0:
        return base
    if attempt % 2 == 1:
        return base[:-1] if base.endswith(".") else base + "."
    return base + " "


def _quota_in(text):
    low = (text or "").lower()
    for marker in QUOTA_MARKERS:
        if marker in low:
            return marker
    if ZERO_REMAINING_RE.search(text or ""):
        return "0 credits remaining"
    return None


def _capacity_in(text):
    low = (text or "").lower()
    for marker in CAPACITY_MARKERS:
        if marker in low:
            return marker
    return None


def _rejection_in(text, prior_text=""):
    low = (text or "").lower()
    prior = (prior_text or "").lower()
    for marker in REJECTION_MARKERS:
        if marker in low and low.count(marker) > prior.count(marker):
            return marker
    return None


def _strip_prompt_echo(text, prompt=""):
    """Remove lines in Flow's chat body that merely echo the user's submitted prompt."""
    raw = text or ""
    if not prompt:
        return raw
    norm_prompt = " ".join(prompt.split()).strip().lower()
    if not norm_prompt:
        return raw
    prefix_probe = norm_prompt[:40] if len(norm_prompt) >= 40 else norm_prompt
    kept_lines = []
    for line in raw.splitlines():
        norm_line = " ".join(line.split()).strip().lower()
        if not norm_line:
            continue
        if norm_line == norm_prompt or (len(prefix_probe) >= 24 and norm_line.startswith(prefix_probe)):
            continue
        if len(norm_prompt) >= 24 and norm_prompt in norm_line:
            continue
        kept_lines.append(line)
    return "\n".join(kept_lines)


def _has_progress_indicator(text, prompt=""):
    cleaned = _strip_prompt_echo(text, prompt)
    low = cleaned.lower()
    if any(marker in low for marker in PROGRESS_MARKERS):
        return True
    return PERCENT_BADGE_RE.search(cleaned) is not None


def _is_valid_video_bytes(data):
    if not data or len(data) < 1024:
        return False
    is_mp4 = len(data) >= 8 and data[4:8] == b"ftyp"
    is_webm = len(data) >= 4 and data[:4] == b"\x1aE\xdf\xa3"
    return is_mp4 or is_webm


def _normalize_flow_url(raw_url):
    url = (raw_url or "").strip()
    if not url or "labs.google/fx/tools/flow" in url:
        return DEFAULT_FLOW_URL
    return url


def _launch_context(playwright, use_system_profile):
    """Tries system Chrome + default profile, then Chrome + shared dedicated
    Google profile, then bundled Chromium. Returns (context, note, error)."""
    base_kwargs = {
        "headless": False,
        "viewport": {"width": 1400, "height": 900},
        "accept_downloads": True,
        "ignore_default_args": ["--enable-automation"],
        "args": [
            "--disable-blink-features=AutomationControlled",
            "--no-first-run",
            "--no-default-browser-check",
            "--disable-gpu",
            "--disable-gpu-compositing",
            "--disable-accelerated-video-decode",
            "--disable-accelerated-2d-canvas",
            "--enable-logging",
            f"--log-file={CHROME_LOG_PATH}",
        ],
    }
    attempts = []
    if (use_system_profile and not _SYSTEM_PROFILE_IN_USE
            and os.path.isdir(SYSTEM_CHROME_PROFILE)):
        attempts.append((SYSTEM_CHROME_PROFILE, "chrome",
                         "system Chrome with the default profile"))
    attempts.append((PROFILE_DIR, "chrome", "system Chrome, shared Google profile"))
    attempts.append((PROFILE_DIR, None, "bundled Chromium, shared Google profile"))

    errors = []
    for user_dir, channel, note in attempts:
        kwargs = dict(base_kwargs)
        if channel:
            kwargs["channel"] = channel
        try:
            os.makedirs(user_dir, exist_ok=True)
            context = playwright.chromium.launch_persistent_context(user_dir, **kwargs)
            _log(f"launched: {note}")
            return context, note, None
        except Exception as exc:  # noqa: BLE001
            _log(f"launch failed: {note}: {exc}")
            errors.append(f"{note}: {exc}")
            if user_dir == SYSTEM_CHROME_PROFILE and (
                "existing browser session" in str(exc)
                or "session de navigateur existante" in str(exc)
            ):
                globals()["_SYSTEM_PROFILE_IN_USE"] = True
                _log("launch: default Chrome profile is in use — skipping it")
    return None, None, " | ".join(errors)


def _body_text(page):
    try:
        return page.locator("body").inner_text(timeout=3000)
    except Exception:
        return ""


def _find_visible_button(page, names):
    for name in names:
        pattern = re.compile(re.escape(name), re.IGNORECASE)
        for role in ("button", "link", "menuitem", "radio", "option"):
            try:
                loc = page.get_by_role(role, name=pattern)
                for i in range(min(loc.count(), 4)):
                    cand = loc.nth(i)
                    if cand.is_visible(timeout=250):
                        return cand
            except Exception:
                continue
        try:
            loc = page.get_by_text(pattern)
            for i in range(min(loc.count(), 4)):
                cand = loc.nth(i)
                if cand.is_visible(timeout=250):
                    return cand
        except Exception:
            continue
    return None


def _dismiss_popups(page):
    """Dismiss cookie banners and 'What's new' onboarding dialogs."""
    # Cookie banner ("J'ai compris" / "Understood")
    cookie_btn = _find_visible_button(page, COOKIE_ACCEPT_NAMES)
    if cookie_btn is not None:
        try:
            cookie_btn.click(timeout=2000)
            time.sleep(0.3)
        except Exception:
            pass

    # Onboarding / changelog modal ("Commencer" / "Get started")
    for _ in range(5):
        start_btn = _find_visible_button(page, ("Commencer", "Get started"))
        if start_btn is None:
            break
        try:
            if not start_btn.is_disabled():
                start_btn.click(timeout=3000)
                _log("dismissed Flow onboarding modal")
                time.sleep(1.0)
                break
            # Advance modal slide via arrow_forward button inside dialog
            adv = page.locator(
                '[role="dialog"] button:has-text("arrow_forward"), '
                'mat-dialog-container button:has-text("arrow_forward"), '
                '.cdk-overlay-pane button:has-text("arrow_forward")'
            )
            clicked = False
            for i in range(min(adv.count(), 4)):
                b = adv.nth(i)
                if b.is_visible(timeout=250) and not b.is_disabled():
                    b.click(timeout=2000)
                    clicked = True
                    time.sleep(0.8)
                    break
            if not clicked:
                page.keyboard.press("Escape")
                time.sleep(0.6)
                break
        except Exception:
            try:
                page.keyboard.press("Escape")
            except Exception:
                pass
            break


def _find_prompt_editor(page):
    selectors = (
        'div[role="textbox"].ProseMirror',
        'div[role="textbox"][contenteditable="true"]',
        '[contenteditable="true"][role="textbox"]',
        'textarea',
    )
    for sel in selectors:
        try:
            loc = page.locator(sel)
            count = loc.count()
            # Prefer the LAST visible textbox (bottom generation bar rather than side panels)
            for idx in range(count - 1, -1, -1):
                cand = loc.nth(idx)
                if cand.is_visible(timeout=300):
                    return cand
        except Exception:
            continue
    return None


def _login_in_progress(page):
    try:
        url = (page.url or "").lower()
    except Exception:
        url = ""
    if url.startswith(("https://accounts.google.com/", "https://myaccount.google.com/")):
        return True
    try:
        labels = re.compile(r"^(" + "|".join(map(re.escape, LOGGED_OUT_MARKERS)) + r")$", re.I)
        for role in ("button", "link"):
            if page.get_by_role(role, name=labels).first.is_visible() is True:
                return not _find_visible_button(page, NEW_PROJECT_NAMES)
    except Exception:
        pass
    return False


class _FlowStop(Exception):
    """Stop a single request without consuming another creative attempt."""


class _FlowRequest:
    """One synchronous worker request. Only an opted-in caller receives events."""

    def __init__(self, control_dir=None):
        self.control_dir = control_dir
        self.paused = 0.0
        self.upload_round = 1
        self.submitted = False
        self.pending_path = None
        self.download_path = None
        self.download_key = None

    def before_submit(self):
        self.check_stop()
        if self.pending_path and not self.submitted:
            # Persist the handoff before the click. A crash or uncertain click
            # must not turn a resumed attempt into a second purchase.
            with open(self.pending_path, "x", encoding="utf-8") as handle:
                handle.write("Check the existing Flow project before retrying.\n")
        self.submitted = True

    def confirmed(self):
        self.submitted = False
        if self.pending_path and os.path.isfile(self.pending_path):
            os.remove(self.pending_path)

    def event(self, kind, message=""):
        if message:
            _log(message)
        if self.control_dir:
            _respond({"workerEvent": kind, "message": message})

    def check_stop(self):
        if self.control_dir and not os.path.isdir(self.control_dir):
            raise _FlowStop("Stopped by user.")


# The worker handles one line at a time. Reset all request state between lines.
_run = _FlowRequest()


def _active_time():
    return time.monotonic() - _run.paused


def _challenge(page):
    # Exclude invisible badges. Never interact with or solve a challenge.
    try:
        visible = page.locator(
            'iframe[src*="recaptcha"][src*="bframe"]:visible, '
            'iframe[src*="recaptcha"][src*="anchor"][width="304"]:visible, '
            'iframe[src*="hcaptcha"]:visible, #captcha-form:visible, '
            'input[name="captcha"]:visible, [role="dialog"]:visible:has-text("verify you are human"), '
            '[role="dialog"]:visible:has-text("confirmez que vous êtes un humain"), '
            'iframe[title*="recaptcha" i][src*="challenge"]:visible'
        ).count()
        if isinstance(visible, int) and visible > 0:
            return "CAPTCHA"
    except Exception:
        pass
    if _login_in_progress(page):
        return "login"
    return ""


def _wait_for_verification(page):
    _run.check_stop()
    reason = _challenge(page)
    if not reason:
        return False
    started = time.monotonic()
    previous = None
    while reason:
        _run.check_stop()
        if not _run.control_dir and time.monotonic() - started >= LOGIN_WAIT_TIMEOUT_S:
            raise _FlowStop("Timed out waiting for Google Flow verification.")
        message = ""
        if reason != previous:
            message = (f"Google Flow paused for {reason}. Complete verification in the browser. "
                       "This step will resume automatically.")
            try:
                page.bring_to_front()
            except Exception:
                pass
        _run.event("waiting", message)
        previous = reason
        time.sleep(LOGIN_POLL_INTERVAL_S)
        reason = _challenge(page)
    _run.check_stop()
    _run.paused += time.monotonic() - started
    _run.event("resumed", "Google Flow verification cleared. Resuming the current step.")
    return True


def _ensure_direct_generation_bar(page):
    """Close Flow Agent side panel and toggle Agent Flow OFF for direct generation."""
    # Close right agent side panel if open
    try:
        close_right = page.locator('button:has-text("right_panel_close")')
        if close_right.count() > 0 and close_right.first.is_visible(timeout=400):
            close_right.first.click(timeout=3000)
            _log("closed Flow Agent side panel")
            time.sleep(0.8)
    except Exception:
        pass

    # Toggle Agent Flow switch OFF if currently pressed
    try:
        agent_btn = page.locator(
            'button[aria-label*="Agent Flow" i], button[aria-label*="Flow Agent" i]'
        )
        if agent_btn.count() > 0 and agent_btn.first.is_visible(timeout=400):
            if agent_btn.first.get_attribute("aria-pressed") == "true":
                agent_btn.first.click(timeout=3000)
                _log("toggled Flow Agent OFF for direct generation mode")
                time.sleep(0.8)
    except Exception:
        pass


def _enter_project_workspace(page, chat_mode, conversation_url, flow_url):
    target_url = (conversation_url or "").strip() if chat_mode == "conversation" else ""
    if not target_url:
        target_url = _normalize_flow_url(flow_url)
    try:
        _log(f"navigating to {target_url}")
        page.goto(target_url, wait_until="domcontentloaded", timeout=45000)
        time.sleep(2.5)
    except Exception as exc:
        return f"Could not open Google Flow ({target_url}): {exc}"

    deadline = _active_time() + 35
    clicked_create_about = False
    clicked_new_project = False
    opened_projects = False

    while _active_time() < deadline:
        if _wait_for_verification(page):
            clicked_new_project = opened_projects = clicked_create_about = False
            continue
        _dismiss_popups(page)
        url = (page.url or "").lower()

        # If redirected to /about marketing page, click "Create with Google Flow"
        if "/about" in url and not clicked_create_about:
            create_btn = _find_visible_button(page, CREATE_ENTRY_NAMES)
            if create_btn is not None:
                try:
                    _log("clicking 'Create with Google Flow' on /about page")
                    create_btn.click(timeout=8000)
                    clicked_create_about = True
                    time.sleep(3.0)
                    continue
                except Exception as exc:
                    _log(f"Create with Google Flow click warning: {exc}")

        # If on dashboard (not yet inside /project/<id>), click "Nouveau projet" / "New project"
        if "/project/" not in url and not clicked_new_project:
            new_btn = _find_visible_button(page, NEW_PROJECT_NAMES)
            if new_btn is not None:
                try:
                    _log("clicking New project on Google Flow dashboard")
                    new_btn.click(timeout=8000)
                    clicked_new_project = True
                    time.sleep(3.0)
                    continue
                except Exception as exc:
                    _log(f"New project click warning: {exc}")
            elif not opened_projects and "/about" not in url:
                # Flow can land on Quick Flows. Its generic prompt box lacks
                # frame controls, and New project lives on the Projects tab.
                projects = _find_visible_button(page, ("Projets", "Projects"))
                if projects is not None:
                    try:
                        projects.click(timeout=4000)
                        opened_projects = True
                        _log("opened Projects on the Flow dashboard")
                        time.sleep(0.8)
                        continue
                    except Exception as exc:
                        _log(f"Projects tab click warning: {exc}")

        if "/edit/" in url:
            _dismiss_popups(page)
            if (_find_prompt_editor(page)
                    or page.locator('button[aria-label="Ajouter un extrait"], button[aria-label*="Add clip" i]').count() > 0):
                _log(f"Flow edit timeline ready: {page.url}")
                return None

        if "/project/" in url:
            _dismiss_popups(page)
            _ensure_direct_generation_bar(page)
            if _find_prompt_editor(page):
                _log(f"Flow workspace ready: {page.url}")
                return None

        time.sleep(0.8)

    if _quota_in(_body_text(page)):
        return None
    _dump_state(page, "no_editor")
    return "Google Flow prompt editor did not appear (UI may have changed or account may not have Flow access)."


def _select_direct_command(page, mode):
    """Flow's full-page chat starts in Agent mode. Choose a direct job for this prompt only."""
    if "/chat/" not in page.url:
        return True
    command = "/animate" if mode in ("frames_to_video", "start_end_frames") else "/video"
    try:
        # A retry may leave the previous command and attachments in the composer.
        remove = page.locator(
            'button[aria-label="Supprimer la commande"], button[aria-label="Remove command" i]'
        ).first
        if remove.is_visible():
            remove.click(timeout=3000)
        editor = _find_prompt_editor(page)
        if editor is None:
            return False
        editor.click(timeout=3000)
        page.keyboard.press("Control+A")
        page.keyboard.press("Backspace")
        page.keyboard.type("/")
        page.locator(f'button:has-text("{command}")').first.click(timeout=5000)
        page.locator(
            'button[aria-label="Déclencheur des paramètres"], button[aria-label*="Settings trigger" i]'
        ).first.wait_for(state="visible", timeout=5000)
        _log(f"selected Flow direct command {command}")
        return True
    except Exception as exc:
        _log(f"Flow direct command {command} unavailable: {exc}")
        return False


def _open_settings_popover(page):
    triggers = (
        'button[aria-label="Déclencheur des paramètres"]',
        'button[aria-label*="Settings trigger" i]',
        'button[aria-label*="paramètres" i]',
        'button[aria-label*="Settings" i]',
    )
    for sel in triggers:
        try:
            loc = page.locator(sel)
            # Pick the bottom-bar settings pill (y > 600)
            for idx in range(loc.count() - 1, -1, -1):
                cand = loc.nth(idx)
                if not cand.is_visible(timeout=250):
                    continue
                box = cand.bounding_box()
                if box and box["y"] > 600:
                    pill_text = (cand.inner_text() or "").strip().replace("\n", " ")
                    _log(f"opening Flow settings popover (pill={pill_text!r})")
                    cand.click(timeout=4000)
                    time.sleep(0.6)
                    return True
        except Exception:
            continue
    return False


# Credit-cost indicator inside the Flow settings popover, e.g.:
#   "La génération utilisera 12 crédits" / "This generation will use 5 credits" / "0 crédits"
CREDITS_COST_RE = re.compile(
    r"(?:utilisera|will\s+use|uses?)\s+(\d+)\s*(?:ai\s+)?cr[eé]dits?",
    re.IGNORECASE,
)


def _parse_generation_credits_cost(text):
    """Parse Flow's displayed per-generation credit cost (e.g. 0, 4, 5, 12) or None."""
    m = CREDITS_COST_RE.search(text or "")
    return int(m.group(1)) if m else None


def _effective_veo_lite_duration(mode, target_duration, has_images):
    """Veo 3.1 - Lite only allows Ingredients with 8s duration (4s/6s disable the chip)."""
    if mode == "ingredients_to_video" and has_images:
        return 8
    return target_duration


def _configure_video_settings(page, mode, aspect_ratio, settings, has_images=False):
    """Configure Video mode, Frames/Ingredients, 9:16/16:9, model, resolution, duration, and x1 count.
    Returns (ok, credits_cost_or_none)."""
    veo_model = str((settings or {}).get("veoModel") or "").strip()
    resolution = str((settings or {}).get("resolution") or "720p").strip().lower()
    outputs_per_prompt = max(1, min(4, int((settings or {}).get("outputsPerPrompt") or 1)))
    target_duration = int((settings or {}).get("durationSec") or 0)
    credits_cost = None

    if not _open_settings_popover(page):
        _log("warning: could not open Flow settings popover")
        return False, None

    try:
        # 1. Select Vidéo / Video radio
        vid_radio = page.locator(
            'button[role="radio"]:has-text("Vidéo"), button[role="radio"]:has-text("Video")'
        ).first
        if vid_radio.count() > 0 and vid_radio.is_visible(timeout=1500):
            if vid_radio.get_attribute("aria-checked") != "true":
                vid_radio.click(timeout=3000)
                time.sleep(0.5)
                _log("selected Flow Video radio")

        # 2. Select Frames ("Images") for composed start / start+end frames,
        #    or Ingredients ("Ingrédients") for product/subject references or text-only
        if mode in ("frames_to_video", "start_end_frames"):
            mode_radio = page.locator(
                'button[role="radio"]:has-text("crop_free"), '
                'button[role="radio"]:has-text("Frames"), '
                'button[role="radio"]:has-text("Images")'
            ).first
        else:
            mode_radio = page.locator(
                'button[role="radio"]:has-text("chrome_extension"), '
                'button[role="radio"]:has-text("Ingrédients"), '
                'button[role="radio"]:has-text("Ingredients")'
            ).first
        if mode_radio.count() > 0 and mode_radio.is_visible(timeout=1000):
            if mode_radio.get_attribute("aria-checked") != "true":
                mode_radio.click(timeout=3000)
                time.sleep(0.4)
                _log(f"selected Flow video mode: {mode}")

        # 3. Select aspect ratio (9:16 or 16:9)
        ar_radio = page.locator(f'button[role="radio"]:has-text("{aspect_ratio}")').first
        if ar_radio.count() > 0 and ar_radio.is_visible(timeout=1000):
            if ar_radio.get_attribute("aria-checked") != "true":
                ar_radio.click(timeout=3000)
                time.sleep(0.3)
                _log(f"selected Flow aspect ratio: {aspect_ratio}")

        # 4. Select preferred video model if configured (match exact variant so
        #    "Veo 3.1 - Lite" never accidentally picks "[Lower Priority]" and vice versa!)
        if veo_model:
            mod_btn = page.locator(
                'button[aria-label*="modèles" i], button[aria-label*="model" i]'
            ).first
            if mod_btn.count() > 0 and mod_btn.is_visible(timeout=1000):
                cur_text = (mod_btn.inner_text() or "").strip()
                want_low = "lower priority" in veo_model.lower()
                already_matches = (
                    veo_model.lower() in cur_text.lower()
                    and (("lower priority" in cur_text.lower()) == want_low)
                )
                if not already_matches:
                    mod_btn.click(timeout=3000)
                    time.sleep(0.5)
                    chosen_opt = None
                    menu_items = page.locator('button[role="menuitem"]')
                    for idx in range(menu_items.count()):
                        cand = menu_items.nth(idx)
                        try:
                            if not cand.is_visible(timeout=200):
                                continue
                            txt = (cand.inner_text() or "").strip()
                            if veo_model.lower() in txt.lower() and (("lower priority" in txt.lower()) == want_low):
                                chosen_opt = cand
                                break
                        except Exception:
                            pass
                    if chosen_opt is not None:
                        chosen_opt.click(timeout=3000)
                        time.sleep(0.4)
                        _log(f"selected Flow model: {veo_model}")
                    else:
                        page.keyboard.press("Escape")
                        time.sleep(0.3)

        # 4b. Select resolution when available (e.g. Omni 1.2 Flash 360p vs 720p)
        if resolution in ("360p", "720p"):
            res_radio = page.locator(f'.cdk-overlay-pane button[role="radio"]:has-text("{resolution}")').first
            if res_radio.count() > 0 and res_radio.is_visible(timeout=500):
                if res_radio.get_attribute("aria-checked") != "true":
                    res_radio.click(timeout=3000)
                    time.sleep(0.3)
                    _log(f"selected Flow resolution: {resolution}")

        # 5. Select clip duration if requested (Omni 1.2 Flash 3..15s slider OR Veo 3.1 - Lite 4/6/8s radios)
        if target_duration > 0:
            slider = page.locator('input[type="range"]').first
            if slider.count() > 0 and slider.is_visible(timeout=600):
                s_val = _omni_slider_value_for_duration(target_duration)
                try:
                    slider.fill(str(s_val))
                    time.sleep(0.3)
                    _log(f"configured Flow duration slider={s_val} (~{s_val + 3}s)")
                except Exception as exc:
                    _log(f"duration slider warning: {exc}")
            else:
                eff_dur = _effective_veo_lite_duration(mode, target_duration, has_images)
                if eff_dur != target_duration:
                    _log(f"Veo 3.1 Ingredients requires 8s duration — auto-selecting {eff_dur}s (requested {target_duration}s)")
                dur_label = _veo_lite_duration_label(eff_dur)
                dur_radio = page.locator(f'button[role="radio"]:has-text("{dur_label}")').first
                if dur_radio.count() > 0 and dur_radio.is_visible(timeout=600):
                    if dur_radio.get_attribute("aria-checked") != "true":
                        dur_radio.click(timeout=3000)
                        time.sleep(0.3)
                        _log(f"configured Flow duration radio: {dur_label}")

        # 6. Select outputs per prompt (x1 minimizes credit usage!)
        out_radio = page.locator(
            f'button[role="radio"]:has-text("x{outputs_per_prompt}")'
        ).first
        if out_radio.count() > 0 and out_radio.is_visible(timeout=1000):
            if out_radio.get_attribute("aria-checked") != "true":
                out_radio.click(timeout=3000)
                time.sleep(0.3)
                _log(f"selected Flow outputs count: x{outputs_per_prompt}")

        # 7. Capture displayed credit cost for Production Learning telemetry
        try:
            pane_text = page.locator('.cdk-overlay-pane').inner_text(timeout=800)
            credits_cost = _parse_generation_credits_cost(pane_text)
            if credits_cost is not None:
                _log(f"Flow estimated generation cost: {credits_cost} credits")
        except Exception:
            pass
    finally:
        try:
            page.keyboard.press("Escape")
            time.sleep(0.4)
        except Exception:
            pass
    return True, credits_cost


def _accept_upload_consent_if_present(page):
    """Accept Google Flow's one-time 'Droits d'utilisation de cette image' modal."""
    btn = _find_visible_button(page, CONSENT_ACCEPT_NAMES)
    if btn is not None:
        try:
            _log(f"accepting upload rights dialog ({btn.inner_text().strip()})")
            btn.click(timeout=4000)
            time.sleep(1.5)
            return True
        except Exception:
            pass
    return False


def _attach_single_image_via_picker(page, img_path, open_picker_fn):
    """Open Flow's media picker, upload img_path, wait for upload, and click 'Ajouter au prompt'."""
    img_name = os.path.basename(img_path)
    if not open_picker_fn():
        return False, "Could not open Google Flow media picker."

    time.sleep(0.8)
    upload_btn = _find_visible_button(page, UPLOAD_MEDIA_NAMES)
    if upload_btn is None:
        _dump_state(page, "no_upload_btn")
        return False, "Could not find upload button inside Google Flow media picker."

    prior = _body_text(page).lower().replace("’", "'")
    try:
        with page.expect_file_chooser(timeout=8000) as fc_info:
            upload_btn.click(timeout=4000)
        fc_info.value.set_files(img_path)
    except Exception as exc:
        _dump_state(page, "file_chooser_failed")
        return False, f"Could not choose image file in Google Flow: {exc}"

    # Allow more time only while a retry is making measurable progress.
    # IMPORTANT: When the project already has earlier uploaded images in the
    # picker, "Ajouter au prompt" may already be visible for an OLD image while
    # our new file is still uploading! Wait until img_name itself appears in
    # the picker and is selected before clicking "Ajouter au prompt".
    started = _active_time()
    upload_deadline = started + 45.0
    last_progress = None
    selected_target_item = False
    while _active_time() < upload_deadline:
        if _wait_for_verification(page):
            return False, VERIFY_RESET
        _accept_upload_consent_if_present(page)
        current = _body_text(page).lower().replace("’", "'")
        if any(current.count(marker) > prior.count(marker) for marker in REFERENCE_FAILURE_MARKERS):
            _dump_state(page, "unsupported_reference")
            return False, UNSUPPORTED_REFERENCE

        progress = PERCENT_RE.search(current)
        if _run.upload_round > 1 and progress and progress.group() != last_progress:
            last_progress = progress.group()
            upload_deadline = min(started + 90, max(upload_deadline, _active_time() + 45))

        has_overlay = False
        try:
            has_overlay = page.locator('.cdk-overlay-backdrop-showing').count() > 0
        except Exception:
            pass

        if has_overlay and not selected_target_item:
            # Check if the preview pane already shows our exact uploaded filename
            try:
                preview_matches = page.evaluate(
                    """(name) => Array.from(document.querySelectorAll('.cdk-overlay-pane img'))
                        .some(img => (img.getAttribute('alt') || '').includes(name))""",
                    img_name,
                )
                if preview_matches:
                    selected_target_item = True
            except Exception:
                pass

            if not selected_target_item:
                try:
                    row = page.locator(f'.cdk-overlay-pane :text("{img_name}")').first
                    if row.count() > 0 and row.is_visible(timeout=300):
                        row.click(timeout=3000)
                        selected_target_item = True
                        time.sleep(0.6)
                        continue
                except Exception:
                    pass

        # Elapsed time is never evidence that a different thumbnail is ours.
        if selected_target_item and has_overlay:
            add_prompt_btn = _find_visible_button(page, ADD_TO_PROMPT_NAMES)
            if add_prompt_btn is not None:
                try:
                    if not add_prompt_btn.is_disabled():
                        add_prompt_btn.click(timeout=4000)
                        _log(f"attached image to prompt via Add-to-prompt button: {img_name}")
                        time.sleep(1.0)
                        return True, None
                except Exception:
                    pass

        if not has_overlay:
            # Check if a chip/thumbnail appeared in the prompt bar
            try:
                has_chip = page.evaluate(
                    """() => Array.from(document.querySelectorAll('img')).some(img => {
                        const r = img.getBoundingClientRect();
                        return r.width >= 20 && r.height >= 20 && r.y > 650;
                    })"""
                )
                if has_chip and selected_target_item:
                    _log(f"image auto-attached in prompt bar: {img_name}")
                    return True, None
            except Exception:
                pass
            # If upload finished on the canvas without attaching, re-open picker to select it!
            if not PERCENT_RE.search(_body_text(page)):
                _log(f"re-opening picker to select uploaded image: {img_name}")
                if open_picker_fn():
                    time.sleep(1.0)
                    continue

        time.sleep(0.8)

    # Capture notices before Escape dismisses them. Preserve each attempt.
    if _wait_for_verification(page):
        return False, VERIFY_RESET
    _dump_state(page, "attach_timeout")
    try:
        page.keyboard.press("Escape")
    except Exception:
        pass
    return False, f"Timed out attaching image {img_name} in Google Flow."


def _attach_images_in_flow(page, image_paths, mode):
    valid = [p for p in (image_paths or []) if p and os.path.isfile(p)]
    if len(valid) != len(image_paths or []):
        return False, "Required Flow image file is missing."
    if not valid:
        return True, None

    if mode in ("frames_to_video", "start_end_frames"):
        def open_start_frame():
            btn = _find_visible_button(page, START_FRAME_NAMES)
            if btn is not None:
                btn.click(timeout=4000)
                return True
            return False

        ok, err = _attach_single_image_via_picker(page, valid[0], open_start_frame)
        if not ok:
            return False, err

        if mode == "frames_to_video" and len(valid) > 1:
            _log(
                f"Flow Frames mode uses {os.path.basename(valid[0])} as pixel-locked Frame 0 "
                f"(skipping {len(valid) - 1} extra reference image(s))"
            )
        if mode == "start_end_frames" and len(valid) >= 2:
            def open_end_frame():
                btn = _find_visible_button(page, END_FRAME_NAMES)
                if btn is not None:
                    btn.click(timeout=4000)
                    return True
                return False

            ok, err = _attach_single_image_via_picker(page, valid[1], open_end_frame)
            if not ok:
                return False, err
        return True, None

    # Ingredients mode: attach each image via '+' button on the prompt bar
    for img_path in valid:
        def open_ingredients():
            loc = page.locator(
                'button[aria-label*="ingrédients" i], button[aria-label*="ingredients" i]'
            )
            for idx in range(loc.count() - 1, -1, -1):
                cand = loc.nth(idx)
                if cand.is_visible(timeout=300):
                    cand.click(timeout=4000)
                    return True
            return False

        ok, err = _attach_single_image_via_picker(page, img_path, open_ingredients)
        if not ok:
            return False, err
    return True, None


_CHAT_TILES = "flow-chat-media-gallery flow-video-tile"


def _count_video_tiles(page):
    """Count completed video cards (identified by 'play_circle' icon) on the project grid."""
    try:
        if "/chat/" in page.url:
            return page.locator(_CHAT_TILES).count()
        return int(page.evaluate(
            """() => Array.from(document.querySelectorAll('*'))
                .filter(el => el.childNodes.length === 1 && el.textContent.trim() === 'play_circle'
                    && el.getBoundingClientRect().width > 0 && el.getBoundingClientRect().height > 0)
                .length"""
        ) or 0)
    except Exception:
        return 0


def _submit_prompt_in_flow(page, prompt):
    if _wait_for_verification(page):
        return False, VERIFY_RESET
    # Ensure no leftover modal/popover blocks the prompt bar
    try:
        if page.locator('.cdk-overlay-backdrop-showing').count() > 0:
            page.keyboard.press("Escape")
            time.sleep(0.4)
    except Exception:
        pass

    editor = _find_prompt_editor(page)
    if editor is None:
        return False, "Google Flow prompt box disappeared before submission."

    try:
        editor.click(timeout=5000)
        page.keyboard.press("Control+A")
        page.keyboard.press("Backspace")
        # insert_text handles multi-line & Unicode cleanly inside ProseMirror
        page.keyboard.insert_text(prompt)
    except Exception as exc:
        return False, f"Could not fill Google Flow prompt: {exc}"

    time.sleep(0.5)

    submit = page.locator(
        'button[aria-label*="génération" i], '
        'button[aria-label*="Generate" i], '
        'button:has-text("arrow_forward"), '
        'button[type="submit"]'
    ).last

    # Never press Enter silently if Flow marked an attached chip invalid / disabled!
    try:
        disabled_chips = page.locator('.chip-container-disabled')
        if disabled_chips.count() > 0 and disabled_chips.first.is_visible(timeout=400):
            tip_text = ""
            try:
                disabled_chips.first.hover()
                time.sleep(0.6)
                tips = [t.strip() for t in page.locator('[role="tooltip"], .cdk-overlay-pane').all_inner_texts() if t.strip()]
                if tips:
                    tip_text = tips[-1]
            except Exception:
                pass
            _dump_state(page, "disabled_attachment_chip")
            detail = f" ({tip_text})" if tip_text else ""
            return False, f"Google Flow disabled the attached image chip for the current mode/duration{detail}."
    except Exception:
        pass

    if _wait_for_verification(page):
        return False, VERIFY_RESET
    try:
        if submit.count() > 0 and submit.is_visible(timeout=2000):
            if submit.is_disabled():
                _dump_state(page, "submit_disabled")
                return False, "Google Flow Generate button remained disabled after filling prompt and images."
            _run.before_submit()
            submit.click(timeout=5000)
            _log("submitted Flow prompt via submit button")
            return True, None
    except _FlowStop:
        raise
    except Exception as exc:
        if _run.submitted:
            return False, f"Google Flow submission uncertain. Check the existing project. {exc}"
        _log(f"submit button click warning: {exc}")

    try:
        _run.before_submit()
        editor.press("Enter")
        _log("submitted Flow prompt via Enter key")
        return True, None
    except Exception as exc:
        return False, f"Could not submit prompt in Google Flow: {exc}"


def _wait_edit_view_ready(page, deadline, min_duration_sec=None):
    """Wait inside Flow's /edit/<id> view until Download is enabled (and total
    duration increased past min_duration_sec when extending).
    Returns (ok, error_msg, rejected, quota_exceeded)."""
    dl_btn = page.locator(
        'button[aria-label*="Télécharger" i], '
        'button[aria-label*="Download" i], '
        'button:has-text("download")'
    ).first

    while _active_time() < deadline:
        _wait_for_verification(page)
        body = _body_text(page)
        q = _quota_in(body)
        if q:
            _dump_state(page, "quota_detail")
            return False, f"Google Flow quota / credits exhausted ({q}).", False, True
        rej = _rejection_in(body)
        if rej:
            # Flow leaves a frozen "99 %" badge on failed cards — never let a
            # stale percentage suppress an explicit policy refusal banner!
            _dump_state(page, "rejected_detail")
            if rej in AUDIO_FAILURE_MARKERS:
                return False, AUDIO_FAILURE_ERROR, False, False
            return False, f"Google Flow refused the prompt ({rej}).", True, False

        dur_ok = True
        if min_duration_sec is not None:
            cur_dur = _parse_total_duration_seconds(body)
            dur_ok = (cur_dur is not None and cur_dur > min_duration_sec + 0.5)

        try:
            if (dur_ok and dl_btn.count() > 0
                    and dl_btn.is_visible(timeout=500)
                    and not dl_btn.is_disabled()):
                return True, None, False, False
        except Exception:
            pass
        time.sleep(2.0)

    _dump_state(page, "download_btn_disabled")
    return False, "Download button stayed disabled in Google Flow video view.", False, False


def _download_from_edit_view(context, page, capture_state, output_dir):
    """Download the currently opened /edit/<id> timeline video as 720p MP4."""
    dl_btn = page.locator(
        'button[aria-label*="Télécharger" i], '
        'button[aria-label*="Download" i], '
        'button:has-text("download")'
    ).first

    capture_state = install_video_capture(page, output_dir, _log)

    try:
        dl_btn.click(timeout=5000)
        time.sleep(0.8)
    except Exception as exc:
        return None, f"Could not open Google Flow download menu: {exc}", False, False

    opt = page.locator(
        '[role="menuitem"]:has-text("720p"), '
        'button:has-text("720p"), '
        '[role="menuitem"]:has-text("Original"), '
        '[role="menuitem"]:has-text("origine")'
    ).first

    if opt.count() > 0 and opt.is_visible(timeout=3000):
        _log("clicking 720p Original size download option")
        opt.click(timeout=5000)
    else:
        _log("no quality submenu found; waiting for direct blob capture")

    dl_deadline = _active_time() + 60.0
    while _active_time() < dl_deadline:
        _wait_for_verification(page)
        if capture_state.get("video") and os.path.isfile(capture_state["video"]):
            return capture_state["video"], None, False, False
        if capture_state.get("error"):
            return None, capture_state["error"], False, False
        time.sleep(0.4)

    try:
        srcs = page.evaluate(
            """() => Array.from(document.querySelectorAll('video'))
                .map(v => v.currentSrc || v.src || '').filter(Boolean)"""
        ) or []
        for src in srcs:
            if capture_state.get("video") and os.path.isfile(capture_state["video"]):
                return capture_state["video"], None, False, False
            if src.startswith(("http://", "https://")):
                resp = context.request.get(src, timeout=60000)
                if resp.ok and _is_valid_video_bytes(resp.body()):
                    if capture_state.get("video") and os.path.isfile(capture_state["video"]):
                        return capture_state["video"], None, False, False
                    target = os.path.abspath(os.path.join(output_dir, "generated_video.mp4"))
                    with open(target, "wb") as handle:
                        handle.write(resp.body())
                    _log(f"fallback HTTP fetch saved Flow video -> {target}")
                    return target, None, False, False
    except Exception as exc:
        _log(f"fallback video src fetch failed: {exc}")

    _dump_state(page, "download_timeout")
    return None, "Timed out waiting for Google Flow video download.", False, False


def _extend_in_edit_view(page, prompt, image_paths, duration_sec, deadline):
    """Inside Flow's /edit/<id> timeline view, click '+' -> 'Prolonger' (Extend),
    optionally configure extension duration & attach new ingredient image(s),
    submit the prompt, and wait for the extended timeline to finish rendering."""
    prior_dur = _parse_total_duration_seconds(_body_text(page))
    _log(f"starting Flow Prolonger extension (prior_dur={prior_dur}, ext_dur={duration_sec}, images={len(image_paths or [])})")

    # 1. Click '+' ('Ajouter un extrait' / 'Add clip') at end of timeline
    add_clip_btn = page.locator(
        'button[aria-label="Ajouter un extrait"], '
        'button[aria-label*="Add clip" i], '
        'button[aria-label*="Extend" i]'
    ).first
    if add_clip_btn.count() == 0 or not add_clip_btn.is_visible(timeout=5000):
        _dump_state(page, "no_extend_trigger")
        return False, "Could not find timeline Extend ('+') button in Google Flow.", False, False
    try:
        add_clip_btn.click(timeout=5000)
        time.sleep(0.8)
    except Exception as exc:
        return False, f"Could not click timeline '+' button: {exc}", False, False

    # 2. Click 'Prolonger' / 'Extend' menuitem inside the open menu (NOT any
    #    background 'Prolonger de nouveau' button behind the overlay backdrop!)
    ext_item = page.locator(
        '[role="menuitem"]:has-text("Prolonger"), [role="menuitem"]:has-text("Extend")'
    ).first
    if ext_item.count() == 0 or not ext_item.is_visible(timeout=3000):
        _dump_state(page, "no_prolonger_item")
        return False, "Could not find 'Prolonger' / 'Extend' menu option in Google Flow.", False, False
    try:
        ext_item.click(timeout=5000)
        time.sleep(1.0)
    except Exception as exc:
        return False, f"Could not enter Flow Prolonger mode: {exc}", False, False

    # 3. Optional extension duration adjustment via settings pill (e.g. '4 s')
    if duration_sec and duration_sec > 0:
        cur_pill_sec = None
        try:
            pill_loc = page.locator('button[aria-label="Déclencheur des paramètres"], button[aria-label*="Settings" i]').last
            m_sec = re.search(r"(\d+)\s*s\b", pill_loc.inner_text() or "")
            if m_sec:
                cur_pill_sec = int(m_sec.group(1))
        except Exception:
            pass
        if _open_settings_popover(page):
            try:
                slider = page.locator('input[type="range"]').first
                if slider.count() > 0 and slider.is_visible(timeout=600):
                    s_min = int(slider.get_attribute("min") or 0)
                    s_max = int(slider.get_attribute("max") or 12)
                    cur_s_val = int(slider.input_value() or 0)
                    offset = (cur_pill_sec - cur_s_val) if cur_pill_sec is not None else 0
                    s_val = max(s_min, min(s_max, int(duration_sec) - offset))
                    slider.fill(str(s_val))
                    time.sleep(0.3)
                    _log(f"configured extension duration slider={s_val} (target={duration_sec}s, offset={offset})")
                else:
                    dur_label = _veo_lite_duration_label(duration_sec)
                    dur_radio = page.locator(f'button[role="radio"]:has-text("{dur_label}")').first
                    if dur_radio.count() > 0 and dur_radio.is_visible(timeout=600):
                        dur_radio.click(timeout=3000)
                        time.sleep(0.3)
            except Exception as exc:
                _log(f"extension duration setting warning: {exc}")
            finally:
                try:
                    page.keyboard.press("Escape")
                    time.sleep(0.3)
                except Exception:
                    pass

    # 4. Optional new ingredient image(s) for this timed segment
    valid_imgs = [p for p in (image_paths or []) if p and os.path.isfile(p)]
    if valid_imgs:
        ok, attach_err = _attach_images_in_flow(page, valid_imgs, "ingredients_to_video")
        if not ok:
            return False, attach_err, False, False

    # 5. Fill extension prompt and submit
    clean = _clean_prompt_for_flow(prompt)
    ok, sub_err = _submit_prompt_in_flow(page, clean)
    if not ok:
        return False, sub_err, False, False

    time.sleep(5.0)
    return _wait_edit_view_ready(page, deadline, min_duration_sec=prior_dur)


_CHAT_URL = re.compile(r"https://flow\.google\.com/project/[\w-]+/chat/(?!new$)[\w-]+$")
_DOWNLOAD_ERROR = "Flow created a video, but the download failed. Check the existing Flow chat before generating again."


def _chat_url(page):
    return page.url.split("?", 1)[0].split("#", 1)[0].rstrip("/")


def _download_key(prompt, images, settings):
    """Bind a pending download to the original input, without storing the prompt or media URLs."""
    digest = hashlib.sha256(json.dumps([prompt, settings.get("durationSec"), settings.get("imageInputMode"),
                                       settings.get("aspectRatio")]).encode())
    for path in images:
        image = hashlib.sha256()
        try:
            with open(path, "rb") as handle:
                for block in iter(lambda: handle.read(131072), b""):
                    image.update(block)
        except OSError:
            return None
        digest.update(image.digest())
    return digest.hexdigest()


def _resume_chat_download(browser, settings):
    # Never enter the generation workspace or submit while a result is outstanding.
    failure = {"video": None, "retryable": False, "promptSubmitted": False,
               "failureKind": "download", "error": _DOWNLOAD_ERROR}
    try:
        with open(_run.download_path, encoding="utf-8") as handle:
            receipt = json.load(handle)
        chat, count = receipt["chat"], receipt["count"]
        if (not _run.download_key or receipt["key"] != _run.download_key or not _CHAT_URL.fullmatch(chat)
                or not isinstance(count, int) or count < 1):
            return dict(failure, error="A pending Flow result does not match these inputs. Check the original chat.")
        _run.event("progress", "Retrieving the existing Flow result without submitting again.")
        page = browser.ready(settings)
        if _chat_url(page) != chat:
            page.goto(chat, wait_until="domcontentloaded", timeout=45000)
        path, _, _, _ = _download_chat_video(browser.context, page, os.path.dirname(_run.download_path), chat, count)
        if path:
            _run.confirmed()
            os.remove(_run.download_path)
            return {"video": path, "conversationUrl": chat, "promptSubmitted": False, "creditsUsed": 0}
    except _FlowStop:
        raise
    except Exception as exc:
        _log(f"Flow saved download unavailable ({type(exc).__name__})")
    return failure


def _inline_video_bytes(context, player):
    src = player.evaluate("""async v => {
        if (!v.currentSrc && !v.src) {
            // Some chat replies only populate their media URL on playback.
            v.muted = true;
            v.play().catch(() => {});
            await Promise.race([
                new Promise(resolve => v.addEventListener('loadedmetadata', resolve, {once:true})),
                new Promise(resolve => setTimeout(resolve, 5000))
            ]);
        }
        return v.currentSrc || v.src;
    }""")
    if not src or not src.startswith(("http://", "https://", "blob:")):
        _log("Flow chat player has no usable source yet")
        return b""
    if not src.startswith("blob:"):
        try:
            response = context.request.get(src, timeout=60000)
            try:
                if response.ok and response.status != 206:
                    data = response.body()
                    if _is_valid_video_bytes(data):
                        return data
                _log(f"Flow media request returned no complete video (HTTP {response.status})")
            finally:
                response.dispose()
        except Exception as exc:
            _log(f"Flow media request failed ({type(exc).__name__})")

    # Blob URLs only exist in the page. A normal HTTPS player can also work
    # here when a separate API request lacks the browser's media context.
    _run.check_stop()
    encoded = player.evaluate("""async v => {
        const response = await fetch(v.currentSrc || v.src, {signal: AbortSignal.timeout(30000)});
        if (!response.ok || response.status === 206) return '';
        const blob = await response.blob();
        if (blob.size > 64 * 1024 * 1024) return '';
        return new Promise((resolve, reject) => {
            const reader = new FileReader();
            reader.onload = () => resolve(reader.result.split(',')[1]);
            reader.onerror = reject;
            reader.readAsDataURL(blob);
        });
    }""")
    return base64.b64decode(encoded, validate=True) if encoded else b""


def _chat_player(tile):
    """Activate a lazy video inside this reply, without touching generation controls."""
    player = tile.locator("video").first
    if not player.count():
        tile.scroll_into_view_if_needed(timeout=5000)
        # Flow can show a decorative, pointer-transparent play_circle over
        # the actual playback surface. A Playwright click on that icon times
        # out even though the play control is visible. Dispatch to its owner.
        play = tile.locator(
            'button[aria-label^="play" i]:visible, button[aria-label^="lire" i]:visible, '
            ':text-is("play_circle"):visible, :text-is("play_arrow"):visible'
        ).first
        if play.count() and not player.count():
            clicked = play.evaluate("""icon => {
                const owner = icon.closest('button, [role=button]') || icon;
                const label = (owner.getAttribute('aria-label') || '').trim();
                if (owner.disabled || (label && !/^(play|lire|lecture)( |$)/i.test(label))) return false;
                owner.click();
                return true;
            }""", timeout=2500)
            _log(f"Flow inline playback control activated: {clicked}")
        if not player.count():
            # Some cards mount the video on pointer entry, even without a button.
            tile.hover(timeout=3000)
    player.wait_for(state="attached", timeout=15000)
    return player


def _download_chat_video(context, page, output_dir, chat, tile_count):
    """Retry the download, never the paid generation. Stay on the same reply."""
    for attempt in range(2):
        _run.check_stop()
        step = "refreshing the chat"
        try:
            if attempt:
                if not _CHAT_URL.fullmatch(chat) or _chat_url(page) != chat:
                    break
                _run.event("retry", "Refreshing the existing Flow chat to retry the download only.")
                page.reload(wait_until="domcontentloaded", timeout=45000)
            _wait_for_verification(page)
            if _chat_url(page) != chat or tile_count < 1:
                break
            step = "locating the original reply"
            tiles = page.locator(_CHAT_TILES)
            # After reload older replies may appear first. Wait for the
            # original reply and refuse a different number of tiles.
            tiles.nth(tile_count - 1).wait_for(state="attached", timeout=15000)
            if tiles.count() != tile_count:
                break
            step = "opening the inline player"
            player = _chat_player(tiles.nth(tile_count - 1))
            step = "reading the video source"
            data = _inline_video_bytes(context, player)
            _run.check_stop()
            if not _is_valid_video_bytes(data):
                continue
            if _chat_url(page) != chat or tiles.count() != tile_count:
                break
            # The editor associates subtitle timings with each take's filename.
            target = os.path.abspath(os.path.join(output_dir, f"flow_{uuid.uuid4().hex}.mp4"))
            with open(target, "xb") as handle:
                handle.write(data)
            _log(f"downloaded Flow chat video ({len(data)} bytes)")
            return target, None, False, False
        except _FlowStop:
            raise
        except Exception as exc:
            _log(f"Flow chat download attempt {attempt + 1} failed while {step} ({type(exc).__name__})")
    return None, _DOWNLOAD_ERROR, False, False


def _open_newest_video_and_download(context, page, capture_state, output_dir, deadline,
                                    timeline_segments=None, default_ext_dur=6, chat_tile_count=None):
    """Click the newest play_circle card on the grid, wait until ready, apply any
    extra timed Prolonger segments, and download the final combined 720p MP4."""
    _wait_for_verification(page)
    if "/chat/" in page.url and not timeline_segments:
        chat = _chat_url(page)
        count = chat_tile_count if chat_tile_count is not None else _count_video_tiles(page)
        saved = False
        if _run.download_path and _run.download_key and _CHAT_URL.fullmatch(chat):
            try:
                with open(_run.download_path, "x", encoding="utf-8") as handle:
                    json.dump({"chat": chat, "count": count, "key": _run.download_key}, handle)
                saved = True
            except OSError as exc:
                _log(f"Could not save Flow download location ({type(exc).__name__})")
        result = _download_chat_video(context, page, output_dir, chat, count)
        if saved and result[0]:
            os.remove(_run.download_path)
        return result

    try:
        play_icon = page.locator(':text-is("play_circle")').first
        box = play_icon.bounding_box()
        if not box:
            return None, "Could not locate the generated video card.", False, False
        _log(f"opening generated video card at ({int(box['x'])}, {int(box['y'])})")
        page.mouse.click(box["x"] + 30, box["y"] + 40)
        time.sleep(2.5)
    except Exception as exc:
        return None, f"Could not open generated video card: {exc}", False, False

    ok, err, rejected, quota = _wait_edit_view_ready(page, deadline)
    if not ok:
        return None, err, rejected, quota

    # Apply any chained timeline extension segments (with optional new images per segment)
    for idx, seg in enumerate(timeline_segments or []):
        seg_prompt = str(seg.get("prompt") or "").strip()
        seg_images = [str(p) for p in (seg.get("images") or []) if p]
        seg_dur = int(seg.get("durationSec") or default_ext_dur or 6)
        if not seg_prompt:
            continue
        _log(f"applying timed segment {idx + 1}/{len(timeline_segments)} (dur={seg_dur}s, images={len(seg_images)})")
        ext_ok, ext_err, ext_rej, ext_quota = _extend_in_edit_view(
            page, seg_prompt, seg_images, seg_dur, deadline
        )
        if not ext_ok:
            return None, ext_err, ext_rej, ext_quota

    return _download_from_edit_view(context, page, capture_state, output_dir)


def _run_attempt(context, page, prompt, image_paths, output_dir, settings,
                 deadline, stall_timeout_s):
    capture_state = install_video_capture(page, output_dir, _log)

    pre_text = _body_text(page)
    pre_quota = _quota_in(pre_text)
    if pre_quota:
        _dump_state(page, "quota_pre")
        q_ctx = extract_quota_context(pre_text, pre_quota)
        reset_iso, retry_after = parse_quota_reset(q_ctx)
        return {
            "video": None,
            "error": f"Google Flow quota / credits exhausted ({q_ctx or pre_quota}).",
            "rejected": False,
            "retryable": False,
            "quotaExceeded": True,
            "quotaResetAt": reset_iso,
            "retryAfterSec": retry_after,
            "conversationUrl": page.url,
            "promptSubmitted": False,
        }

    if _wait_for_verification(page):
        return {"video": None, "retryable": True, "failureKind": "verification_reset",
                "promptSubmitted": False, "error": VERIFY_RESET}
    _ensure_direct_generation_bar(page)
    mode = _desired_generation_mode(image_paths, settings)
    aspect_ratio = _detect_aspect_ratio(prompt, settings)
    _log(f"Flow generation plan: mode={mode}, aspect={aspect_ratio}, duration={settings.get('durationSec', 8)}s")
    configured, credits_cost = False, None
    if _select_direct_command(page, mode):
        configured, credits_cost = _configure_video_settings(page, mode, aspect_ratio, settings, has_images=bool(image_paths))
    if configured is False:
        if _wait_for_verification(page):
            return {"video": None, "retryable": True, "failureKind": "verification_reset",
                    "promptSubmitted": False, "error": VERIFY_RESET}
        return {
            "video": None, "error": "Could not open Google Flow direct video settings.",
            "rejected": False, "retryable": False, "quotaExceeded": False,
            "conversationUrl": page.url, "promptSubmitted": False,
        }

    limit = settings.get("splitCreditLimit")
    if limit is not None:
        if credits_cost is None or credits_cost > limit:
            price = "unknown" if credits_cost is None else str(credits_cost)
            return {"video": None, "retryable": False, "failureKind": "credit_budget",
                    "promptSubmitted": False,
                    "error": f"Flow price is {price} credits with {limit} left for this fix. No video submitted."}
        settings["_splitQuote"] = credits_cost

    if image_paths:
        ok, attach_err = _attach_images_in_flow(page, image_paths, mode)
        if not ok:
            if attach_err == VERIFY_RESET:
                return {"video": None, "retryable": True, "failureKind": "verification_reset",
                        "promptSubmitted": False, "error": attach_err}
            return {
                "video": None,
                "error": attach_err,
                "failureKind": "unsupported_reference" if attach_err == UNSUPPORTED_REFERENCE else "attachment",
                "rejected": False,
                "retryable": attach_err != UNSUPPORTED_REFERENCE,
                "quotaExceeded": False,
                "conversationUrl": page.url,
                "promptSubmitted": False,
            }

        _run.event("progress", f"Flow attached {len(image_paths)} reference image(s).")

    project_url = page.url
    prior_tile_count = _count_video_tiles(page)
    # Failed cards stay on the grid across retries. A previous failure must
    # never trigger a second paid submission while the new card is rendering.
    prior_body = _body_text(page)
    _log(f"video tiles before submit: {prior_tile_count}")

    ok, submit_err = _submit_prompt_in_flow(page, prompt)
    if not ok:
        if not _run.submitted and any(marker in submit_err.lower().replace("’", "'") for marker in REFERENCE_FAILURE_MARKERS):
            return {"video": None, "retryable": False, "failureKind": "unsupported_reference",
                    "promptSubmitted": False, "error": UNSUPPORTED_REFERENCE}
        if not _run.submitted and (_wait_for_verification(page) or submit_err == VERIFY_RESET):
            return {"video": None, "retryable": True, "failureKind": "verification_reset",
                    "promptSubmitted": False, "error": submit_err}
        return {
            "video": None,
            "error": submit_err,
            "rejected": False,
            "retryable": not _run.submitted,
            "quotaExceeded": False,
            "conversationUrl": page.url,
            "promptSubmitted": _run.submitted,
        }

    _run.event("progress", "Submitted to Flow. Waiting for the video.")
    # Poll for a new generated video tile ("play_circle") on the grid that is done rendering.
    # Brief settle wait lets Flow paint the initial "%"-progress badge on the newly queued tile.
    time.sleep(5.0)
    last_activity = _active_time()
    while _active_time() < deadline:
        time.sleep(2.5)
        if _wait_for_verification(page) and "/project/" not in page.url and "/project/" in project_url:
            # Sign-in sometimes returns to the dashboard. Only revisit the
            # existing project. Never click Generate again from this loop.
            page.goto(project_url, wait_until="domcontentloaded", timeout=45000)
            continue
        if "/project/" in page.url:
            project_url = page.url
        body = _body_text(page)
        rej = _rejection_in(body, prior_body)
        if rej:
            _dump_state(page, "rejected")
            audio_failed = rej in AUDIO_FAILURE_MARKERS
            return {
                "video": None,
                "error": (AUDIO_FAILURE_ERROR if audio_failed
                          else f"Google Flow refused the prompt ({rej})."),
                "audioFailed": audio_failed,
                "rejected": not audio_failed,
                "retryable": True,
                "quotaExceeded": False,
                "conversationUrl": page.url,
                "promptSubmitted": True,
            }

        in_progress = _has_progress_indicator(body, prompt)
        cur_tile_count = _count_video_tiles(page)
        if cur_tile_count > prior_tile_count and not in_progress:
            _log(f"new video tile ready ({prior_tile_count} -> {cur_tile_count})")
            time.sleep(1.5)
            video_path, dl_err, dl_rejected, dl_quota = _open_newest_video_and_download(
                context, page, capture_state, output_dir, deadline,
                chat_tile_count=cur_tile_count,
                timeline_segments=settings.get("timelineSegments"),
                default_ext_dur=int(settings.get("extensionDurationSec", 6)),
            )
            if video_path:
                return {
                    "video": video_path,
                    "error": None,
                    "rejected": False,
                    "retryable": True,
                    "quotaExceeded": False,
                    "conversationUrl": page.url,
                    "promptSubmitted": True,
                    "creditsUsed": credits_cost if credits_cost is not None else -1,
                }
            return {
                "video": None,
                "error": dl_err or "Could not download the generated Google Flow video.",
                "audioFailed": dl_err == AUDIO_FAILURE_ERROR,
                "rejected": dl_rejected,
                "retryable": not dl_quota,
                "quotaExceeded": dl_quota,
                "conversationUrl": page.url,
                "promptSubmitted": True,
            }

        q = _quota_in(body)
        if q:
            _dump_state(page, "quota_post")
            q_ctx = extract_quota_context(body, q)
            reset_iso, retry_after = parse_quota_reset(q_ctx)
            return {
                "video": None,
                "error": f"Google Flow quota / credits exhausted ({q_ctx or q}).",
                "rejected": False,
                "retryable": False,
                "quotaExceeded": True,
                "quotaResetAt": reset_iso,
                "retryAfterSec": retry_after,
                "conversationUrl": page.url,
                "promptSubmitted": True,
            }

        cap = _capacity_in(body)
        if cap:
            return {
                "video": None,
                "error": f"Google Flow high traffic / capacity notice ({cap}).",
                "rejected": False,
                "retryable": True,
                "capacity": True,
                "quotaExceeded": False,
                "conversationUrl": page.url,
                "promptSubmitted": True,
            }

        if in_progress:
            last_activity = _active_time()
        elif _active_time() - last_activity > stall_timeout_s:
            _dump_state(page, "stalled")
            return {
                "video": None,
                "error": f"Google Flow stalled with no progress for {int(stall_timeout_s)}s.",
                "rejected": False,
                "retryable": True,
                "quotaExceeded": False,
                "conversationUrl": page.url,
                "promptSubmitted": True,
            }

    _dump_state(page, "timeout")
    return {
        "video": None,
        "error": "Timed out waiting for Google Flow video generation.",
        "rejected": False,
        "retryable": True,
        "quotaExceeded": False,
        "conversationUrl": page.url,
        "promptSubmitted": True,
    }


def _generate_once(context, page, prompt, image_paths, output_dir, settings,
                   chat_mode="fresh", conversation_url=None):
    timeout_s = max(60, int(settings.get("generationTimeoutSec", 900)))
    stall_timeout_s = max(60, int(settings.get("attemptStallTimeoutSec", 300)))
    # The caller owns the split budget. Return after each submission so the
    # next one always uses the remaining allowance, even after a rejection.
    limited = settings.get("splitCreditLimit") is not None
    in_page_retries = 0 if limited else max(0, int(settings.get("inPageRejectionRetries", 3)))
    capacity_cooldown = max(5, int(settings.get("capacityCooldownSec", 30)))
    flow_url = _normalize_flow_url(settings.get("flowUrl"))

    clean_prompt = _clean_prompt_for_flow(prompt)
    deadline = _active_time() + timeout_s

    os.makedirs(output_dir, exist_ok=True)
    enter_err = _enter_project_workspace(page, chat_mode, conversation_url, flow_url)
    if enter_err:
        return {
            "video": None,
            "error": enter_err,
            "rejected": False,
            "retryable": True,
            "quotaExceeded": False,
            "conversationUrl": page.url if page else "",
            "promptSubmitted": False,
        }, page

    # Native Flow continuation: if continuing an existing /edit/<id> timeline,
    # extend it directly with Prolonger (supporting optional new ingredient images!)
    if (chat_mode == "conversation" and conversation_url
            and "/edit/" in (page.url or "")):
        if limited:
            return {"video": None, "retryable": False, "failureKind": "credit_budget",
                    "promptSubmitted": False, "error": "Cannot verify the Flow extension price for this fix."}, page
        ext_dur = int(settings.get("extensionDurationSec") or settings.get("durationSec") or 6)
        capture_state = install_video_capture(page, output_dir, _log)
        ext_ok, ext_err, ext_rej, ext_quota = _extend_in_edit_view(
            page, clean_prompt, image_paths, ext_dur, deadline
        )
        if not ext_ok:
            return {
                "video": None,
                "error": ext_err,
                "rejected": ext_rej,
                "retryable": not ext_quota,
                "quotaExceeded": ext_quota,
                "conversationUrl": page.url,
                "promptSubmitted": True,
            }, page
        video_path, dl_err, dl_rej, dl_quota = _download_from_edit_view(
            context, page, capture_state, output_dir
        )
        return {
            "video": video_path,
            "error": dl_err,
            "rejected": dl_rej,
            "retryable": not dl_quota,
            "quotaExceeded": dl_quota,
            "conversationUrl": page.url,
            "promptSubmitted": True,
        }, page

    project_url = page.url if page else ""
    capacity_hits = 0
    for attempt in range(in_page_retries + 1):
        if _active_time() >= deadline:
            break
        # If a previous attempt navigated into /edit/<id>, return to the project workspace first
        if attempt > 0 and page is not None and "/edit/" in (page.url or ""):
            try:
                back_btn = page.locator('button:has-text("arrow_back")').first
                if back_btn.count() > 0 and back_btn.is_visible(timeout=2000):
                    back_btn.click(timeout=4000)
                    time.sleep(2.0)
                elif project_url:
                    page.goto(project_url, wait_until="domcontentloaded", timeout=30000)
                    time.sleep(2.0)
            except Exception as exc:
                _log(f"return to project workspace warning: {exc}")
        variant = _prompt_variant(clean_prompt, attempt)
        res = _run_attempt(
            context, page, variant, image_paths, output_dir, settings,
            deadline, stall_timeout_s,
        )
        if limited and res.get("promptSubmitted"):
            res.setdefault("creditsUsed", settings.get("_splitQuote", -1))
        audio_failed = res.pop("audioFailed", False)
        if res.get("video") or res.get("rejected") or audio_failed or res.get("quotaExceeded") or res.get("capacity"):
            _run.confirmed()
        elif _run.submitted or res.get("promptSubmitted"):
            res.update(retryable=False, failureKind="submission_uncertain", promptSubmitted=True)
            return res, page
        if audio_failed:
            _run.event("progress", "Flow reported an audio generation failure.")
            if _run.control_dir or settings.get("returnAudioFailures"):
                # Story and World3D own the spoken line and the retry budget.
                res.update(failureKind="audio", retryable=False, promptSubmitted=True)
                return res, page
        elif res.get("rejected"):
            _run.event("progress", "Flow declined this generation.")
        elif res.get("capacity"):
            _run.event("progress", "Flow reported a capacity limit.")
        if limited or res.get("video") or res.get("quotaExceeded") or not res.get("retryable", True):
            return res, page
        if audio_failed and attempt == 0 and in_page_retries:
            clean_prompt += " Use only the requested speech and quiet room tone. No music or added sound effects."
            _log("Flow audio generation failed, retrying once with simpler sound")
            time.sleep(1.5)
            continue
        if res.pop("capacity", False):
            capacity_hits += 1
            if capacity_hits >= 3:
                res["quotaExceeded"] = True
                res["retryable"] = False
                return res, page
            wait_s = min(capacity_cooldown * capacity_hits, max(1, int(deadline - _active_time())))
            _log(f"Flow capacity notice (#{capacity_hits}), sleeping {wait_s}s before retry")
            time.sleep(wait_s)
            continue
        if res.get("rejected") and attempt < in_page_retries:
            _log(f"Flow rejected prompt (in-page retry {attempt + 1}/{in_page_retries})")
            time.sleep(1.5)
            continue
        return res, page

    return {
        "video": None,
        "error": "Google Flow did not produce a video within the timeout.",
        "rejected": False,
        "retryable": True,
        "quotaExceeded": False,
        "conversationUrl": page.url if page else "",
        "promptSubmitted": True,
    }, page


def _read_request(request):
    prompt_file = request.get("promptFile")
    output_dir = request.get("outputDir")
    if not prompt_file or not os.path.isfile(prompt_file):
        raise ValueError(f"Prompt file missing: {prompt_file}")
    if not output_dir:
        raise ValueError("outputDir missing")
    with open(prompt_file, encoding="utf-8") as handle:
        prompt = handle.read()
    images = [str(p) for p in (request.get("images") or []) if p]
    settings = dict(request.get("settings") or {})
    for key in ("imageInputMode", "durationSec", "timelineSegments"):
        if key in request and request.get(key) is not None:
            settings[key] = request[key]
    return prompt, output_dir, images, settings


def _generate_with_recovery(browser, prompt, images, output_dir, settings, chat_mode, conversation_url):
    if _run.control_dir:
        _run.pending_path = os.path.join(output_dir, ".flow-submission-pending")
    if output_dir and not settings.get("timelineSegments"):
        _run.download_path = os.path.join(output_dir, ".flow-download.json")
        _run.download_key = _download_key(prompt, images, settings)
        if os.path.isfile(_run.download_path):
            return _resume_chat_download(browser, settings)
    if _run.pending_path and os.path.isfile(_run.pending_path):
        return {"video": None, "retryable": False, "promptSubmitted": True,
                "failureKind": "submission_uncertain",
                "error": "A previous submission is unconfirmed. Check the existing Flow project."}
    resets = 0
    attempt = 1
    while attempt <= 3:
        _run.upload_round = attempt
        page = browser.ready(settings)
        result, browser.page = _generate_once(
            browser.context, page, prompt, images, output_dir, settings,
            chat_mode=chat_mode, conversation_url=conversation_url,
        )
        if result.get("video"):
            _run.event("progress", "Flow video downloaded.")
        elif result.get("quotaExceeded"):
            _run.event("progress", "Flow reported a quota or credit limit.")
        if _run.submitted and (result.get("video") or result.get("rejected") or result.get("quotaExceeded")):
            _run.confirmed()
        if _run.submitted:
            result.update(retryable=False, failureKind="submission_uncertain", promptSubmitted=True)
        if result.get("failureKind") == "verification_reset" and not result.get("promptSubmitted"):
            resets += 1
            if resets > 2:
                result["retryable"] = False
                return result
            continue
        if (result.get("failureKind") != "attachment" or result.get("promptSubmitted")
                or _run.submitted or result.get("video") or not result.get("retryable")):
            return result
        if _wait_for_verification(browser.page):
            if resets >= 2:
                return {"video": None, "retryable": False, "failureKind": "verification_reset",
                        "promptSubmitted": False, "error": VERIFY_RESET}
            resets += 1
            continue
        if attempt == 3:
            result["retryable"] = False
            return result
        if attempt == 1:
            _run.event("retry", "Flow attachment failed. Retrying in 30 seconds with the same image.")
            for _ in range(30):
                _run.check_stop()
                time.sleep(1)
        else:
            _run.event("retry", "Flow attachment failed twice. Restarting the browser for the final upload.")
            browser.close()
        attempt += 1


class _FlowBrowser:
    def __init__(self, playwright):
        self.playwright = playwright
        self.context = None
        self.page = None

    def ready(self, settings):
        if self.context is None:
            self.context, note, error = _launch_context(
                self.playwright, bool(settings.get("useSystemChromeProfile", True))
            )
            if self.context is None:
                raise RuntimeError(f"Could not launch Chrome for Google Flow. {error}")
            _log(f"flow worker: browser ready ({note})")
            _run.event("progress", "Launched the browser for Google Flow.")
        else:
            _run.event("progress", "Reusing the open Google Flow browser.")
        if self.page is None or self.page.is_closed():
            self.page = _recover_page(self.context)
        if self.page is None:
            raise RuntimeError("browser context has no openable page")
        return self.page

    def close(self):
        try:
            if self.context is not None:
                self.context.close()
        except Exception:
            pass
        self.context = None
        self.page = None


def _worker_main():
    global _run
    try:
        from playwright.sync_api import sync_playwright
    except ImportError:
        _respond({
            "video": None,
            "rejected": False,
            "retryable": False,
            "error": "Playwright is not installed (pip install playwright && playwright install chromium)",
        })
        return 1

    _log("flow worker: started, waiting for requests on stdin")
    try:
        playwright = sync_playwright().start()
    except Exception as exc:  # noqa: BLE001
        _respond({"video": None, "rejected": False, "error": f"Could not start Playwright: {exc}"})
        return 1

    browser = _FlowBrowser(playwright)
    try:
        for line in sys.stdin:
            line = line.strip()
            if not line:
                continue
            try:
                request = json.loads(line)
            except json.JSONDecodeError as exc:
                _respond({"video": None, "rejected": False, "error": f"malformed request: {exc}"})
                continue

            if request.get("deleteConversation") or request.get("deleteConversations"):
                _respond({"video": None, "error": None, "rejected": False, "deleted": [], "failed": []})
                continue

            try:
                prompt, output_dir, images, settings = _read_request(request)
            except ValueError as exc:
                _respond({"video": None, "rejected": False, "error": str(exc)})
                continue

            chat_mode = request.get("chatMode") or settings.get("chatMode", "fresh")
            conversation_url = request.get("conversationUrl") or settings.get("conversationUrl")

            _run = _FlowRequest(request.get("controlDir"))
            try:
                result = _generate_with_recovery(browser, prompt, images, output_dir, settings,
                                                 chat_mode, conversation_url)
                if result.get("browserLost"):
                    browser.close()
                _respond(result)
            except Exception as exc:  # noqa: BLE001
                _log(f"flow worker exception: {exc}")
                browser_lost = _is_target_closed_error(exc)
                if browser_lost:
                    browser.close()
                _respond({
                    "video": None,
                    "rejected": False,
                    "promptSubmitted": _run.submitted,
                    "retryable": not _run.submitted and not isinstance(exc, _FlowStop),
                    "failureKind": "submission_uncertain" if _run.submitted else "interrupted",
                    "browserLost": browser_lost,
                    "error": f"Google Flow worker error: {exc}",
                })
    finally:
        browser.close()
        try:
            playwright.stop()
        except Exception:
            pass
    return 0


def main():
    if "--worker" in sys.argv[1:]:
        return _worker_main()
    if len(sys.argv) < 4:
        sys.stderr.write(
            "Usage: generate_video_flow.py --worker\n"
            "   or: generate_video_flow.py <prompt-file> <output-dir> <settings-json> [image...]\n"
        )
        return 2
    prompt_file, output_dir, settings_raw = sys.argv[1], sys.argv[2], sys.argv[3]
    images = sys.argv[4:]
    settings = json.loads(settings_raw) if settings_raw else {}
    try:
        from playwright.sync_api import sync_playwright
    except ImportError:
        _respond({"video": None, "rejected": False, "retryable": False,
                  "error": "Playwright is not installed."})
        return 1
    with open(prompt_file, encoding="utf-8") as handle:
        prompt = handle.read()
    with sync_playwright() as playwright:
        context, _, launch_err = _launch_context(
            playwright, bool(settings.get("useSystemChromeProfile", True))
        )
        if context is None:
            _respond({"video": None, "rejected": False, "error": launch_err})
            return 1
        try:
            page = context.pages[0] if context.pages else context.new_page()
            result, _ = _generate_once(context, page, prompt, images, output_dir, settings)
            _respond(result)
            return 0 if result.get("video") else 1
        finally:
            context.close()


if __name__ == "__main__":
    raise SystemExit(main())
