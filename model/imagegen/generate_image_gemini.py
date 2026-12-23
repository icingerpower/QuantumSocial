#!/usr/bin/env python3
"""Generates images via Gemini Web (https://gemini.google.com) using Google AI Ultra.

Provides a separate Gemini Web image quota pool (checking `cbettingerpro@gmail.com`
+ Ultra badge by default) in addition to CLI/API image generators such as Antigravity
(`gemini-nano-banana-3`).

Combines the proven Playwright persistent-profile worker lifecycle of
`model/videogen/generate_video_gemini.py` with the proven Gemini Web image workflow
of `/home/cedric/Applications/WebsiteEcom/skills-ai/gemini/gemini_cdp_runner.py`:
  - Strict account verification via `/u/<N>/app` probing + `a[aria-label*="@"]`
    + `Ultra` badge check (defaulting to `cbettingerpro@gmail.com`).
  - Native file input upload (`set_input_files`) with synthetic ClipboardEvent
    paste fallback into `.ql-editor` and attachment preview confirmation.
  - Selects `Créer une image` / `Create image` from the Tools menu.
  - Flattens newlines for Quill `.ql-editor`, submits prompt, waits for the new
    generated `<img>` in the latest `<model-response>`, and fetches full-resolution
    (`=s0`) image bytes in-page via `fetch(..., {credentials: 'include'})` +
    `FileReader` (avoiding Chrome 153's download bubble crash).
  - Deletes the Gemini conversation after finishing (`deleteChatOnFinish=true`).
  - Parses quota reset timestamps via `quota_reset_parser.py`.

Worker protocol (`--worker`, one JSON line per request on stdin -> one JSON line
on stdout; all logs to stderr and `/tmp/quantumsocial/gemini_image_*.log`):
  Request : {"promptFile": ..., "outputDir": ..., "imageCount": 1,
             "fileNames": ["out.png"], "referenceImages": [...], "settings": {...}}
  Response: {"images": [...], "error": str|null, "rejected": bool,
             "quotaExceeded": bool, "quotaResetAt": str|null, "retryAfterSec": int}
"""
from __future__ import annotations

import base64
import datetime
import io
import json
import os
import re
import sys
import time
from pathlib import Path

# Reuse shared quota_reset_parser from ../videogen
_VIDEOGEN_DIR = str((Path(__file__).resolve().parent.parent / "videogen").resolve())
if _VIDEOGEN_DIR not in sys.path:
    sys.path.insert(0, _VIDEOGEN_DIR)

from quota_reset_parser import extract_quota_context, parse_quota_reset  # noqa: E402

PROFILE_DIR = os.path.expanduser("~/.cache/quantumsocial/gemini-profile")
SYSTEM_CHROME_PROFILE = os.path.expanduser("~/.config/google-chrome")
ACCOUNT_INDEX_CACHE = os.path.expanduser("~/.cache/quantumsocial/gemini_web_accounts.json")
DEFAULT_ACCOUNT_EMAIL = "cbettingerpro@gmail.com"
GEMINI_BASE_URL = "https://gemini.google.com"
LOGIN_WAIT_TIMEOUT_S = 300
LOGIN_POLL_INTERVAL_S = 2

LOG_DIR = "/tmp/quantumsocial"
os.makedirs(LOG_DIR, exist_ok=True)
LOG_PATH = os.path.join(LOG_DIR, f"gemini_image_{int(time.time())}.log")

_SYSTEM_PROFILE_IN_USE = False

EMAIL_RE = re.compile(r"[a-zA-Z0-9._%+-]+@[a-zA-Z0-9.-]+\.[a-zA-Z]{2,}")

IMAGE_QUOTA_RE = re.compile(
    r"(reached your[^\n]{0,40}limit|daily limit|image[^\n]{0,30}limit|plus d'images|"
    r"n'avez plus d'images|limite quotidienne|trop de demandes|try again later|"
    r"réessayez plus tard|out of images|no more images|usage limit|limite d'utilisation|"
    r"can't generate more images|ne peux plus générer d'images)",
    re.IGNORECASE,
)

IMAGE_REFUSAL_RE = re.compile(
    r"(I can't generate|I cannot generate|I can't create|I cannot create|"
    r"Je ne peux pas créer|Je ne peux pas générer|règles de sécurité|safety policy|"
    r"content policy|unable to generate|personnes réelles|real people)",
    re.IGNORECASE,
)


