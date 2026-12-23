"""Extract quota / rate-limit reset timestamps from Gemini, Flow, and Grok notices.

Supports French and English banners such as:
  - "Vous n'avez plus de vidéos pour le moment. Les vidéos seront de nouveau disponibles le 24 décembre à 14h30."
  - "You've reached your daily limit. Videos will be available again on Dec 24 at 2:30 PM."
  - "Daily limit reached. Try again tomorrow at 9:00 AM."
  - "Limit resets at 18:45."
  - "Next reset: December 30, 11:25"
  - "Try again in 2 hours 15 minutes." / "Réessayez dans 45 minutes."
"""
from __future__ import annotations

import datetime
import re

_MONTHS = {
    # English
    "jan": 1, "january": 1,
    "feb": 2, "february": 2,
    "mar": 3, "march": 3,
    "apr": 4, "april": 4,
    "may": 5,
    "jun": 6, "june": 6,
    "jul": 7, "july": 7,
    "aug": 8, "august": 8,
    "sep": 9, "sept": 9, "september": 9,
    "oct": 10, "october": 10,
    "nov": 11, "november": 11,
    "dec": 12, "december": 12,
    # French (accented & ascii)
    "janv": 1, "janvier": 1,
    "fév": 2, "fev": 2, "févr": 2, "fevr": 2, "février": 2, "fevrier": 2,
    "mars": 3,
    "avr": 4, "avril": 4,
    "mai": 5,
    "juin": 6,
    "juil": 7, "juill": 7, "juillet": 7,
    "août": 8, "aout": 8,
    "septembre": 9,
    "octobre": 10,
    "novembre": 11,
    "déc": 12, "décembre": 12, "decembre": 12,
}

_MONTH_PATTERN = "|".join(sorted(_MONTHS.keys(), key=len, reverse=True))

_TIME_PART = r"(?P<hour>\d{1,2})\s*(?:(?::|h)\s*(?P<minute>\d{2})|\s*h(?![a-z]))?\s*(?P<ampm>am|pm)?"

# 1. Day Month [Year] [at/à/,] Time  (e.g. "le 24 décembre à 14h30", "24 Dec 2026 at 2:30 PM")
_DMY_RE = re.compile(
    rf"\b(?P<day>\d{{1,2}})(?:er|st|nd|rd|th)?\s+"
    rf"(?P<month>{_MONTH_PATTERN})\.?(?:\s*,?\s*(?P<year>20\d{{2}}))?"
    rf"(?:\s*(?:à|a|at|,|-)\s*{_TIME_PART})?",
    re.IGNORECASE,
)

# 2. Month Day [, Year] [at/à/,] Time  (e.g. "December 30, 11:25", "Dec 24 at 2:30 PM")
_MDY_RE = re.compile(
    rf"\b(?P<month>{_MONTH_PATTERN})\.?\s+(?P<day>\d{{1,2}})(?:st|nd|rd|th)?"
    rf"(?:\s*,?\s*(?P<year>20\d{{2}}))?"
    rf"(?:\s*(?:à|a|at|,|-)\s*{_TIME_PART})?",
    re.IGNORECASE,
)

# 3. Tomorrow / Demain + Time
_TOMORROW_RE = re.compile(
    rf"\b(?:tomorrow|demain)\b[^\n\r\d]{{0,24}}?(?:(?:at|à|a)\s*)?{_TIME_PART}",
    re.IGNORECASE,
)

# 4. Relative duration ("in 2 hours 15 minutes", "dans 45 minutes", "in 1h 30m")
_REL_RE = re.compile(
    r"\b(?:in|dans|after|après|apres|retry\s+after)\s+"
    r"(?:(?P<days>\d+)\s*(?:days?|jours?|j)\b\s*(?:and|et)?\s*)?"
    r"(?:(?P<hours>\d+)\s*(?:hours?|heures?|hrs?|h)\b\s*(?:and|et)?\s*)?"
    r"(?:(?P<mins>\d+)\s*(?:minutes?|mins?|min|m)\b\s*(?:and|et)?\s*)?"
    r"(?:(?P<secs>\d+)\s*(?:seconds?|secondes?|secs?|s)\b)?",
    re.IGNORECASE,
)

# 5. Contextual time-only ("resets at 6:00 PM", "disponibles à 18h30", "try again at 14:15")
_CTX_TIME_RE = re.compile(
    rf"(?:resets?|available(?:\s+again)?|disponibles?|try\s+again|réessayez|reessayez|"
    rf"after|après|apres|until|jusqu['’]à|next\s+reset)\s*(?:at|à|a|:)?\s*{_TIME_PART}",
    re.IGNORECASE,
)


def _normalize_hour_minute(hour_s: str | None, minute_s: str | None, ampm_s: str | None) -> tuple[int, int] | None:
    if not hour_s:
        return None
    hour = int(hour_s)
    minute = int(minute_s) if minute_s is not None else 0
    if minute < 0 or minute > 59:
        return None
    if ampm_s:
        ap = ampm_s.lower()
        if hour < 1 or hour > 12:
            return None
        if ap == "pm" and hour != 12:
            hour += 12
        elif ap == "am" and hour == 12:
            hour = 0
    else:
        if hour < 0 or hour > 23:
            return None
    return hour, minute


