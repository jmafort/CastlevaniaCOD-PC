"""Weekly checks of record-local event counters on the summoned form's chart."""
import json
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import cvtest

# form, special ability, inherited ability, seeded event count, target
CASES = (
    ("phoenix", 41, 29, 18, 7, 50),
    ("the-end", 4, 68, 65, 12, 20),
    ("golem", 27, 10, 3, 37, 100),
    ("salamander", 20, 51, 46, 98765, None),
)


def seed(form, inherited, count):
    fields = {4: form, 0xA4: 17, 0x130: count, 0xEC: inherited, 0x188: 0}
    # Twelve learned slots and four (level, kind) pairs on the pause page's evolution history.
    fields.update({0xBC + 4*i: inherited if i == 0 else 0 for i in range(12)})
    fields.update({0x14C + 4*i: int(i == 0) for i in range(4)})
    fields.update({0x15C + 4*i: form if i == 0 else 0 for i in range(4)})
    return ",".join(f"0:devil=5/{offset:X}/{value}" for offset, value in fields.items()) + ",2f:wait:3f"


def make_case(release, case):
    label, form, ability, inherited, count, target = case
    fixture = cvtest.load(HERE / "scenarios" / "devil-chart.json")
    fixture.pop("after", None)  # load() already expanded the title route
    steps = fixture["steps"]
    seed_step = next(i for i, step in enumerate(steps) if step.get("shot") == "seed")
    fixture["name"] = "chart-" + label + "-" + release
    fixture["release"] = release
    fixture["steps"] = steps[:seed_step] + [
        {"press": seed(form, inherited, count), "shot": "seed",
         "expect": [f"devil_out.special == {count}"]},
        next(step for step in steps if step.get("shot") == "tree"),
        {"press": "0:a,1100:wait", "shot": "own-form", "chart_counts": True,
         "expect": [f"devil_out.chart_form == {form}", "devil_out.record_hex == shots['seed'].state.devil_out.record_hex"]},
    ]
    where = f"ability {ability} drawn "
    row = 1 if form in (20, 27) else 0
    if target:
        fixture["steps"][-1]["expect"].append(f"screen.chart_counts[{row}] == '{count}/{target}'")
        fixture["steps"][-1]["expect"].append(f"any('{where}{count}/{target} at' in line for line in log)")
        # A change while the menu is already open must be picked up on its next draw.
        fixture["steps"].append({"press": "0:devil=5/130/0,2f:wait:4f", "shot": "cleared", "chart_counts": True,
                                 "expect": [f"screen.chart_counts[{row}] == '0/{target}'",
                                            f"any('{where}0/{target} at' in line for line in log)"]})
        fixture["steps"].append({"press": f"0:devil=5/C0/{ability},2f:wait:5f"})
        fixture["steps"].append({"press": "0f:wait:5f", "shot": "learned", "chart_counts": True,
                                 "expect": [f"evo.devils[4].abilities[1] == {ability}",
                                            f"screen.chart_counts[{row}] == ''",
                                            f"not any('{where}' in line for line in log)"]})
        if form == 27:
            fixture["steps"][-1]["expect"].append("not any('ability 9 drawn' in line for line in log)")
    else:
        fixture["steps"][-1]["expect"].append(f"screen.chart_counts[{row}] == ''")
        fixture["steps"][-1]["expect"].append(f"not any('{where}' in line for line in log)")
        fixture["steps"].append({"press": "0:down,800:wait", "shot": "movement-hint",
                                 "expect": ["any('locked ability 51 condition 2783' in line for line in log)"]})
    return fixture


def prerequisite(release):
    fixture = make_case(release, CASES[2])
    start = next(i for i, s in enumerate(fixture["steps"]) if s.get("shot") == "seed")
    tree = fixture["steps"][start+1]
    fixture["name"] = "chart-prerequisite-" + release
    fixture["steps"][start:] = [
        {"press": seed(31, 13, 37), "shot": "homing-eye-learned"},
        tree,
        {"press": "0:a,1100:wait", "shot": "without-brute-force",
         "expect": ["any('ability 2 drawn /200 at' in line for line in log)", "devil_out.special == 37",
                    "not any('37/100 at' in line for line in log)"]},
        {"press": "0:devil=5/C0/1,2f:wait:4f", "shot": "with-brute-force",
         "expect": ["any('ability 2 drawn 17/200 at' in line for line in log)"]},
    ]
    return fixture


def no_summon(release):
    fixture = make_case(release, CASES[0])
    start = next(i for i, s in enumerate(fixture["steps"]) if s.get("shot") == "seed")
    tree = fixture["steps"][start+1]
    summoned = 0xB3CB60 if release == "eu" else 0xB35200
    suppressed = 0xB08528 if release == "eu" else 0xB00F14
    fixture["name"] = "chart-no-summon-" + release
    fixture["steps"][start:] = [
        {"press": seed(38, 18, 0), "expect": ["devil_out.id == 5"]},
        tree,
        {"press": "0:a,1100:wait", "shot": "summoned",
         "expect": ["any('ability 27 drawn 17/40 at' in line for line in log)"]},
        # The live actor can be suppressed while its saved ID still names this form.
        {"press": f"0:poke={suppressed:X}/1,2f:wait:4f"},
        {"press": "0f:wait:5f", "shot": "suppressed", "chart_counts": True,
         "expect": ["devil_out.id == 5 and devil_out.chart_form == 38", "screen.chart_counts == ['', '']",
                    "any('chart: retail ability row' in line for line in log)",
                    "not any('devil chart:' in line for line in log)"]},
        {"press": f"0:poke={summoned:X}/0,2f:wait:4f", "shot": "no-devil", "chart_counts": True,
         "expect": ["devil_out.id == 0", "screen.chart_counts == ['', '']",
                    "any('chart: retail ability row' in line for line in log)",
                    "not any('devil chart:' in line for line in log)"]},
    ]
    return fixture


def main():
    release, build = sys.argv[1:3]
    passed = True
    with tempfile.TemporaryDirectory(dir=cvtest.REPO / "out/test") as temp:
        for scenario in [*(make_case(release, case) for case in CASES), prerequisite(release), no_summon(release)]:
            path = Path(temp) / (scenario["name"] + ".json")
            path.write_text(json.dumps(scenario), encoding="utf-8")
            if not cvtest.run(path, Path(build), False, review="none"):
                passed = False
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