def _log(msg: str) -> None:
    line = f"[{datetime.datetime.now().strftime('%H:%M:%S')}] [gemini_image] {msg}"
    print(line, file=sys.stderr, flush=True)
    try:
        with open(LOG_PATH, "a", encoding="utf-8") as fh:
            fh.write(line + "\n")
    except OSError:
        pass


def _respond(payload: dict) -> None:
    print(json.dumps(payload, ensure_ascii=False), flush=True)


def _load_account_map() -> dict[str, int]:
    try:
        data = json.loads(Path(ACCOUNT_INDEX_CACHE).read_text(encoding="utf-8"))
        if isinstance(data, dict):
            return {str(k).lower(): int(v) for k, v in data.items()}
    except Exception:
        pass
    return {
        "bcedrix@gmail.com": 0,
        "cbettingerpro@gmail.com": 1,
        "cbettingervente@gmail.com": 2,
    }


def _save_account_map(mapping: dict[str, int]) -> None:
    try:
        p = Path(ACCOUNT_INDEX_CACHE)
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(json.dumps(mapping, indent=2), encoding="utf-8")
    except Exception:
        pass


def _launch_browser(playwright, settings: dict):
    global _SYSTEM_PROFILE_IN_USE
    use_system = bool(settings.get("useSystemChromeProfile", True))
    os.makedirs(PROFILE_DIR, exist_ok=True)

    attempts = []
    if use_system and not _SYSTEM_PROFILE_IN_USE and os.path.isdir(SYSTEM_CHROME_PROFILE):
        attempts.append(("system Chrome (default profile)", "chrome", SYSTEM_CHROME_PROFILE))
    attempts.append(("system Chrome (dedicated profile)", "chrome", PROFILE_DIR))
    attempts.append(("Playwright Chromium (dedicated profile)", None, PROFILE_DIR))

    args = [
        "--disable-blink-features=AutomationControlled",
        "--no-first-run",
        "--no-default-browser-check",
    ]
    errors = []
    for note, channel, user_dir in attempts:
        try:
            kwargs = {
                "user_data_dir": user_dir,
                "headless": False,
                "args": args,
                "viewport": {"width": 1280, "height": 900},
            }
            if channel:
                kwargs["channel"] = channel
            context = playwright.chromium.launch_persistent_context(**kwargs)
            _log(f"launched browser: {note}")
            return context, note, None
        except Exception as exc:
            _log(f"launch failed ({note}): {exc}")
            errors.append(f"{note}: {exc}")
            low = str(exc).lower()
            if user_dir == SYSTEM_CHROME_PROFILE and (
                "existing browser session" in low
                or "session de navigateur existante" in low
                or "processsingleton" in low
            ):
                _SYSTEM_PROFILE_IN_USE = True
    return None, None, " | ".join(errors)


def _inspect_account(page) -> dict:
    return page.evaluate(
        r"""() => {
            const avatar = document.querySelector('a[aria-label*="@"]');
            const aria = avatar ? (avatar.getAttribute('aria-label') || '') : '';
            const m = aria.match(/[a-zA-Z0-9._%+-]+@[a-zA-Z0-9.-]+\.[a-zA-Z]{2,}/);
            const txt = document.body ? document.body.innerText : '';
            const editor = Boolean(document.querySelector('.ql-editor, [role="textbox"][contenteditable="true"]'));
            return {
                url: location.href,
                email: m ? m[0].toLowerCase() : '',
                aria,
                hasUltra: /\bUltra\b/.test(txt),
                editor,
                loggedOut: /Sign in|Se connecter|Connexion/.test(txt.slice(0, 600)) && !editor,
            };
        }"""
    )


def _wait_for_login_if_needed(page) -> bool:
    deadline = time.time() + LOGIN_WAIT_TIMEOUT_S
    while time.time() < deadline:
        try:
            info = _inspect_account(page)
        except Exception:
            time.sleep(LOGIN_POLL_INTERVAL_S)
            continue
        if info.get("editor"):
            return True
        time.sleep(LOGIN_POLL_INTERVAL_S)
    return False