def _to_result(dt: datetime.datetime, now: datetime.datetime) -> tuple[str | None, int]:
    delta_s = int((dt - now).total_seconds())
    # Ignore past timestamps or absurdly distant dates (> 35 days).
    if delta_s <= 0 or delta_s > 35 * 86400:
        return None, -1
    utc_dt = dt.astimezone(datetime.timezone.utc)
    return utc_dt.strftime("%Y-%m-%dT%H:%M:%SZ"), delta_s


def _resolve_month_day(
    month_token: str,
    day_s: str,
    year_s: str | None,
    hour_s: str | None,
    minute_s: str | None,
    ampm_s: str | None,
    now: datetime.datetime,
) -> datetime.datetime | None:
    month = _MONTHS.get(month_token.lower().rstrip("."))
    if not month:
        return None
    day = int(day_s)
    if day < 1 or day > 31:
        return None
    hm = _normalize_hour_minute(hour_s, minute_s, ampm_s)
    if hm is None:
        # Require an explicit time component if no year is present, to avoid false matches
        # on random text like "March 5" unless it truly specifies a time.
        if year_s is None:
            return None
        hour, minute = 0, 0
    else:
        hour, minute = hm

    year = int(year_s) if year_s else now.year
    try:
        candidate = datetime.datetime(year, month, day, hour, minute, 0, tzinfo=now.tzinfo)
    except ValueError:
        return None

    # Handle Dec -> Jan rollover when year is omitted (e.g. now=Dec 31, reset="Jan 1 at 10:00").
    if not year_s and (candidate - now).total_seconds() < -12 * 3600:
        try:
            candidate = datetime.datetime(year + 1, month, day, hour, minute, 0, tzinfo=now.tzinfo)
        except ValueError:
            return None
    return candidate


def extract_quota_context(text: str, marker: str, max_chars: int = 340) -> str:
    """Return a clean multi-sentence snippet around `marker` preserving any reset time on the next line."""
    if not text:
        return ""
    idx = text.lower().find((marker or "").lower())
    if idx < 0:
        return " ".join(text[:max_chars].split())
    start = max(0, idx - 40)
    snippet = text[start:idx + max_chars]
    lines = [ln.strip() for ln in snippet.splitlines() if ln.strip()]
    return " ".join(lines[:3])[:max_chars].strip()


def parse_quota_reset(text: str, now: datetime.datetime | None = None) -> tuple[str | None, int]:
    """Parse a quota/rate-limit notice into (iso_utc_str, retry_after_sec).

    Returns (None, -1) if no concrete reset date/time or relative delay is found.
    """
    if not text:
        return None, -1

    if now is None:
        now = datetime.datetime.now().astimezone()
    elif now.tzinfo is None:
        now = now.replace(tzinfo=datetime.datetime.now().astimezone().tzinfo)

    # 1. Explicit date + time (French "24 décembre à 14h30" or English "December 30, 11:25")
    for pattern in (_DMY_RE, _MDY_RE):
        for m in pattern.finditer(text):
            # Must have at least a time component (hour + either minute, 'h', or am/pm)
            if not m.group("hour"):
                continue
            has_time_sep = (
                m.group("minute") is not None
                or m.group("ampm") is not None
                or "h" in m.group(0).lower().split(m.group("hour"))[-1][:3]
            )
            if not has_time_sep:
                continue
            cand = _resolve_month_day(
                m.group("month"), m.group("day"), m.group("year"),
                m.group("hour"), m.group("minute"), m.group("ampm"), now,
            )
            if cand is not None:
                iso, sec = _to_result(cand, now)
                if iso:
                    return iso, sec

    # 2. Tomorrow / Demain + time
    m = _TOMORROW_RE.search(text)
    if m and m.group("hour"):
        hm = _normalize_hour_minute(m.group("hour"), m.group("minute"), m.group("ampm"))
        if hm is not None:
            tomorrow = (now + datetime.timedelta(days=1)).date()
            cand = datetime.datetime(tomorrow.year, tomorrow.month, tomorrow.day, hm[0], hm[1], 0, tzinfo=now.tzinfo)
            iso, sec = _to_result(cand, now)
            if iso:
                return iso, sec

    # 3. Relative duration ("in 2 hours", "dans 45 minutes")
    for m in _REL_RE.finditer(text):
        days = int(m.group("days") or 0)
        hours = int(m.group("hours") or 0)
        mins = int(m.group("mins") or 0)
        secs = int(m.group("secs") or 0)
        total = days * 86400 + hours * 3600 + mins * 60 + secs
        if total > 0:
            cand = now + datetime.timedelta(seconds=total)
            iso, sec = _to_result(cand, now)
            if iso:
                return iso, sec

    # 4. Contextual time-only ("resets at 6:00 PM", "disponibles à 18h30")
    for m in _CTX_TIME_RE.finditer(text):
        if not m.group("hour"):
            continue
        has_time_sep = (
            m.group("minute") is not None
            or m.group("ampm") is not None
            or "h" in m.group(0).lower()
        )
        if not has_time_sep:
            continue
        hm = _normalize_hour_minute(m.group("hour"), m.group("minute"), m.group("ampm"))
        if hm is None:
            continue
        cand = now.replace(hour=hm[0], minute=hm[1], second=0, microsecond=0)
        if cand <= now:
            cand = cand + datetime.timedelta(days=1)
        iso, sec = _to_result(cand, now)
        if iso:
            return iso, sec

    return None, -1
