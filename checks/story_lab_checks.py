"""Offline Story Lab checks. No external CLI or media calls."""
import argparse
import contextlib
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "model" / "world3d"))
import story_lab as lab
import story_benchmark as benchmark
import story_calibration as calibration
import story_room


def ratings(role, value=8):
    return {"scores": dict.fromkeys(lab.ROLES[role][1], value), "evidence": "detail", "fix": "fix"}


def lines(prefix):
    return 'PERSON: "' + prefix + ' one two three four five six."\n' + 'OTHER: "Wait for me here."\n' * 6


class LabChecks(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.args = argparse.Namespace(output=Path(tmp.name), writer="codex", reviewer="agy",
                                      modes=["direct", "planned", "revised"], seconds=300,
                                      parts=2, dialogue=70, repairs=2)
        self.topic = dict(id="case", idea="secret synopsis", need="approval", mechanism="revenge")
        self.script = '=== PART 1 ===\n' + lines("first") + '=== PART 2 ===\n' + lines("spoiler")
        self.prompts = []

    def fixture(self, provider, prompt):
        self.prompts.append(prompt)
        for k, (start, _) in lab.ROLES.items():
            if prompt.startswith(start):
                return ratings(k), None
        if prompt.startswith(lab.PLAN):
            return {"plan": "A secret plan"}, None
        return {"title": "<script>", "script": self.script}, None

    def test_scoring_and_hard_fail(self):
        reviews = {k: ratings(k) for k in lab.ROLES}
        self.assertTrue(lab.summarize(self.topic, "x", {}, reviews)["passed"])
        reviews = {k: ratings(k, 10) for k in lab.ROLES}
        reviews["opening"]["scores"]["bond"] = 6
        result = lab.summarize(self.topic, "x", {}, reviews)
        self.assertFalse(result["passed"])
        self.assertEqual(result["gaps"], ["bond"])
        self.assertEqual(result["score"], 94)

    def test_room_blind_listeners_and_frozen_second_review(self):
        self.args.modes = ["room", "listener"]
        self.args.repairs = 0
        self.args.audience = True
        self.args.second_reader = True
        listeners = []
        def respond(provider, prompt):
            for role, assignment in story_room.SPECIALISTS.items():
                if prompt.startswith(assignment):
                    self.assertNotIn("confidential", prompt)
                    return {"note": "confidential " + role}, None
            if provider == "codex-medium":
                for role in story_room.SPECIALISTS:
                    self.assertIn("confidential " + role, prompt)
                return {"script": self.script, "title": "New version"}, None
            if prompt.startswith("You just saw"):
                listeners.append(prompt)
                keys = ("demand", "cost", "other", "bond") if "opening" in prompt else (
                    "motive", "setbacks", "advances", "logic", "next", "confusion")
                return dict.fromkeys(keys, "viewer recollection"), None
            if prompt.startswith("An actor has one more"):
                self.assertIn("viewer recollection", prompt)
                return {"episode": lines("fixed")}, None
            if prompt.startswith("These are different cuts"):
                self.assertNotIn("viewer recollection", prompt)
                self.assertNotIn("spoiler", prompt)
                return dict(pick="A", why="Good", concern="Timing"), None
            for role, (start, _) in lab.ROLES.items():
                if prompt.startswith(start):
                    self.assertNotIn("confidential", prompt)
                    self.assertNotIn("viewer recollection", prompt)
                    return ratings(role, 6 if provider == "codex" else 8), None
            return self.fixture(provider, prompt)
        with patch.object(lab, "call", side_effect=respond) as call, contextlib.redirect_stderr(io.StringIO()):
            rows = lab.run_topic(self.topic, self.args)
            self.assertEqual(call.call_count, 30)
            self.args.cached_only = True
            self.assertEqual(rows, lab.run_topic(self.topic, self.args))
        self.assertEqual(len(listeners), 2)
        for prompt in listeners:
            for hidden in ("PERSON:", "secret synopsis", "spoiler", "viewer recollection", "confidential"):
                self.assertNotIn(hidden, prompt)
        after = next(row for row in rows if row["mode"] == "listener")
        self.assertTrue(after["passed"])
        self.assertEqual(after["secondReader"]["provider"], "codex")
        self.assertFalse(after["secondReader"]["passed"])
        self.assertEqual(lab.parts(after["script"], 2)[1], lab.parts(self.script, 2)[1])
        self.assertIn("fixed", after["script"])
        lab.report(self.args, rows, {}, 1)
        page = (self.args.output / "report.html").read_text()
        self.assertIn("Second review", page)
        self.assertIn("viewer recollection", page)

    def test_continuity_repairs_only_selected_lines_after_blind_recall(self):
        trial = lab.Trial(self.topic, self.args)
        story = lab.summarize(self.topic, "clarity", {"script": self.script},
                              {k: ratings(k) for k in lab.ROLES})
        answer = dict.fromkeys(("loss", "bond", "motive", "chain", "next", "guess"), "missed detail")
        replacement = 'PERSON: "Sign or lose the house."'

        def respond(provider, prompt):
            if prompt.startswith("You heard this scene"):
                for hidden in ("PERSON:", "secret synopsis", "spoiler", "evidence"):
                    self.assertNotIn(hidden, prompt)
                return answer, None
            if provider == "codex-medium":
                self.assertIn("missed detail", prompt)
                self.assertIn("spoiler", prompt)
                return {"edits": [{"line": 2, "text": replacement}]}, None
            self.assertNotIn("missed detail", prompt)
            return self.fixture(provider, prompt)

        with patch.object(trial, "clarity", return_value=story), \
                patch.object(lab, "call", side_effect=respond) as call, contextlib.redirect_stderr(io.StringIO()):
            row = trial.run("continuity")
            self.assertEqual(call.call_count, 5)
            self.assertEqual(row["script"], self.script.rstrip().replace(self.script.splitlines()[1], replacement))
            self.assertEqual(row["recallBeforeEdit"]["episode"], answer)
            self.args.cached_only = True
            self.assertEqual(row, trial.run("continuity"))
            self.assertEqual(call.call_count, 5)

    def test_continuity_preserves_headings_and_requires_a_real_episode_change(self):
        for edits in [None, [], [None], [{"line": 2, "text": "a"}] * 2,
                      [{"line": n, "text": "new"} for n in range(2, 11)]]:
            with self.assertRaises(ValueError):
                story_room.apply_changes(self.script, edits)
        for line, text in [(0, "x"), (True, "x"), (1, "x"), (9, "x"), (222, "x"), (2, ""),
                           (2, "=== PART 2 ==="), (2, "a b " * 23), (2, "a\nb\nc\nd")]:
            with self.assertRaises(ValueError):
                story_room.apply_changes(self.script, [{"line": line, "text": text}])
        story = lab.summarize(self.topic, "clarity", {"script": self.script},
                              {k: ratings(k) for k in lab.ROLES})
        trial = lab.Trial(self.topic, self.args)
        answers = dict.fromkeys(("loss", "bond", "motive", "chain", "next", "guess"), "unknown")
        later = {"edits": [{"line": 10, "text": "Only the ending changed"}]}
        with patch.object(trial, "clarity", return_value=story), patch.object(lab.time, "sleep"), \
                patch.object(lab, "call", side_effect=[(answers, None), (later, None), (later, None)]), \
                contextlib.redirect_stderr(io.StringIO()), self.assertRaisesRegex(ValueError, "changed Part 1"):
            trial.run("continuity")
        self.assertFalse((trial.path / "continuity-lines.json").exists())

    def test_calibration_repeats_are_distinct_sessions_and_cached(self):
        case = calibration.CASES[0]
        self.args.cached_only = False
        with patch.object(lab, "call", side_effect=[(ratings("opening", n), None) for n in (9, 7, 2)]) as call, \
                contextlib.redirect_stderr(io.StringIO()):
            row = calibration.probe(self.args, "agy", case)
            self.assertEqual(call.call_args_list[0], call.call_args_list[1])
            self.assertNotEqual(call.call_args_list[1], call.call_args_list[2])
            self.assertEqual(row["difference"], 6)
            self.assertEqual(row["drift"], 2)
            self.args.cached_only = True
            self.assertEqual(row, calibration.probe(self.args, "agy", case))
            self.assertEqual(call.call_count, 3)

    def test_missing_parts_and_invalid_reviews(self):
        for script in ("", "untagged script", self.script.replace("PART 2", "PART 3")):
            with self.assertRaises(ValueError):
                lab.parts(script, 2)
        for v in (None, {}, 11, -1, "9", True):
            with self.assertRaises(ValueError):
                lab.validate_review(ratings("arc", v), lab.ROLES["arc"][1])

    def test_blind_review_resume_escaping_and_early_stop(self):
        with patch.object(lab, "call", side_effect=self.fixture), contextlib.redirect_stderr(io.StringIO()):
            rows = lab.run_topic(self.topic, self.args)
            size = len(self.prompts)
            self.assertEqual(rows, lab.run_topic(self.topic, self.args))
            self.assertEqual(size, len(self.prompts))
            self.assertEqual(set(r["mode"] for r in rows), {*self.args.modes, "adaptive"})
            self.assertEqual(next(r for r in rows if r["mode"] == "adaptive")["source"], "revised")
            for prompt in self.prompts:
                if prompt.startswith("First-time"):
                    self.assertNotIn("secret synopsis", prompt)
                    self.assertNotIn("secret plan", prompt)
                    self.assertNotIn("spoiler", prompt)
                    self.assertNotIn("PERSON:", prompt)
            lab.report(self.args, rows, {}, 1)
            self.assertNotIn("<script>", (self.args.output / "report.html").read_text())
            self.assertEqual(len(json.loads((self.args.output / "results.json").read_text())["stats"]), 4)
            lab.run_topic(dict(self.topic, idea="another topic"), self.args)
            self.assertGreater(len(self.prompts), size)

    def test_screening_is_independent_and_sees_only_part_one(self):
        trial = lab.Trial(self.topic, self.args)
        drafts = [dict(mode=m, script=self.script.replace("first", m + "-line"))
                  for m in ("direct", "revised")]
        with patch.object(trial, "ask", return_value={"pick": "none", "why": "slow", "concern": "stalls"}) as ask:
            vote = trial.audience(drafts)
        self.assertEqual(vote["winner"], "none")
        prompt = ask.call_args.args[1]
        self.assertNotIn("spoiler", prompt)
        self.assertNotIn("secret synopsis", prompt)
        self.assertNotIn("scores", prompt)
        self.assertIn("direct-line", prompt)
        self.assertIn("revised-line", prompt)

    def test_cache_only_never_launches_provider(self):
        self.args.cached_only = True
        with patch.object(lab, "call") as call, self.assertRaises(ValueError):
            lab.run_topic(self.topic, self.args)
        call.assert_not_called()

    def test_pilots_screened_before_continuation_and_reused(self):
        trial = lab.Trial(self.topic, self.args)
        tasks = []
        def respond(provider, prompt):
            tasks.append(prompt)
            if prompt.startswith("Write only Part 1"):
                return {"episode": lines("candidate" + str(len(tasks))), "payoff": "earned win"}, None
            if prompt.startswith("Choose the one pilot"):
                options = json.loads(prompt.split("\n", 1)[1])
                self.assertEqual(len({p["episode"] for p in options.values()}), 3)
                self.choice = options["B"]["episode"]
                return {"pick": "B", "opening": "start faster", "logic": "simplify"}, None
            if prompt.startswith("Act out"):
                return dict(angry="one", quiet="two", plain="three", pick="plain"), None
            return self.fixture(provider, prompt)
        with patch.object(lab, "call", side_effect=respond), contextlib.redirect_stderr(io.StringIO()):
            trial.run("audition")
            self.assertEqual(len(tasks), 8)
            self.assertIn(self.choice, tasks[4])
            self.assertEqual(tasks[4].count("candidate"), 1)
            trial.run("rehearsal")
            self.assertEqual(len(tasks), 13)
            self.args.cached_only = True
            trial.run("rehearsal")
        self.args.parts = 1
        with self.assertRaises(ValueError):
            trial.run("audition")

    def test_grounded_only_elevates_final_codex_edit(self):
        trial = lab.Trial(self.topic, self.args)
        with patch.object(lab, "call", side_effect=self.fixture) as call, contextlib.redirect_stderr(io.StringIO()):
            trial.run("revised")
            call.reset_mock()
            trial.run("grounded")
            self.assertEqual([c.args[0] for c in call.call_args_list], ["codex-high", "agy", "agy", "agy"])
            self.args.writer = "agy"
            call.reset_mock()
            trial.run("grounded")
            self.assertTrue(all(c.args[0] == "agy" for c in call.call_args_list))

    def test_pickups_preserve_all_other_lines_and_reject_bad_indices(self):
        trial = lab.Trial(self.topic, self.args)
        with patch.object(lab, "call", side_effect=self.fixture), contextlib.redirect_stderr(io.StringIO()):
            trial.run("grounded")
        for edits in [[], [{"line": 0, "text": "invalid"}], [{"line": 1, "text": "=== PART 2 ==="}],
                      [{"line": 1, "text": "bad"}] * 2, [{"line": x, "text": "bad"} for x in range(1, 7)]]:
            with patch.object(lab, "call", return_value=({"edits": edits}, None)), patch.object(lab.time, "sleep"), \
                    contextlib.redirect_stderr(io.StringIO()), self.assertRaises(ValueError):
                trial.run("pickups")
        replacement = 'TOM: "Do you really want to risk it?"'
        with patch.object(lab, "call", return_value=({"edits": [{"line": 1, "text": replacement}]}, None)), \
             patch.object(trial, "assess", return_value={k: ratings(k) for k in lab.ROLES}), \
             contextlib.redirect_stderr(io.StringIO()):
            row = trial.run("pickups")
        self.assertEqual(row["script"], self.script.replace(self.script.splitlines()[1], replacement))

    def test_compare_final_edits_and_replay_offline(self):
        self.args.modes = ["revised", "grounded", "pickups"]
        self.args.repairs = 0
        self.args.audience = True
        def respond(provider, prompt):
            if provider == "codex-high":
                return {"script": self.script.replace("first", "grounded"), "title": "Original"}, None
            if prompt.startswith("Final dialogue pickups"):
                return {"edits": [{"line": 1, "text": 'PERSON: "Tell them to leave by sundown."'}]}, None
            if prompt.startswith("These are different cuts"):
                self.assertIn("sundown", prompt)
                self.assertNotIn("spoiler", prompt)
                self.assertNotIn("evidence", prompt)
                return {"pick": "B", "why": "Good turn", "concern": "Too short"}, None
            if prompt.startswith("You're directing the first fifteen"):
                return {"through": 2, "exchange": 'PERSON: "Go now."\nOTHER: "I will."'}, None
            if prompt.startswith("You're directing this scene"):
                return dict(keep="Voice", change="Ending", lines="New exchange"), None
            if prompt.startswith("Edit Part 1 only"):
                return {"episode": lines("shortened")}, None
            return self.fixture(provider, prompt)
        with patch.object(lab, "call", side_effect=respond) as call, contextlib.redirect_stderr(io.StringIO()):
            rows = lab.run_topic(self.topic, self.args)
            self.assertEqual(call.call_count, 18)
            self.assertEqual(len({r["script"] for r in rows}), 3)
            self.assertEqual(len({r["screening"]["winner"] for r in rows}), 1)
            self.assertEqual(len(rows[0]["screening"]["order"]), 3)
            trial = lab.Trial(self.topic, self.args)
            for mode in ("recut", "clarity"):
                result = trial.run(mode)
                self.assertEqual(lab.parts(result["script"], 2)[1], lab.parts(self.script, 2)[1])
            self.args.cached_only = True
            self.assertEqual(rows, lab.run_topic(self.topic, self.args))

    def test_blind_counterbalancing_and_abstention(self):
        trial = lab.Trial(self.topic, self.args)
        pair = [dict(topic=self.topic, mode=m, script=self.script.replace("first", m + "-line"),
                     score=s, passed=False) for m, s in (("revised", 72), ("audition", 78))]
        modes = ["revised", "audition"]
        def voter(provider, prompt):
            self.assertNotIn("spoiler", prompt)
            self.assertNotIn("secret synopsis", prompt)
            self.assertNotIn("72", prompt)
            return {"pick": "A", "why": "<script>", "concern": "missing detail"}, None
        with patch.object(lab, "call", side_effect=voter), contextlib.redirect_stderr(io.StringIO()):
            rows = [benchmark.screen(trial, pair, n) for n in (1, 2)]
        self.assertNotEqual(rows[0]["votes"]["codex"]["order"], rows[0]["votes"]["agy"]["order"])
        self.assertEqual(rows[0]["votes"]["codex"]["order"], rows[1]["votes"]["agy"]["order"])
        self.assertFalse(benchmark.totals(rows, modes)["target"])
        with self.assertRaises(ValueError):
            benchmark.totals(rows[:1], modes)
        for r in rows:
            for v in r["votes"].values():
                v["winner"] = "audition"
        rows[1]["votes"]["codex"]["winner"] = "none"
        summary = benchmark.totals(rows, modes)
        self.assertTrue(summary["target"])
        self.assertEqual(summary["no_pick"], 1)
        rows[1]["scores"]["audition"] = 75
        self.assertFalse(benchmark.totals(rows, modes)["target"])
        with contextlib.redirect_stdout(io.StringIO()):
            benchmark.report(self.args.output, modes, rows)
        self.assertNotIn("<script>", (self.args.output / "revised-vs-audition.html").read_text())
        for run in (1, 2):
            page = (self.args.output / f"revised-vs-audition-blind-{run}.html").read_text()
            self.assertIn("revised-line", page)
            for hidden in ("spoiler", "missing detail", "secret synopsis", "PERSON:"):
                self.assertNotIn(hidden, page)
        rows[0]["episodes"]["revised"] = 'PERSON: "</script><script>draft"'
        self.assertNotIn("</script><script>", benchmark.blind_page(rows))

    def test_invalid_cli_result_never_cached_as_success(self):
        trial = lab.Trial(self.topic, self.args)
        with patch.object(lab, "call", return_value=({"script": None}, None)), \
             patch.object(lab.time, "sleep"), contextlib.redirect_stderr(io.StringIO()), self.assertRaises(ValueError):
            trial.ask("invalid", "task", ["script"])
        self.assertFalse((trial.path / "invalid.json").exists())

    def test_visible_opening_time_limit(self):
        prefix = lab.viewer_text('HERO: "one two three four five six"\n[secret]\nX: "future"', 2)
        self.assertEqual(prefix, 'Speaker 1: one two three four five')

    def test_repair_only_first_part(self):
        draft = dict(script=self.script, title="Story", reviews={k: ratings(k) for k in lab.ROLES})
        trial = lab.Trial(self.topic, self.args)
        with patch.object(trial, "ask", return_value={"episode": lines("changed")}), \
             patch.object(trial, "assess", return_value=draft["reviews"]):
            result = trial.repair(draft, 1)
        self.assertIn("changed", result["script"])
        self.assertEqual(lab.parts(result["script"], 2)[1], lab.parts(self.script, 2)[1])

    def test_staged_freezes_good_segments(self):
        trial = lab.Trial(self.topic, self.args)
        def answer(step, *args, **kwargs):
            if step == "cold":
                return {"opening": lines("threat")}
            if step == "body":
                return {"continuation": lines("choice")}
            if step == "tail":
                return {"tail": "=== PART 2 ===\n" + lines("resolved"), "title": "End"}
            return ratings(step.split("-")[-1])
        with patch.object(trial, "ask", side_effect=answer):
            row = trial.staged()
        first, second = lab.parts(row["script"], 2)
        self.assertIn("threat", first)
        self.assertIn("choice", first)
        self.assertIn("resolved", second)
        self.assertTrue(row["passed"])

    def test_story_dna_and_short_subtitle_duration_supported(self):
        self.args.seconds = 45
        self.args.parts = 2
        self.args.modes = ["direct"]
        self.args.repairs = 0
        topic = dict(self.topic, storyDna="STORY DNA TEMPLATE: ~45 seconds across 2 part(s).")
        short_part = 'NORA: "Leave the keys on the desk or lose the lease."\nMARA: "That lease is in my name."'
        short_script = f"=== PART 1 ===\n{short_part}\n=== PART 2 ===\n{short_part}"
        seen = []

        def respond(provider, prompt):
            seen.append(prompt)
            for k, (start, _) in lab.ROLES.items():
                if prompt.startswith(start):
                    return ratings(k), None
            return {"title": "Short DNA Adaptation", "script": short_script}, None

        with patch.object(lab, "call", side_effect=respond), contextlib.redirect_stderr(io.StringIO()):
            rows = lab.run_topic(topic, self.args)
        self.assertEqual(len(rows), 1)
        self.assertTrue(rows[0]["passed"])
        self.assertTrue(any("STORY DNA TEMPLATE: ~45 seconds across 2 part(s)." in p for p in seen))


if __name__ == "__main__":
    unittest.main()