def _navigate_and_verify_account(page, target_email: str, require_ultra: bool) -> tuple[int, dict]:
    """Ensure Gemini is open on `target_email` (default cbettingerpro@gmail.com) and has Ultra if required."""
    target_low = (target_email or DEFAULT_ACCOUNT_EMAIL).strip().lower()
    acct_map = _load_account_map()
    candidates = []
    if target_low in acct_map:
        candidates.append(int(acct_map[target_low]))
    for idx in range(6):
        if idx not in candidates:
            candidates.append(idx)

    seen_emails: dict[int, str] = {}
    for idx in candidates:
        url = f"{GEMINI_BASE_URL}/u/{idx}/app"
        _log(f"probing {url} for {target_low}")
        try:
            page.goto(url, wait_until="domcontentloaded", timeout=60000)
        except Exception as exc:
            _log(f"navigation warning for {url}: {exc}")
            continue

        info = {}
        for _ in range(15):
            time.sleep(1.0)
            try:
                info = _inspect_account(page)
            except Exception:
                continue
            if info.get("email") and info.get("editor"):
                break
            if info.get("loggedOut"):
                break

        if info.get("loggedOut") and idx == candidates[0]:
            _log("not signed in — waiting for interactive Google login in browser window...")
            if _wait_for_login_if_needed(page):
                info = _inspect_account(page)

        em = (info.get("email") or "").lower()
        if em:
            seen_emails[idx] = em
            acct_map[em] = idx
            _save_account_map(acct_map)

        # Match target email (or any Ultra account if target_email was left blank)
        email_ok = (not target_low) or (em == target_low)
        if email_ok and info.get("editor"):
            if require_ultra and not info.get("hasUltra"):
                for _ in range(5):
                    time.sleep(1.2)
                    try:
                        info = _inspect_account(page)
                    except Exception:
                        continue
                    if info.get("hasUltra"):
                        break
            if require_ultra and not info.get("hasUltra"):
                if target_low:
                    raise RuntimeError(
                        f"Account {target_low} found at /u/{idx}/app but Google AI Ultra badge was NOT visible."
                    )
                continue
            _log(f"verified Gemini account {em} at /u/{idx}/app (ultra={info.get('hasUltra')})")
            return idx, info

    raise RuntimeError(
        f"Target Gemini Ultra account '{target_low}' not found in browser profile (seen: {seen_emails})."
    )


def _select_create_image_tool(page) -> bool:
    res = page.evaluate(
        r"""async () => {
            const clickVisible = (el) => {
                if (!el) return false;
                const r = el.getBoundingClientRect();
                if (r.width <= 0 || r.height <= 0) return false;
                el.click();
                return true;
            };
            const alreadyChip = Array.from(document.querySelectorAll('button, [role="button"], mat-chip')).some(el => {
                const r = el.getBoundingClientRect();
                const t = (el.innerText || el.getAttribute('aria-label') || '').trim();
                return r.height > 0 && r.top > 250 && /^(Image|Créer une image|Create image|Imagen)/i.test(t)
                    && (el.getAttribute('aria-pressed') === 'true'
                        || /deselect|désélectionner|supprimer/i.test(el.getAttribute('aria-label') || ''));
            });
            if (alreadyChip) return {ok: true, note: 'already_selected'};

            const toolsBtn = Array.from(document.querySelectorAll('button')).find(b => {
                const r = b.getBoundingClientRect();
                const label = ((b.innerText || '') + ' ' + (b.getAttribute('aria-label') || '')).trim();
                return r.width > 0 && r.height > 0 && r.top > 220 && /importation et outils|outils|tools/i.test(label);
            });
            if (!toolsBtn) return {ok: false, note: 'tools_button_not_found'};
            toolsBtn.click();
            await new Promise(r => setTimeout(r, 700));

            const overlays = Array.from(document.querySelectorAll('.cdk-overlay-pane, [role="menu"], mat-menu, .mat-mdc-menu-panel'));
            let target = null;
            for (const ov of overlays) {
                const items = Array.from(ov.querySelectorAll('button, [role="menuitem"], [role="option"], mat-list-item, li, div, span'));
                const hit = items.find(el => {
                    const r = el.getBoundingClientRect();
                    if (r.width <= 0 || r.height <= 0) return false;
                    const t = (el.innerText || '').trim();
                    return /^(Créer une image|Create image|Create images|Créer des images)$/i.test(t);
                });
                if (hit) {
                    target = hit.closest('button, [role="menuitem"], [role="option"], mat-list-item, li, [tabindex]') || hit;
                    break;
                }
            }
            if (!target) {
                document.dispatchEvent(new KeyboardEvent('keydown', {key: 'Escape', bubbles: true}));
                return {ok: false, note: 'create_image_item_not_found'};
            }
            const disabled = target.disabled || target.getAttribute('aria-disabled') === 'true';
            if (disabled) {
                document.dispatchEvent(new KeyboardEvent('keydown', {key: 'Escape', bubbles: true}));
                return {ok: false, note: 'create_image_disabled'};
            }
            clickVisible(target);
            await new Promise(r => setTimeout(r, 600));
            return {ok: true, note: 'clicked_create_image'};
        }"""
    )
    _log(f"tool select: {res}")
    return bool(res and res.get("ok"))


