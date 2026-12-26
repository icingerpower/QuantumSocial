"""Specialist notes and cold reads for multipart Story Lab scripts."""
import json


SPECIALISTS = {
    "logic": "Continuity editor. Trace what each character can actually know. Find the biggest leap or coincidence. "
             "Repair it with one cause we can see early and one later consequence. Check the opponent's incentive.",
    "pressure": "Drama director. Track how the opponent attacks this particular social need in each part. "
                "Find where pressure goes slack. Stage the two escalating costs in Part 1 and one concrete "
                "loss that makes the final reversal deeply satisfying. Prefer small human cruelties to speeches.",
    "hope": "Story editor. Identify the hero's want, a guide's actionable plan and the skill that lets the hero win. "
            "Give them two distinct advances in Part 1 that the audience can understand by ear. "
            "Turn a punishment into an opportunity without a rescue or coincidence.",
    "cuts": "Episode editor. For each unfinished part, propose a precise cut on a costly action or discovery. "
            "Show how the next scene answers it immediately. Plant the strongest final payoff in Part 1."
}


def notes(trial, script):
    """Each specialist reads the same script, never the other specialists' notes."""
    return {role: trial.ask("room-" + role,
            assignment + " Keep the strongest moment. Limit the note to 65 words of playable changes "
            'using existing characters. Return {"note":"..."}.\n' + trial.brief + "\n" + script,
            ["note"], trial.args.reviewer)["note"] for role, assignment in SPECIALISTS.items()}


def edit(trial, story):
    if trial.args.parts < 2:
        raise ValueError("The story room needs at least two parts")
    advice = notes(trial, story["script"])
    prompt = "\n".join([trial.format, trial.brief,
        "You're the lead screenwriter. Make the smallest set of changes that makes this drama unforgettable. "
        "Resolve conflicting notes in favor of human behavior. Keep the plot easy to follow with the screen off. "
        "Start in conflict. Let us hear the demand, both precise losses and one intimate reason to fight in the "
        "first 32 spoken words. Give the villain a real interest in winning. Let the hero use the guide's advice. "
        "Each time the hero gains ground, collect a price. End each unfinished part on a move that changes the game. "
        "Write the final script only. No one should sound like they read the notes.",
        *advice.values(), "Original draft:", story["script"]])
    editor = "codex-medium" if trial.args.writer == "codex" else trial.args.writer
    return trial.ask("room", prompt, ["title", "script"], editor), advice


def listen(trial, step, opening, episode):
    """Separate first-time viewers get dialogue and visible action only."""
    task = ("You just saw this opening once. What did you actually understand? "
            "Give the exact demand, cost of refusal to the protagonist, danger to anyone else, and "
            "why it matters personally. Answer in plain language. Unknown if you had to guess. "
            'Return {"demand":"...", "cost":"...", "other":"...", "bond":"..."}.')
    start = trial.ask(step + "-first", task + "\n" + opening, ["demand", "cost", "other", "bond"],
                      trial.args.reviewer)
    task = ("You just saw this episode once. Recall the opponent's reason, two separate setbacks, two different "
            "steps toward winning, the connection between the clues and the exact thing you want answered next. "
            "State any confusion in a short sentence. Unknown if unclear. No invented motives or extra facts. "
            'Return {"motive":"...", "setbacks":"...", "advances":"...", "logic":"...", "next":"...", "confusion":"..."}.')
    end = trial.ask(step + "-watch", task + "\n" + episode,
                    ["motive", "setbacks", "advances", "logic", "next", "confusion"], trial.args.reviewer)
    return dict(opening=start, episode=end)


