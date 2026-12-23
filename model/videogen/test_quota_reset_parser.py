import datetime
import unittest

from quota_reset_parser import extract_quota_context, parse_quota_reset


class TestQuotaResetParser(unittest.TestCase):
    def setUp(self):
        self.tz = datetime.timezone(datetime.timedelta(hours=1))
        self.now = datetime.datetime(2026, 12, 23, 16, 10, 0, tzinfo=self.tz)

    def test_french_gemini_date_and_time(self):
        text = (
            "Vous n'avez plus de vidéos pour le moment. "
            "Les vidéos seront de nouveau disponibles le 24 décembre à 14h30."
        )
        iso, sec = parse_quota_reset(text, now=self.now)
        self.assertEqual(iso, "2026-12-24T13:30:00Z")
        self.assertEqual(sec, int((datetime.datetime(2026, 12, 24, 14, 30, tzinfo=self.tz) - self.now).total_seconds()))

    def test_english_gemini_date_and_ampm(self):
        text = "You've reached your daily limit. Videos will be available again on Dec 24 at 2:30 PM."
        iso, sec = parse_quota_reset(text, now=self.now)
        self.assertEqual(iso, "2026-12-24T13:30:00Z")
        self.assertGreater(sec, 0)

    def test_grok_usage_next_reset(self):
        text = "Plan: Premium\nWeekly limit: 100%\nNext reset: December 30, 11:25"
        iso, sec = parse_quota_reset(text, now=self.now)
        self.assertEqual(iso, "2026-12-30T10:25:00Z")
        self.assertGreater(sec, 6 * 86400)

    def test_year_rollover(self):
        now_ny = datetime.datetime(2026, 12, 31, 22, 0, 0, tzinfo=self.tz)
        iso, sec = parse_quota_reset("Next reset: January 2, 09:00", now=now_ny)
        self.assertEqual(iso, "2027-01-02T08:00:00Z")
        self.assertGreater(sec, 86400)

    def test_tomorrow_and_relative(self):
        iso1, sec1 = parse_quota_reset("Daily limit reached. Try again tomorrow at 9:00 AM.", now=self.now)
        self.assertEqual(iso1, "2026-12-24T08:00:00Z")
        self.assertGreater(sec1, 0)

        iso2, sec2 = parse_quota_reset("Limite atteinte, réessayez dans 2 heures 15 minutes.", now=self.now)
        self.assertEqual(sec2, 2 * 3600 + 15 * 60)
        self.assertEqual(iso2, "2026-12-23T17:25:00Z")

    def test_time_only_wraps_to_next_day_if_past(self):
        iso_same, sec_same = parse_quota_reset("Videos will be available again at 18:45.", now=self.now)
        self.assertEqual(iso_same, "2026-12-23T17:45:00Z")
        self.assertEqual(sec_same, 2 * 3600 + 35 * 60)

        iso_next, sec_next = parse_quota_reset("Videos reset at 9:00 AM.", now=self.now)
        self.assertEqual(iso_next, "2026-12-24T08:00:00Z")
        self.assertGreater(sec_next, 16 * 3600)

    def test_no_false_positive_for_zero_credits(self):
        iso, sec = parse_quota_reset("Google Flow quota / credits exhausted (0 credits remaining).", now=self.now)
        self.assertIsNone(iso)
        self.assertEqual(sec, -1)

    def test_extract_quota_context_keeps_second_line(self):
        body = "Header\nVous n'avez plus de vidéos pour le moment.\nLes vidéos seront de nouveau disponibles le 24 décembre à 14:30.\nFooter"
        ctx = extract_quota_context(body, "n'avez plus de vidéos")
        self.assertIn("24 décembre à 14:30", ctx)
        iso, _ = parse_quota_reset(ctx, now=self.now)
        self.assertEqual(iso, "2026-12-24T13:30:00Z")


if __name__ == "__main__":
    unittest.main()