def _attachment_count(page) -> int:
    return int(page.evaluate(
        r"""() => {
            const imgs = Array.from(document.querySelectorAll(
                'file-preview img, [class*="file-preview"] img, [class*="attachment"] img, uploader-file-preview img, img[src^="blob:"]'
            ));
            return imgs.filter(img => {
                if (img.closest('user-query, model-response, [data-message-id]')) return false;
                const box = img.getBoundingClientRect();
                const preview = img.closest('file-preview, [class*="file-preview"], [class*="attachment"], uploader-file-preview');
                const busy = preview && preview.querySelector('[role="progressbar"], [aria-busy="true"], mat-spinner');
                return box.width > 0 && box.height > 0 && img.complete && img.naturalWidth > 0 && !busy;
            }).length;
        }"""
    ) or 0)


def _attach_image(page, image_path: str) -> bool:
    p = Path(image_path).resolve()
    if not p.is_file():
        raise FileNotFoundError(f"Reference image not found: {p}")
    before = _attachment_count(page)

    selectors = (
        'input[type="file"][accept*="image"]',
        'input[type="file"][name="Filedata"]',
        'images-files-uploader input[type="file"]',
        'input[type="file"]',
    )
    for sel in selectors:
        try:
            loc = page.locator(sel)
            if loc.count() <= 0:
                continue
            loc.first.set_input_files(str(p), timeout=10000)
            for _ in range(24):
                time.sleep(0.5)
                if _attachment_count(page) > before:
                    _log(f"attached {p.name} via {sel}")
                    return True
        except Exception as exc:
            _log(f"set_input_files via {sel} failed: {exc}")

    # Fallback: synthetic ClipboardEvent paste into .ql-editor
    _log(f"falling back to ClipboardEvent paste for {p.name}")
    b64 = base64.b64encode(p.read_bytes()).decode("ascii")
    mime = "image/png" if p.suffix.lower() == ".png" else "image/jpeg"
    page.evaluate(
        """([b64, name, mime]) => {
            const editor = document.querySelector('.ql-editor, [role="textbox"][contenteditable="true"]');
            if (!editor) return false;
            editor.focus();
            const bin = atob(b64);
            const arr = new Uint8Array(bin.length);
            for (let i = 0; i < bin.length; i++) arr[i] = bin.charCodeAt(i);
            const file = new File([arr], name, {type: mime});
            const dt = new DataTransfer();
            dt.items.add(file);
            const ev = new ClipboardEvent('paste', {bubbles: true, cancelable: true, clipboardData: dt});
            editor.dispatchEvent(ev);
            return true;
        }""",
        [b64, p.name, mime],
    )
    for _ in range(30):
        time.sleep(0.5)
        if _attachment_count(page) > before:
            _log(f"attached {p.name} via ClipboardEvent paste")
            return True
    return False


def _snapshot_generated_images(page) -> dict:
    return page.evaluate(
        r"""() => {
            const responses = Array.from(document.querySelectorAll('model-response'));
            const srcs = [];
            for (const resp of responses) {
                for (const img of resp.querySelectorAll('img')) {
                    const s = img.currentSrc || img.src || '';
                    if (s && img.naturalWidth >= 256) srcs.push(s);
                }
            }
            return {responseCount: responses.length, srcs};
        }"""
    )