def repair(trial, story, recall, replace_episode, check_episode):
    """Localize the listener's confusion without rewriting the remaining episodes."""
    prompt = ("An actor has one more take of Part 1. Compare these listeners' recollections to what the script "
              "actually means. Fix what was missed. Preserve the best lines, pace, genuine emotion, all facts "
              "and the exact handoff. Make the first 30 words land as a threat and a deeply personal refusal "
              "with both losses concrete. Make each setback, each step towards hope and the link between them "
              "impossible to miss. Let the hero connect the dots in everyday language. No new twists. "
              "Keep the same length. Parts 2 onward are locked. Return just Part 1 in the same format, without "
              'headings, as {"episode":"..."}.\n' + trial.brief + "\nListeners:\n" +
              json.dumps(recall, ensure_ascii=False) + "\n" + story["script"])
    result = trial.ask("listener", prompt, ["episode"], validate=check_episode)
    return replace_episode(story, result["episode"])


def apply_changes(script, edits):
    """Apply numbered dialogue pickups atomically. Never let a pickup cross a part boundary."""
    lines = script.splitlines()
    if not isinstance(edits, list) or not 1 <= len(edits) <= 8:
        raise ValueError("Expected one to eight edits")
    changes = {}
    for edit in edits:
        if not isinstance(edit, dict):
            raise ValueError("Invalid change")
        line, text = edit.get("line"), edit.get("text")
        if (type(line) is not int or line in changes or not 1 <= line <= len(lines)
                or not lines[line - 1].strip() or lines[line - 1].lstrip().startswith("===")
                or not isinstance(text, str) or not text.strip() or "===" in text
                or len(text.splitlines()) > 3 or len(text.split()) > 45):
            raise ValueError("Invalid line or part boundary")
        changes[line] = text.strip()
    for line, text in changes.items():
        lines[line - 1] = text
    return "\n".join(lines)


def continuity(trial, story, episode, read_first):
    """Test a finished Clarity draft by ear and repair the weakest causal links."""
    questions = (
        "You heard this scene once without a synopsis. Explain it to a friend in plain words. "
        "What must the hero do and exactly what will each person lose? Why risk it for this person? "
        "What does the opponent stand to gain? How does the hero's first move lead to the last? "
        "What question makes you want to keep watching? Be specific and say unknown wherever the "
        "episode doesn't supply the answer. Where did you have to guess? "
        'Return {"loss":"...", "bond":"...", "motive":"...", "chain":"...", "next":"...", "guess":"..."}.\n')
    answers = trial.ask("continuity-listener", questions + episode,
                        ["loss", "bond", "motive", "chain", "next", "guess"], trial.args.reviewer)
    script = story["script"]
    reviews = story["reviews"]
    prompt = ("Final continuity edit. Fix the few places where the listener had to guess. Keep the wit, "
              "character voices and hard choices. Start on a demand. Keep both specific losses and the human "
              "reason to fight clear in 30 spoken words. In Part 1 make two escalating costs and two distinct "
              "advances unmistakable. Let the hero say just enough to connect the clue to what it proves. "
              "Make each unfinished part end on a costly act that earns the next scene. Fix any contradiction "
              "between parts without adding a subplot, sudden rescue or convenient confession. Favor substitutions "
              "over additions. Aim for 4 to 8 surgical line changes. Change at least one Part 1 line. "
              "Each replacement includes the speaker label or brackets and may contain 1 to 3 lines, "
              "maximum 45 words. Never edit a heading or blank line. "
              'Return {"edits":[{"line":2,"text":"..."}]}.\n' + trial.brief +
              "\nFirst-time listener:\n" + json.dumps(answers, ensure_ascii=False) +
              "\nOpening concern: " + reviews["opening"]["fix"] +
              "\nEpisode concern: " + reviews["episode"]["fix"] +
              "\nContinuity concern: " + reviews["arc"]["evidence"] + "\n" +
              "\n".join(f"{n}. {s}" for n, s in enumerate(script.splitlines(), 1)))
    editor = "codex-medium" if trial.args.writer == "codex" else trial.args.writer

    def validate(r):
        changed = apply_changes(script, r.get("edits"))
        if read_first(changed) == episode:
            raise ValueError("The listener needs a changed Part 1")

    result = trial.ask("continuity-lines", prompt, [], editor, validate)
    return dict(story, script=apply_changes(script, result["edits"])), answers
