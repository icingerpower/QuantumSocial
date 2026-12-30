#!/usr/bin/env python3
"""Unit tests for generate_video_flow.py helper logic."""
import os
import tempfile
import unittest
from unittest.mock import MagicMock, Mock, patch

import generate_video_flow as flow


class FlowWorkerHelpersTest(unittest.TestCase):
    def setUp(self):
        run = patch.object(flow, "_run", flow._FlowRequest())
        run.start()
        self.addCleanup(run.stop)

    def test_challenges_require_visible_chrome_or_a_login_page(self):
        page = MagicMock(url="https://flow.google.com/project/example")
        page.locator.return_value.count.return_value = 0
        self.assertEqual(flow._challenge(page), "")
        page.url = "https://accounts.google.com/signin"
        self.assertEqual(flow._challenge(page), "login")
        page.locator.return_value.count.return_value = 1
        self.assertEqual(flow._challenge(page), "CAPTCHA")

    def test_login_then_captcha_suspend_deadlines_and_stop_can_interrupt(self):
        with tempfile.TemporaryDirectory() as control, patch.object(flow, "_respond") as output, \
                patch.object(flow.time, "sleep"), patch.object(flow.time, "monotonic", side_effect=[2, 602, 604]), \
                patch.object(flow, "_challenge", side_effect=["login", "login", "CAPTCHA", ""]):
            flow._run = flow._FlowRequest(control)
            page = Mock()
            self.assertTrue(flow._wait_for_verification(page))
            self.assertEqual(flow._active_time(), 4)
            self.assertEqual([call.args[0]["workerEvent"] for call in output.call_args_list],
                             ["waiting", "waiting", "waiting", "resumed"])
            self.assertEqual(page.bring_to_front.call_count, 2)
        with self.assertRaises(flow._FlowStop):
            flow._wait_for_verification(page)

    def test_verification_during_render_continues_polling_without_resubmitting(self):
        page = Mock(url="https://flow.google.com/project/example")
        with patch.object(flow, "_challenge", side_effect=["", "CAPTCHA", ""]), \
                patch.object(flow, "install_video_capture"), patch.object(flow, "_ensure_direct_generation_bar"), \
                patch.object(flow, "_configure_video_settings", return_value=(True, 12)), \
                patch.object(flow, "_body_text", return_value=""), \
                patch.object(flow, "_count_video_tiles", side_effect=[0, 1]), \
                patch.object(flow, "_submit_prompt_in_flow", return_value=(True, None)) as submit, \
                patch.object(flow, "_open_newest_video_and_download", return_value=("clip.mp4", None, False, False)), \
                patch.object(flow.time, "sleep"), patch.object(flow.time, "monotonic", side_effect=range(100)):
            result = flow._run_attempt(None, page, "A portrait", [], "", {}, 90, 60)
        self.assertEqual(result["video"], "clip.mp4")
        submit.assert_called_once()
        page.bring_to_front.assert_called_once()

    def test_story_events_report_browser_attachment_submission_and_download(self):
        page = Mock(url="https://flow.google.com/project/example")
        with tempfile.TemporaryDirectory() as output, patch.object(flow, "_respond") as events, \
                patch.object(flow, "_launch_context", return_value=(Mock(), "profile", None)), \
                patch.object(flow, "_recover_page", return_value=page), \
                patch.object(flow, "_enter_project_workspace", return_value=None), \
                patch.object(flow, "_challenge", return_value=""), patch.object(flow, "install_video_capture"), \
                patch.object(flow, "_ensure_direct_generation_bar"), patch.object(flow, "_select_direct_command"), \
                patch.object(flow, "_configure_video_settings", return_value=(True, 12)), \
                patch.object(flow, "_body_text", return_value=""), \
                patch.object(flow, "_attach_images_in_flow", return_value=(True, "")), \
                patch.object(flow, "_count_video_tiles", side_effect=[0, 1]), \
                patch.object(flow, "_submit_prompt_in_flow", return_value=(True, None)), \
                patch.object(flow, "_open_newest_video_and_download", return_value=("clip.mp4", None, False, False)), \
                patch.object(flow.time, "sleep"):
            flow._run = flow._FlowRequest(output)
            flow._generate_with_recovery(flow._FlowBrowser(None), "portrait", ["start.png"], output, {}, "fresh", "")
        messages = [call.args[0]["message"] for call in events.call_args_list]
        self.assertEqual(len(messages), 4)
        for word, message in zip(("Launched", "attached", "Submitted", "downloaded"), messages):
            self.assertIn(word, message)

    def test_upload_recovery_delays_then_restarts_only_before_submission(self):
        page = Mock()
        failure = dict(video=None, promptSubmitted=False, failureKind="attachment", retryable=True)
        for response, count in [(failure, 3), (dict(failure, failureKind="unsupported_reference"), 1),
                                (dict(failure, promptSubmitted=True), 1)]:
            browser = Mock()
            with patch.object(flow, "_generate_once", return_value=(response.copy(), page)) as generate, \
                    patch.object(flow, "_wait_for_verification", return_value=False), patch.object(flow.time, "sleep") as sleep:
                result = flow._generate_with_recovery(browser, "same", ["start.png"], "", {}, "fresh", "")
            self.assertEqual(generate.call_count, count)
            self.assertEqual(browser.close.call_count, int(count == 3))
            self.assertEqual(sleep.call_count, 30 if count == 3 else 0)
            if count == 3:
                self.assertFalse(result["retryable"])

    def test_verification_during_attachment_reopens_without_spending_an_upload_retry(self):
        page, browser = Mock(), Mock()
        reset = {"video": None, "failureKind": "verification_reset", "promptSubmitted": False}
        complete = {"video": "ready.mp4", "promptSubmitted": True}
        with patch.object(flow, "_generate_once", side_effect=[(reset, page), (complete, page)]), \
                patch.object(flow.time, "sleep") as sleep:
            result = flow._generate_with_recovery(browser, "same", ["start.png"], "", {}, "fresh", "")
        self.assertEqual(result["video"], "ready.mp4")
        self.assertEqual(flow._run.upload_round, 1)
        browser.close.assert_not_called()
        sleep.assert_not_called()

    def test_slow_attachment_only_gets_extra_time_on_progressing_retry(self):
        page = MagicMock()
        page.locator.return_value.count.return_value = 1
        page.locator.return_value.first.is_visible.return_value = False
        upload, add = Mock(), Mock()
        add.is_disabled.return_value = False
        for retry, progress, success in [(1, True, False), (2, False, False), (2, True, True)]:
            flow._run.upload_round = retry
            now = [0]
            page.evaluate.side_effect = lambda *a: now[0] >= 55
            page.keyboard.reset_mock()
            with patch.object(flow, "_active_time", side_effect=lambda: now[0]), \
                    patch.object(flow, "_wait_for_verification", return_value=False), patch.object(flow, "_dump_state"), \
                    patch.object(flow, "_accept_upload_consent_if_present"), \
                    patch.object(flow, "_body_text", side_effect=lambda p: f"{int(now[0])}%" if progress else ""), \
                    patch.object(flow, "_find_visible_button", side_effect=[upload, add]), \
                    patch.object(flow.time, "sleep", side_effect=lambda sec: now.__setitem__(0, now[0]+sec)):
                ok, _ = flow._attach_single_image_via_picker(page, "S16A_start.png", lambda: True)
            self.assertEqual(ok, success)
        add.click.assert_called_once()

    def test_uncertain_click_never_presses_enter_or_resubmits_after_restart(self):
        page, editor = MagicMock(), Mock()
        page.locator.return_value.count.return_value = 0
        submit = page.locator.return_value.last
        submit.count.return_value = 1
        submit.is_disabled.return_value = False
        submit.click.side_effect = TimeoutError("ambiguous")
        with tempfile.TemporaryDirectory() as output, patch.object(flow.time, "sleep"), \
                patch.object(flow, "_wait_for_verification", return_value=False), patch.object(flow, "_find_prompt_editor", return_value=editor):
            flow._run = flow._FlowRequest(output)
            flow._run.pending_path = os.path.join(output, ".flow-submission-pending")
            ok, _ = flow._submit_prompt_in_flow(page, "one take")
            self.assertFalse(ok)
            editor.press.assert_not_called()
            flow._run = flow._FlowRequest(output)
            browser = Mock()
            result = flow._generate_with_recovery(browser, "one take", [], output, {}, "fresh", "")
            self.assertEqual(result["failureKind"], "submission_uncertain")
            browser.ready.assert_not_called()

    def test_chat_player_activates_visible_play_control_on_lazy_reply(self):
        tile, player, play = MagicMock(), MagicMock(), MagicMock()
        tile.locator.side_effect = lambda selector: player if selector == "video" else play
        player.first.count.side_effect = [0, 0, 1]
        play.first.count.return_value = 1
        self.assertIs(flow._chat_player(tile), player.first)
        play.first.evaluate.assert_called_once()
        play.first.click.assert_not_called()
        tile.click.assert_not_called()
        player.first.wait_for.assert_called_once()

    @patch.object(flow, "_challenge", return_value="")
    def test_chat_download_uses_last_reply_without_grid_or_edit_view(self, _challenge):
        context, page = MagicMock(), MagicMock(url="https://flow.google.com/project/example/chat/reply")
        page.locator.return_value.count.return_value = 2
        player = page.locator.return_value.nth.return_value.locator.return_value.first
        player.evaluate.return_value = "https://flow.google.com/media/new"
        response = context.request.get.return_value
        response.ok = True
        response.body.return_value = b"\0\0\0 ftypisom" + bytes(1024)
        with tempfile.TemporaryDirectory() as output:
            path, error, _, _ = flow._open_newest_video_and_download(context, page, {}, output, 0)
            self.assertIsNone(error)
            with open(path, "rb") as video:
                self.assertEqual(video.read(), response.body.return_value)
        page.mouse.click.assert_not_called()
        context.request.get.assert_called_once_with(player.evaluate.return_value, timeout=60000)

    @patch.object(flow, "_challenge", return_value="")
    def test_chat_refresh_recovers_from_expired_source_without_resubmitting(self, _challenge):
        context, page = MagicMock(), MagicMock(url="https://flow.google.com/project/example/chat/reply")
        page.locator.return_value.count.return_value = 1
        player = page.locator.return_value.nth.return_value.locator.return_value.first
        player.evaluate.side_effect = ["https://flow.google.com/expired", "", "https://flow.google.com/fresh"]
        response = Mock(ok=True, status=200)
        response.body.return_value = b"\0\0\0 ftypisom" + bytes(1024)
        context.request.get.side_effect = [Mock(ok=False, status=403), response]
        with tempfile.TemporaryDirectory() as output, patch.object(flow, "_submit_prompt_in_flow") as submit:
            path, error, _, _ = flow._open_newest_video_and_download(context, page, {}, output, 0)
            self.assertIsNone(error)
            self.assertTrue(os.path.isfile(path))
            self.assertEqual(context.request.get.call_args.args[0], "https://flow.google.com/fresh")
            page.reload.assert_called_once()
            submit.assert_not_called()

    @patch.object(flow, "_challenge", return_value="")
    def test_resuming_download_reopens_only_the_saved_chat_and_checks_inputs(self, _challenge):
        chat = "https://flow.google.com/project/example/chat/result"
        page = MagicMock(url=chat)
        page.locator.return_value.count.return_value = 2
        browser = Mock()
        browser.ready.return_value = page
        with tempfile.TemporaryDirectory() as output, patch.object(flow, "_submit_prompt_in_flow") as submit, \
                patch.object(flow, "_enter_project_workspace") as workspace, patch.object(flow, "_respond"):
            flow._run = flow._FlowRequest(output)
            flow._run.pending_path = os.path.join(output, ".flow-submission-pending")
            flow._run.before_submit()
            flow._run.download_path = os.path.join(output, ".flow-download.json")
            flow._run.download_key = flow._download_key("spoken line", [], {})
            with patch.object(flow, "_inline_video_bytes", return_value=b"not a video"):
                path, error, _, _ = flow._open_newest_video_and_download(browser.context, page, {}, output, 0)
            self.assertFalse(path)
            self.assertTrue(error)
            self.assertTrue(os.path.isfile(flow._run.download_path))
            flow._run = flow._FlowRequest(output)
            mismatch = flow._generate_with_recovery(browser, "other scene", [], output, {}, "fresh", "")
            self.assertFalse(mismatch["video"])
            browser.ready.assert_not_called()
            page.url = "about:blank"
            page.goto.side_effect = lambda url, **kw: setattr(page, "url", url)
            page.locator.return_value.count.return_value = 1
            stale = flow._generate_with_recovery(browser, "spoken line", [], output, {}, "fresh", "")
            self.assertFalse(stale["video"])
            page.goto.assert_called_once_with(chat, wait_until="domcontentloaded", timeout=45000)
            page.locator.return_value.count.return_value = 2
            data = b"\0\0\0 ftypisom" + bytes(1024)
            page.locator.return_value.nth.return_value.locator.return_value.first.evaluate.side_effect = [
                "blob:https://flow.google.com/recovered", flow.base64.b64encode(data).decode()]
            result = flow._generate_with_recovery(browser, "spoken line", [], output, {}, "fresh", "")
            with open(result["video"], "rb") as recovered:
                self.assertEqual(recovered.read(), data)
            self.assertFalse(result["promptSubmitted"])
            self.assertEqual(result["creditsUsed"], 0)
            self.assertFalse(os.path.exists(flow._run.download_path))
            self.assertFalse(os.path.exists(flow._run.pending_path))
            workspace.assert_not_called()
            submit.assert_not_called()

    def test_chat_download_stops_on_cancel(self):
        page = MagicMock(url="https://flow.google.com/project/example/chat/reply")
        with tempfile.TemporaryDirectory() as output:
            flow._run = flow._FlowRequest(os.path.join(output, "cancelled"))
            with self.assertRaises(flow._FlowStop):
                flow._open_newest_video_and_download(Mock(), page, {}, output, 0)
            page.reload.assert_not_called()

    def test_chat_uses_direct_commands_before_opening_settings(self):
        for mode, command in (("frames_to_video", "/animate"), ("start_end_frames", "/animate"),
                              ("ingredients_to_video", "/video"), ("text_to_video", "/video")):
            page = MagicMock(url="https://flow.google.com/project/example/chat/new")
            page.locator.return_value.first.is_visible.return_value = False
            with patch.object(flow, "_find_prompt_editor", return_value=Mock()):
                self.assertTrue(flow._select_direct_command(page, mode))
            page.keyboard.type.assert_called_once_with("/")
            self.assertTrue(any(command in c.args[0] for c in page.locator.call_args_list))

    def test_missing_direct_command_never_submits_to_chat(self):
        page = MagicMock(url="https://flow.google.com/project/example/chat/new")
        page.locator.return_value.first.is_visible.return_value = False
        page.locator.return_value.first.click.side_effect = TimeoutError()
        with patch.object(flow, "install_video_capture"), patch.object(flow, "_ensure_direct_generation_bar"), \
                patch.object(flow, "_body_text", return_value=""), patch.object(flow, "_find_prompt_editor", return_value=Mock()), \
                patch.object(flow, "_configure_video_settings", return_value=(False, None)), \
                patch.object(flow, "_submit_prompt_in_flow", return_value=(False, "No submit")) as submit:
            result = flow._run_attempt(None, page, "A portrait", [], "", {}, 90, 60)
        submit.assert_not_called()
        self.assertFalse(result["promptSubmitted"])

    def test_unsupported_reference_stops_before_prompt_submission(self):
        page = MagicMock(url="https://flow.google.com/project/example")
        notice = "Flow doesn't support uploading or referencing photos of minors right now."
        with tempfile.NamedTemporaryFile(suffix=".png") as photo, \
                patch.object(flow, "install_video_capture"), patch.object(flow, "_ensure_direct_generation_bar"), \
                patch.object(flow, "_configure_video_settings", return_value=(None, 24)), \
                patch.object(flow, "_body_text", side_effect=["", "", notice] + [notice] * 100), \
                patch.object(flow, "_find_visible_button", return_value=Mock()), \
                patch.object(flow, "_accept_upload_consent_if_present"), patch.object(flow, "_dump_state"), \
                patch.object(flow, "_submit_prompt_in_flow") as submit, \
                patch.object(flow.time, "sleep"), patch.object(flow.time, "monotonic", side_effect=range(200)):
            result = flow._run_attempt(None, page, "A portrait", [photo.name], "", {"imageInputMode": "frames"}, 90, 60)
        self.assertIn("minors", result["error"])
        self.assertFalse(result["retryable"])
        self.assertFalse(result["promptSubmitted"])
        submit.assert_not_called()

    def test_split_budget_checked_before_attachment_or_submission(self):
        for price in (24, None):
            with self.subTest(price=price), patch.object(flow, "install_video_capture"), \
                    patch.object(flow, "_ensure_direct_generation_bar"), patch.object(flow, "_body_text", return_value=""), \
                    patch.object(flow, "_select_direct_command", return_value=True), \
                    patch.object(flow, "_configure_video_settings", return_value=(True, price)), \
                    patch.object(flow, "_attach_images_in_flow", return_value=(False, "unexpected")) as attach, \
                    patch.object(flow, "_submit_prompt_in_flow") as submit:
                result = flow._run_attempt(None, Mock(url="https://flow.google.com/project/example"), "Shot", ["still.png"], "", {"splitCreditLimit": 18}, 90, 60)
                self.assertEqual(result["failureKind"], "credit_budget")
                self.assertFalse(result["promptSubmitted"])
                attach.assert_not_called()
                submit.assert_not_called()

    def test_budgeted_split_returns_after_one_paid_attempt(self):
        page = Mock(url="https://flow.google.com/project/example")
        settings = {"splitCreditLimit": 24, "inPageRejectionRetries": 3}
        with tempfile.TemporaryDirectory() as output, patch.object(flow, "_enter_project_workspace", return_value=None), \
                patch.object(flow, "install_video_capture"), patch.object(flow, "_ensure_direct_generation_bar"), \
                patch.object(flow, "_select_direct_command", return_value=True), \
                patch.object(flow, "_configure_video_settings", return_value=(True, 24)), \
                patch.object(flow, "_body_text", side_effect=["", "", flow.AUDIO_FAILURE_MARKERS[0]]), \
                patch.object(flow, "_count_video_tiles", return_value=0), patch.object(flow, "_dump_state"), \
                patch.object(flow, "_submit_prompt_in_flow", return_value=(True, None)) as submit, \
                patch.object(flow.time, "sleep"):
            result, _ = flow._generate_once(None, page, "A portrait", [], output, settings)
        self.assertTrue(result["promptSubmitted"])
        self.assertEqual(result["creditsUsed"], 24)
        submit.assert_called_once()

    def test_edit_view_only_reports_policy_refusal_for_blocked_prompt(self):
        for banner, refused in [("Échec de la génération de l’audio", False),
                                ("Cette génération pourrait enfreindre nos règles", True)]:
            with self.subTest(banner=banner), patch.object(flow, "_wait_for_verification"), \
                    patch.object(flow, "_body_text", return_value=banner), patch.object(flow, "_dump_state"):
                ok, error, rejected, quota = flow._wait_edit_view_ready(Mock(), flow._active_time() + 10)
                self.assertFalse(ok or quota)
                self.assertEqual(rejected, refused)
                self.assertEqual(error == flow.AUDIO_FAILURE_ERROR, not refused)

    def test_existing_audio_failure_does_not_reject_next_submission(self):
        old = "Échec de la génération de l'audio. Veuillez essayer avec un autre prompt.\nCette génération vous sera remboursée."
        page = Mock(url="https://flow.google.com/project/example")
        with patch.object(flow, "install_video_capture"), patch.object(flow, "_ensure_direct_generation_bar"), \
                patch.object(flow, "_configure_video_settings", return_value=(None, 24)), \
                patch.object(flow, "_body_text", side_effect=[old, old, "13 %\n" + old, old]), \
                patch.object(flow, "_count_video_tiles", side_effect=[1, 1, 3]), \
                patch.object(flow, "_submit_prompt_in_flow", return_value=(True, None)) as submit, \
                patch.object(flow, "_open_newest_video_and_download", return_value=("clip.mp4", None, False, False)), \
                patch.object(flow, "_dump_state"), patch.object(flow.time, "sleep"), \
                patch.object(flow.time, "monotonic", side_effect=range(100)):
            result = flow._run_attempt(None, page, "A portrait", [], "", {}, 90, 60)
        self.assertEqual(result["video"], "clip.mp4")
        self.assertEqual(result["creditsUsed"], 24)
        submit.assert_called_once()

    def test_new_failure_detected_even_with_old_failure_and_frozen_progress(self):
        prior = "Échec de la génération de l’audio."
        self.assertIsNotNone(flow._rejection_in(prior + "\n99 %\n" + prior, prior))
        self.assertEqual(flow._rejection_in(prior + "\n99 %\nBlocked by safety", prior), "blocked by safety")

    def test_audio_failure_retries_only_once_within_user_limit(self):
        page = Mock(url="https://flow.google.com/project/example")
        for retries, count in [(0, 1), (3, 2)]:
            with tempfile.TemporaryDirectory() as output, patch.object(flow, "_enter_project_workspace", return_value=None), \
                    patch.object(flow, "_run_attempt", side_effect=lambda *args: {
                        "video": None, "audioFailed": True, "rejected": False, "retryable": True
                    }) as submit, patch.object(flow.time, "sleep"):
                result, _ = flow._generate_once(None, page, "A portrait", [], output,
                                                {"inPageRejectionRetries": retries})
            self.assertFalse(result["rejected"])
            self.assertEqual(submit.call_count, count)

    def test_world3d_audio_failure_hands_off_without_in_page_retries(self):
        page = Mock(url="https://flow.google.com/project/example")
        with tempfile.TemporaryDirectory() as output, patch.object(flow, "_enter_project_workspace", return_value=None), \
                patch.object(flow, "_run_attempt", return_value={
                    "video": None, "audioFailed": True, "rejected": False, "retryable": True,
                    "promptSubmitted": True, "error": flow.AUDIO_FAILURE_ERROR,
                }) as submit:
            result, _ = flow._generate_once(None, page, "A portrait", [], output,
                                            {"returnAudioFailures": True, "inPageRejectionRetries": 3})
        submit.assert_called_once()
        self.assertEqual(result["failureKind"], "audio")
        self.assertTrue(result["promptSubmitted"])
        self.assertFalse(result["retryable"] or result["rejected"])

    def test_story_audio_failure_hands_off_once_without_pending_purchase(self):
        page = Mock(url="https://flow.google.com/project/example")
        with tempfile.TemporaryDirectory() as output, patch.object(flow, "_enter_project_workspace", return_value=None), \
                patch.object(flow, "_run", flow._FlowRequest(output)), patch.object(flow, "_respond") as events:
            browser = flow._FlowBrowser(None)
            browser.context = Mock()
            browser.page = page
            page.is_closed.return_value = False

            def fail(*args):
                flow._run.before_submit()
                return {"audioFailed": True, "retryable": True}

            with patch.object(flow, "_run_attempt", side_effect=fail) as submit:
                result = flow._generate_with_recovery(browser, "Reaction", [], output,
                                                     {"inPageRejectionRetries": 3}, "new", "")
            self.assertEqual(submit.call_count, 1)
            self.assertEqual(result["failureKind"], "audio")
            self.assertFalse(result["retryable"])
            self.assertFalse(flow.os.path.exists(flow._run.pending_path))
            self.assertIn("Reusing", events.call_args_list[0].args[0]["message"])
            self.assertIn("audio", events.call_args.args[0]["message"])

    def test_dashboard_opens_projects_before_new_project(self):
        page = Mock(url="https://flow.google.com/")
        projects = Mock()
        create = Mock()
        create.click.side_effect = lambda **kwargs: setattr(page, "url", "https://flow.google.com/project/example")

        def find(_, names):
            if names == flow.NEW_PROJECT_NAMES:
                return create if projects.click.called else None
            return projects if "Projets" in names and "Projects" in names else None

        with patch.object(flow, "_find_visible_button", side_effect=find), \
                patch.object(flow, "_dismiss_popups"), patch.object(flow, "_login_in_progress", return_value=False), \
                patch.object(flow, "_ensure_direct_generation_bar"), patch.object(flow, "_find_prompt_editor", return_value=True), \
                patch.object(flow, "_quota_in", return_value=False), patch.object(flow, "_dump_state"), \
                patch.object(flow.time, "sleep"), patch.object(flow.time, "monotonic", side_effect=range(100)):
            self.assertIsNone(flow._enter_project_workspace(page, "fresh", "", flow.DEFAULT_FLOW_URL))
        projects.click.assert_called_once()
        create.click.assert_called_once()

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