def _submit_prompt(page, prompt: str) -> bool:
    clean_prompt = re.sub(r"\s+", " ", prompt or "").strip()
    res = page.evaluate(
        """async (cleanPrompt) => {
            const editors = Array.from(document.querySelectorAll('.ql-editor, [role="textbox"][contenteditable="true"]'))
                .filter(el => {
                    const r = el.getBoundingClientRect();
                    return r.width > 0 && r.height > 0;
                });
            const editor = editors[editors.length - 1];
            if (!editor) return {ok: false, reason: 'editor_not_found'};
            editor.scrollIntoView({block: 'center'});
            editor.click();
            editor.focus();
            await new Promise(r => setTimeout(r, 250));

            const sel = window.getSelection();
            const range = document.createRange();
            range.selectNodeContents(editor);
            sel.removeAllRanges();
            sel.addRange(range);
            document.execCommand('delete', false, null);
            document.execCommand('insertText', false, cleanPrompt);
            if ((editor.innerText || '').trim().length < Math.max(10, Math.floor(cleanPrompt.length / 2))) {
                editor.textContent = cleanPrompt;
            }
            editor.dispatchEvent(new InputEvent('input', {bubbles: true, inputType: 'insertText', data: ' '}));
            await new Promise(r => setTimeout(r, 800));

            const findSend = () => Array.from(document.querySelectorAll('button')).find(b => {
                const r = b.getBoundingClientRect();
                if (r.width <= 0 || r.height <= 0) return false;
                if (b.disabled || b.getAttribute('aria-disabled') === 'true') return false;
                const label = ((b.getAttribute('aria-label') || '') + ' ' + (b.innerText || '')).trim();
                const isSendClass = (b.className || '').toString().includes('send-button');
                const hasSendIcon = Boolean(b.querySelector('mat-icon[fonticon="send"], mat-icon[data-mat-icon-name="send"]'));
                return (isSendClass || hasSendIcon || /(envoyer|send|submit)/i.test(label))
                    && !/dicter|micro/i.test(label);
            });

            let btn = null;
            for (let i = 0; i < 20; i++) {
                btn = findSend();
                if (btn) break;
                await new Promise(r => setTimeout(r, 300));
            }
            if (btn) {
                btn.click();
            } else {
                editor.focus();
                editor.dispatchEvent(new KeyboardEvent('keydown', {key: 'Enter', code: 'Enter', keyCode: 13, which: 13, bubbles: true, cancelable: true}));
            }
            await new Promise(r => setTimeout(r, 1400));
            const remaining = (editor.innerText || '').trim();
            const stopVisible = Array.from(document.querySelectorAll('button')).some(b => {
                const r = b.getBoundingClientRect();
                const label = (b.getAttribute('aria-label') || '').trim();
                return r.width > 0 && r.height > 0 && /(arrêter|interrompre|stop)/i.test(label);
            });
            return {ok: Boolean(btn) || remaining.length === 0 || stopVisible, clickedBtn: Boolean(btn), stopVisible};
        }""",
        clean_prompt,
    )
    _log(f"submit: {res}")
    return bool(res and res.get("ok"))


