"""Measure repeatability and sensitivity to missing story beats without changing the rubric."""
import argparse
import concurrent.futures
import json
from pathlib import Path
import signal
from statistics import mean

import story_lab as lab


# Original short test scenes. Each pair changes only the evidence for the named dimension.
CASES = [
    ("stakes", "opening",
     'FOREMAN: "Blame Dad for the spill by noon or you both lose your jobs and your company flat tonight."\n'
     'RINA: "He worked nights for ten years to send me to college. You pinned this on him?"',
     'FOREMAN: "Think about Dad and get back to me when you can."\n'
     'RINA: "He worked nights for ten years to send me to college. You pinned this on him?"'),
    ("bond", "opening",
     'OWNER: "Evict Mrs Lee today or I fire you and change the locks on your flat too."\n'
     'TOM: "She sold her wedding ring to pay for my hearing aids. I still have the receipt."',
     'OWNER: "Evict Mrs Lee today or I fire you and change the locks on your flat too."\n'
     'TOM: "The front door is on the other side of the building. I can see it from here."'),
    ("motive", "episode",
     'BOSS: "Drop the complaint. My brother owns that factory. If the council closes it, our family loses everything."\n'
     'JO: "My son lost a finger in that press. Give me the form."\n[BOSS tears it up.]\n'
     'JO: "Fine. I’ll tell them myself."\n[Jo walks into the council chamber holding her son’s work glove.]',
     'BOSS: "Drop the complaint. I have my reasons. I won’t tell you why."\n'
     'JO: "My son lost a finger in that press. Give me the form."\n[BOSS tears it up.]\n'
     'JO: "Fine. I’ll tell them myself."\n[Jo walks into the council chamber holding her son’s work glove.]'),
    ("hope", "episode",
     'FOREMAN: "Say Dad broke the lock or I fire you too. My son needs his job."\n'
     'JO: "You said it happened at noon."\n'
     'DAD: "Check my time card."\n[Jo photographs his card.]\nJO: "You clocked out at eleven."\n'
     'JO: "Mo, you drove him home. Will you say so at the hearing?"\nMO: "I’ll take you there now."\n'
     'FOREMAN: "Give me your keys. Both of you."',
     'FOREMAN: "Say Dad broke the lock or I fire you too. My son needs his job."\n'
     'JO: "You said it happened at noon."\nDAD: "I don’t know what to do."\n'
     'JO: "Neither do I."\n[They wait.]\nFOREMAN: "Give me your keys. Both of you."'),
    ("ending", "episode",
     'MUM: "Deny he raised you or I cancel your wedding. I told them I brought you up alone."\n'
     'LEE: "He still sets a place for me every Sunday."\n[Mum rips his name card in half.]\n'
     '[Lee takes the microphone.]\nLEE: "Before the vows, I’d like my father to take my mother’s seat."',
     'MUM: "Deny he raised you or I cancel your wedding. I told them I brought you up alone."\n'
     'LEE: "He still sets a place for me every Sunday."\n[Mum rips his name card in half.]\n'
     '[Lee looks at the floor.]\nLEE: "What do I do now?"'),
    ("payoff", "arc",
     'Intended need and mechanism for the editor to verify: significance / status_reversal\n'
     '=== PART 1 ===\nHEAD: "Take your name off the design or you’re fired. The client wants an architect, not a cleaner."\n'
     'LIN: "I built that model."\nPAT: "Show the client how your stairs fold. Nobody else can do it."\n'
     '[Lin carries the model into the meeting.]\nHEAD: "Leave your keys on the way out."\n'
     '=== PART 2 ===\n[Lin folds the stairs. The entire ground floor opens for wheelchairs.]\n'
     'CLIENT: "Who drew this?"\n[Lin signs the drawing in front of her boss.]\n'
     'CLIENT: "Lin, I want you leading the design meeting on Monday. Bring your model."',
     'Intended need and mechanism for the editor to verify: significance / status_reversal\n'
     '=== PART 1 ===\nHEAD: "Take your name off the design or you’re fired. The client wants an architect, not a cleaner."\n'
     'LIN: "I built that model."\nPAT: "Show the client how your stairs fold. Nobody else can do it."\n'
     '[Lin carries the model into the meeting.]\nHEAD: "Leave your keys on the way out."\n'
     '=== PART 2 ===\n[The client checks the time.]\nCLIENT: "Lunch?"\n'
     'HEAD: "Let’s go."\n[They leave. Lin eats a sandwich and goes home.]')
]


def probe(args, provider, case):
    dimension, role, intact, weakened = case
    config = argparse.Namespace(output=args.output / provider, reviewer=provider, parts=2, seconds=60,
                                dialogue=70, cached_only=args.cached_only)
    trial = lab.Trial(dict(id=dimension, need="test", mechanism="test", idea="test"), config)
    ratings = [trial.read(name, role, text)["scores"][dimension]
               for name, text in (("original", intact), ("repeat", intact), ("weakened", weakened))]
    return dict(provider=provider, dimension=dimension, original=ratings[0], repeat=ratings[1],
                weakened=ratings[2], difference=mean(ratings[:2]) - ratings[2], drift=abs(ratings[0]-ratings[1]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--cached-only", action="store_true")
    args = parser.parse_args()
    signal.signal(signal.SIGTERM, lab.cancel)
    signal.signal(signal.SIGINT, lab.cancel)
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        jobs = [pool.submit(probe, args, provider, case) for case in CASES for provider in ("codex", "agy")]
        rows = [job.result() for job in jobs]
    lab.save(args.output / "calibration.json", rows)
    print(json.dumps(rows))


if __name__ == "__main__":
    main()