def _wait_and_fetch_new_image(page, prev_response_count: int, prev_srcs: set[str], timeout_s: int):
    """Returns (status, payload):
    status in ("ok", "quota", "rejected", "error").
    """
    deadline = time.time() + timeout_s
    stable_ticks = 0
    text_only_ticks = 0
    prev_text = ""
    chosen_src = None
    last_text = ""

    while time.time() < deadline:
        time.sleep(2.0)
        st = page.evaluate(
            """(prevCount) => {
                const responses = Array.from(document.querySelectorAll('model-response'));
                const stopVisible = Array.from(document.querySelectorAll('button')).some(b => {
                    const r = b.getBoundingClientRect();
                    if (r.width <= 0 || r.height <= 0) return false;
                    const label = ((b.getAttribute('aria-label') || '') + ' ' + (b.innerText || '')).trim();
                    const hasStopIcon = Boolean(b.querySelector('mat-icon[fonticon="stop"], mat-icon[data-mat-icon-name="stop"], .stop-icon, [class*="stop"]'));
                    return /(arrêter|interrompre|stop)/i.test(label) || hasStopIcon;
                });
                const clone = document.body.cloneNode(true);
                clone.querySelectorAll('model-response').forEach(el => el.remove());
                const bannerText = (clone.innerText || '').slice(0, 2000);
                if (responses.length <= prevCount) {
                    return {status: 'waiting', stopVisible, busy: true, bannerText};
                }
                const latest = responses[responses.length - 1];
                const text = (latest.innerText || '').trim();
                const hasSpinner = Boolean(latest.querySelector(
                    '[role="progressbar"], [aria-busy="true"], mat-spinner, mat-progress-bar, .loading, .shimmer, [class*="loading"], [class*="skeleton"], [class*="pending"]'
                ));
                const thinkingText = /(Formulating|Generating|Creating|Thinking|Analys|Génération|Création|Réflexion|Veuillez patienter|Just a sec)/i.test(text);
                const imgs = Array.from(latest.querySelectorAll('img')).map(img => ({
                    src: img.currentSrc || img.src || '',
                    w: img.naturalWidth || 0,
                    h: img.naturalHeight || 0,
                    alt: img.alt || '',
                })).filter(x => x.src && x.w >= 384 && x.h >= 384 && !/avatar|profile|icon|logo/i.test(x.src + ' ' + x.alt));
                return {
                    status: 'has_response',
                    stopVisible,
                    busy: stopVisible || hasSpinner || thinkingText,
                    imgs,
                    text: text.slice(0, 1000),
                    bannerText,
                };
            }""",
            prev_response_count,
        )

        banner = st.get("bannerText") or ""
        qm_banner = IMAGE_QUOTA_RE.search(banner)
        if qm_banner:
            return "quota", extract_quota_context(banner, qm_banner.group(0))

        if st.get("status") != "has_response":
            continue

        last_text = st.get("text") or ""
        stop_vis = bool(st.get("stopVisible"))
        busy = bool(st.get("busy"))
        new_imgs = [im for im in (st.get("imgs") or []) if im["src"] not in prev_srcs]
        if new_imgs:
            chosen_src = new_imgs[-1]["src"]
            if not stop_vis:
                stable_ticks += 1
                if stable_ticks >= 2:
                    _log(f"generated image ready: {new_imgs[-1]['w']}x{new_imgs[-1]['h']}")
                    break
            else:
                stable_ticks = 0
        elif not busy and last_text:
            qm = IMAGE_QUOTA_RE.search(last_text)
            if qm:
                return "quota", extract_quota_context(last_text, qm.group(0))
            if IMAGE_REFUSAL_RE.search(last_text):
                return "rejected", last_text[:300]
            if last_text == prev_text and len(last_text) > 30:
                text_only_ticks += 1
            else:
                text_only_ticks = 0
                prev_text = last_text
            if text_only_ticks >= 12:
                return "error", f"Gemini returned text instead of an image: {last_text[:280]}"
        else:
            text_only_ticks = 0
            prev_text = last_text

    if not chosen_src:
        return "error", f"Timed out waiting for Gemini Web image ({timeout_s}s). Last text: {last_text[:200]}"

    fetched = page.evaluate(
        """async (origUrl) => {
            const fullUrl = origUrl.includes('googleusercontent.com')
                ? origUrl.replace(/=[a-zA-Z0-9_-]+$/, '=s0')
                : origUrl;
            const tryFetch = async (u) => {
                const resp = await fetch(u, {credentials: 'include'});
                if (!resp.ok) throw new Error('HTTP ' + resp.status);
                const blob = await resp.blob();
                if (!blob.size) throw new Error('empty blob');
                const dataUrl = await new Promise((resolve, reject) => {
                    const fr = new FileReader();
                    fr.onload = () => resolve(fr.result);
                    fr.onerror = () => reject(new Error('FileReader failed'));
                    fr.readAsDataURL(blob);
                });
                return {ok: true, url: u, mime: blob.type, b64: String(dataUrl).split(',', 2)[1]};
            };
            try {
                return await tryFetch(fullUrl);
            } catch (e1) {
                try {
                    return await tryFetch(origUrl);
                } catch (e2) {
                    const imgs = Array.from(document.querySelectorAll('model-response img'));
                    const img = imgs.find(i => (i.currentSrc || i.src) === origUrl);
                    if (!img) return {ok: false, err: String(e1) + ' | ' + String(e2)};
                    const c = document.createElement('canvas');
                    c.width = img.naturalWidth;
                    c.height = img.naturalHeight;
                    c.getContext('2d').drawImage(img, 0, 0);
                    const durl = c.toDataURL('image/png');
                    return {ok: true, url: 'canvas', mime: 'image/png', b64: durl.split(',', 2)[1]};
                }
            }
        }""",
        chosen_src,
    )
    if not fetched or not fetched.get("ok") or not fetched.get("b64"):
        return "error", f"Failed to fetch generated Gemini image bytes: {fetched}"
    return "ok", base64.b64decode(fetched["b64"])


def _save_image_bytes(raw_bytes: bytes, out_path: Path) -> None:
    out_path.parent.mkdir(parents=True, exist_ok=True)
    suffix = out_path.suffix.lower()
    try:
        from PIL import Image
        im = Image.open(io.BytesIO(raw_bytes))
        if suffix in (".jpg", ".jpeg"):
            im.convert("RGB").save(out_path, format="JPEG", quality=93, optimize=True)
        else:
            im.convert("RGBA" if im.mode in ("RGBA", "LA") else "RGB").save(out_path, format="PNG")
        return
    except Exception as exc:
        _log(f"PIL decode/save fallback ({exc}) — writing raw bytes")
    out_path.write_bytes(raw_bytes)


def _delete_current_chat(page) -> bool:
    try:
        res = page.evaluate(
            r"""async () => {
                const m = location.href.match(/\/app\/([a-zA-Z0-9_-]{6,})/);
                if (!m) return {deleted: false, reason: 'no_chat_id'};
                const chatId = m[1];
                const isVis = (el) => {
                    if (!el) return false;
                    const r = el.getBoundingClientRect();
                    return r.width > 0 && r.height > 0;
                };
                const clickDeleteAndConfirm = async () => {
                    await new Promise(r => setTimeout(r, 400));
                    const overlays = Array.from(document.querySelectorAll('.cdk-overlay-pane, [role="menu"], mat-menu, .mat-mdc-menu-panel'));
                    let delBtn = null;
                    for (const ov of overlays) {
                        const items = Array.from(ov.querySelectorAll('button, [role="menuitem"], li'));
                        delBtn = items.find(el => isVis(el) && /\b(supprimer|delete)\b/i.test((el.innerText || el.getAttribute('aria-label') || '').trim()));
                        if (delBtn) break;
                    }
                    if (!delBtn) return false;
                    delBtn.click();
                    await new Promise(r => setTimeout(r, 550));
                    const dialogs = Array.from(document.querySelectorAll('[role="dialog"], mat-dialog-container, .cdk-overlay-pane'));
                    for (const dlg of dialogs.reverse()) {
                        const btns = Array.from(dlg.querySelectorAll('button'));
                        const confirmBtn = btns.find(b => isVis(b) && /\b(supprimer|delete)\b/i.test((b.innerText || '').trim()) && !/\b(annuler|cancel)\b/i.test((b.innerText || '').trim()));
                        if (confirmBtn) {
                            confirmBtn.click();
                            await new Promise(r => setTimeout(r, 1200));
                            return true;
                        }
                    }
                    return false;
                };

                const headerSels = [
                    'conversation-actions button[data-test-id="actions-menu-button"]',
                    'button[data-test-id="conversation-actions-menu-button"]',
                    'conversation-actions button',
                    'button[aria-label*="options de la discussion" i]',
                    'button[aria-label*="conversation options" i]',
                ];
                for (const sel of headerSels) {
                    const cands = Array.from(document.querySelectorAll(sel)).filter(el =>
                        isVis(el) && !el.closest('nav, aside, conversations-list, user-query, model-response') && el.getBoundingClientRect().top < 160
                    );
                    if (cands.length) {
                        cands[0].click();
                        if (await clickDeleteAndConfirm()) return {deleted: true, strategy: 'header'};
                        document.dispatchEvent(new KeyboardEvent('keydown', {key: 'Escape', bubbles: true}));
                        await new Promise(r => setTimeout(r, 250));
                    }
                }
                const firstMore = Array.from(document.querySelectorAll('button[aria-label^="Autres options pour" i], button[aria-label^="More options for" i]')).find(isVis);
                if (firstMore) {
                    const row = firstMore.closest('.conversation-items-container, [class*="conversation"], li, div');
                    if (row && (row.innerHTML.includes(chatId) || row.querySelector('.selected, [aria-current="page"]'))) {
                        firstMore.click();
                        if (await clickDeleteAndConfirm()) return {deleted: true, strategy: 'sidebar'};
                    }
                }
                return {deleted: false, reason: 'not_found'};
            }"""
        )
        _log(f"delete_chat: {res}")
        return bool(res and res.get("deleted"))
    except Exception as exc:
        _log(f"delete_chat error: {exc}")
        return False


def _handle_request(context, page, req: dict):
    prompt_file = req.get("promptFile") or ""
    output_dir = req.get("outputDir") or ""
    settings = req.get("settings") or {}
    ref_images = [p for p in (req.get("referenceImages") or []) if os.path.isfile(p)]
    image_count = max(1, int(req.get("imageCount") or 1))
    file_names = req.get("fileNames") or []
    if len(file_names) < image_count:
        file_names = [
            ("image.png" if image_count == 1 else f"image_{i:02d}.png")
            for i in range(1, image_count + 1)
        ]

    if not prompt_file or not os.path.isfile(prompt_file):
        return {"images": [], "error": "Prompt file missing.", "rejected": False, "quotaExceeded": False}, page
    prompt = Path(prompt_file).read_text(encoding="utf-8").strip()
    if not prompt:
        return {"images": [], "error": "Prompt file is empty.", "rejected": False, "quotaExceeded": False}, page

    account_email = str(settings.get("accountEmail") or DEFAULT_ACCOUNT_EMAIL).strip()
    require_ultra = bool(settings.get("requireUltra", True))
    delete_chat = bool(settings.get("deleteChatOnFinish", True))
    timeout_s = max(60, int(settings.get("generationTimeoutSec", 180)))

    if page is None or page.is_closed():
        page = context.pages[0] if context.pages else context.new_page()

    try:
        _navigate_and_verify_account(page, account_email, require_ultra)
    except Exception as exc:
        return {
            "images": [],
            "error": str(exc),
            "rejected": False,
            "quotaExceeded": False,
        }, page

    saved_paths: list[str] = []
    try:
        for idx in range(image_count):
            if idx == 0:
                _select_create_image_tool(page)
                for rpath in ref_images:
                    if not _attach_image(page, rpath):
                        return {
                            "images": saved_paths,
                            "error": f"Failed to attach reference image to Gemini Web: {rpath}",
                            "rejected": False,
                            "quotaExceeded": False,
                        }, page

            shot_prompt = prompt if image_count == 1 else (
                f"{prompt} (Image {idx + 1} of {image_count} in a coherent series — keep the same characters, lighting, and visual style.)"
            )
            snap = _snapshot_generated_images(page)
            prev_count = int(snap.get("responseCount") or 0)
            prev_srcs = set(snap.get("srcs") or [])

            if not _submit_prompt(page, shot_prompt):
                return {
                    "images": saved_paths,
                    "error": "Could not submit image prompt in Gemini Web composer.",
                    "rejected": False,
                    "quotaExceeded": False,
                }, page

            status, payload = _wait_and_fetch_new_image(page, prev_count, prev_srcs, timeout_s)
            if status == "quota":
                reset_iso, retry_after = parse_quota_reset(str(payload))
                return {
                    "images": saved_paths,
                    "error": f"Gemini Web image quota reached: {payload}",
                    "rejected": False,
                    "quotaExceeded": True,
                    "quotaResetAt": reset_iso,
                    "retryAfterSec": retry_after,
                }, page
            if status == "rejected":
                return {
                    "images": saved_paths,
                    "error": f"Gemini Web refused image prompt: {payload}",
                    "rejected": True,
                    "quotaExceeded": False,
                }, page
            if status != "ok":
                return {
                    "images": saved_paths,
                    "error": str(payload),
                    "rejected": False,
                    "quotaExceeded": False,
                }, page

            out_path = Path(output_dir) / file_names[idx]
            _save_image_bytes(payload, out_path)
            saved_paths.append(str(out_path.resolve()))
            _log(f"saved Gemini Web image {idx + 1}/{image_count} -> {out_path}")
            if idx + 1 < image_count:
                time.sleep(2.5)

        return {
            "images": saved_paths,
            "error": None,
            "rejected": False,
            "quotaExceeded": False,
        }, page
    finally:
        if delete_chat and page and not page.is_closed():
            _delete_current_chat(page)


def _worker_main() -> int:
    try:
        from playwright.sync_api import sync_playwright
    except ImportError:
        _respond({
            "images": [],
            "error": "Playwright is not installed (pip install playwright && playwright install chromium).",
            "rejected": False,
            "quotaExceeded": False,
        })
        return 1

    _log("worker started; waiting for JSON requests on stdin")
    playwright = sync_playwright().start()
    context = None
    page = None
    try:
        for raw_line in sys.stdin:
            line = raw_line.strip()
            if not line:
                continue
            try:
                req = json.loads(line)
            except json.JSONDecodeError as exc:
                _respond({"images": [], "error": f"Malformed request JSON: {exc}", "rejected": False, "quotaExceeded": False})
                continue

            settings = req.get("settings") or {}
            if context is None:
                context, _, launch_err = _launch_browser(playwright, settings)
                if context is None:
                    _respond({"images": [], "error": f"Could not launch browser: {launch_err}", "rejected": False, "quotaExceeded": False})
                    continue

            try:
                res, page = _handle_request(context, page, req)
                _respond(res)
            except Exception as exc:
                _log(f"request crashed: {exc}")
                _respond({"images": [], "error": str(exc), "rejected": False, "quotaExceeded": False})
                try:
                    context.close()
                except Exception:
                    pass
                context = None
                page = None
    finally:
        if context is not None:
            try:
                context.close()
            except Exception:
                pass
        try:
            playwright.stop()
        except Exception:
            pass
    return 0


if __name__ == "__main__":
    if "--worker" in sys.argv:
        sys.exit(_worker_main())
    print("Usage: generate_image_gemini.py --worker", file=sys.stderr)
    sys.exit(2)
