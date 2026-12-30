"""New Game+ through the native slot picker, disk writer, opening and Continue.

Create a signed clear fixture on a private HDD using a real new game of the
requested mode. The marker and the older inventory are test inputs. Only the
game writes C2Save.dat. The credits case enters the ending on a copied,
unfinished Crazy save and lets the game set the marker instead. The second
start needs no memory writes in any case.
"""
import json
import struct
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import cvtest

SIZE = 0x13EB0
INFO, INV, CHART, STORY = 0x90, 0x79C, 0xC2CC, 0xC400
MODES = ("newgame", "crazy", "trevor")


def word(data, at):
    return struct.unpack_from("<I", data, at)[0]


def slots(hdd):
    data = next(hdd.rglob("C2Save.dat")).read_bytes()
    return [data[p:p + SIZE] for p in range(0x120, 0x120 + SIZE * 5, SIZE)]


def until(cond, shot=None, **extra):
    step = {"until": cond, "poll": "8f:wait", "timeout": 35, "stable": 2, "why": "ui", **extra}
    if shot:
        step["shot"] = shot
    return step


def press(button, wait=16, **extra):
    return {"press": f"0f:{button}:4f,6f:wait:{wait}f", **extra}


def steps(name):
    return cvtest.load(HERE / "scenarios" / (name + ".json"))["steps"]


def seed(mode, eu, dest, full=False):
    pages = steps(MODES[mode])
    start = next(i for i, page in enumerate(pages) if page.get("shot") == "slots")
    inv, chart, progress, lookup = ((0xB31CB0, 0xB09230, 0xB23258, 0xB48E48) if eu else
                                   (0xB2A350, 0xB01C20, 0xB1B900, 0xB414E8))
    changes = {progress: 0x6000, progress + 0x54C0: 1, inv + 0x484: 0x10142}
    if full:
        # The packed roster has already finished NG+5. Save cycle 6 and
        # check that Continue still applies the fifth difficulty tier.
        changes[(0xB2B060 if eu else 0xB23700) + 4] = 5
    if mode != 2:
        # The existing midgame test save includes five Devils, one in storage,
        # a shard, equipment, abilities and materials. Rebuild the live ID index
        # too, since the serializer asks for the currently selected Devil.
        donor = slots(cvtest.SAVES / "user19eu")[0]
        for base, offset, length in ((inv, INV, 0x484), (inv + 0x504, INV + 0x504, 0xA9B8),
                                     (chart, CHART, 0x134)):
            for i in range(0, length, 4):
                val = word(donor, offset + i)
                if val:
                    changes[base + i] = val
        for i in range(word(donor, INV + 0xAEB8)):
            changes[lookup + 4 * word(donor, INV + 0x2974 + 0x238 * i)] = i
    else:
        # A second whip (Ice Whip), equipped, and Holy Water selected.
        changes[inv] = 0x10000 + 71  # the US release starts with this whip equipped only
        changes[inv + 4] = 0x10000 + 73
        player = inv + 0x2970
        for attribute, val in ((4, 220), (5, 220), (6, 220), (30, 90), (31, 90), (32, 90),
                               (33, 40), (35, 35), (41, 73), (87, 366)):
            changes[player + attribute * 4] = val
    # Retain the original three-digit cases too. Carry four-digit HP through
    # the native writer, the title slot picker, NG+ and a subsequent Continue.
    if eu:
        for stat, hp in ((4, 1234), (5, 1234), (6, 1156)):
            changes[inv + 0x2970 + 4 * stat] = hp
    writes = [f"0:poke={a:X}/{n}" for a, n in changes.items()]
    if full:
        # The donor has five Devils. Fill all seven pockets and the rest
        # of the 60 actor records so the next story award has no free ID.
        def actor(i):
            return inv + 0x2970 + i * 0x238

        for i in range(6, 60):
            writes += [f"0:memcopy={actor(i):X}/{actor((i - 1) % 5 + 1):X}/238",
                       f"0:poke={actor(i) + 4:X}/{i}", f"0:poke={lookup + i * 4:X}/{i}",
                       f"0:poke={actor(i) + 96 * 4:X}/{max(0, i - 7)}"]
        writes += [f"0:poke={inv + 0xAE90 + i * 4:X}/{i + 1}" for i in range(7)]
        writes += [f"0:poke={actor(4) + 96 * 4:X}/0", f"0:poke={inv + 0xAEAC:X}/7",
                   f"0:poke={inv + 0xAEB8:X}/60"]
    setup = [{"press": ",".join(writes[i:i + 64] + ["0f:wait:5f"])} for i in range(0, len(writes), 64)]
    saved = until("ui.screen == 'away' and ui.msg == 'saved'", "seeded", stable=1,
                  expect=[f"mode == {mode}"], save_as=str(dest))
    return [*pages[:start + 1], *setup, press("a", 3), saved]


def credits(dest):
    # Enter the retail end sequence, skip the roll, advance the unlock
    # messages, then save in slot 2 beside the unfinished original.
    return [*steps("title-continue"), playable(),
            {"press": "0:poke=B2352C/17,0f:wait:110f", "shot": "credits", "expect": ["mode == 1"]},
            until("ui.screen == 'save_slots' and save_cursor == 1", "clear-save",
                  poll="0f:start:4f,5f:wait:54f", poll_by=[["ui.kind == 4", "20f:wait"],
                                                         ["ui.box == 1", "0f:a:4f,5f:wait:40f"]],
                  timeout=140, expect=["not plus_source and not plus_target"]),
            press("down", expect=["save_cursor == 2"]), press("a", 4),
            until("ui.screen == 'saved'", "finished", stable=1, save_as=str(dest))]


def checks(source, target, mode):
    # Compare the native first save before the game advances or changes its
    # position. Everything outside the carry list starts from the new run.
    errors = []
    if not word(target, 0):
        return ["destination still empty"]
    if word(target, INFO) != mode or word(target, INFO + 4) != word(source, INFO + 4) + 1:
        errors.append("mode or cycle")
    if word(target, INFO + 8) or target[INFO + 12:INFO + 14] != b"\x05\x01":
        errors.append("clock or location")
    if word(target, STORY) != 0x4000 or any(target[STORY + 0x54C0:STORY + 0x54C0 + 1056]):
        errors.append("completion or exploration")
    if any(target[INV + 0x484:INV + 0x504]):
        errors.append("key items")
    for a, b, name in [(0, 0x430, "items"), (0x2978, 0x298C, "level/HP"),
                       (0x29E8, 0x2A28, "stats/gear"), (0xAEB4, 0xAEBC, "gold/roster size"),
                       (0x504, 0x2970, "shards"), (0x2BA8, 0xAEB4, "Devils/party")]:
        if source[INV + a:INV + b] != target[INV + a:INV + b]:
            errors.append(name)
    if source[CHART + 8:STORY] != target[CHART + 8:STORY]:
        errors.append("chart")
    if mode == 2 and word(target, INV + 0x2970 + 87 * 4) != 366:
        errors.append("Trevor subweapon")
    if mode != 2:
        def skills(save):
            return {word(save, INV + i) & 0xFFFF for i in range(0x430, 0x484, 4)}

        learned = skills(target)
        if (learned & {276, 277} != skills(source) & {276, 277} or {271, 272} & learned or
                word(target, INV + 0x2970 + 66 * 4)):
            errors.append("Devil or movement abilities")
    return errors


def playable():
    return until("player.active and not loading and not menu and not cutscene and not modal and not camera.special",
                 timeout=100, poll_by=[["movies.name", "0:start,30f:wait"], ["cutscene", "0:start,45f:wait"],
                                       ["menu", "0:b,30f:wait"]])


def title_picker(overwrite, tier):
    # The credits fixture has an unfinished slot before the clear, which
    # also gives us a real occupied destination. Reject overwrites first.
    source = 2 if overwrite else 1
    route = [
        press("up", expect=["ui.title.cursor == 0", "'ngplus.focus' not in menu_texts"]),
        press("up", shot="plus", expect=["'ngplus.focus' in menu_texts", "'art.plus' in menu_texts"]),
        press("up", expect=["'native.focus' in menu_texts"]),
        press("down", expect=["'ngplus.focus' in menu_texts"]),
        press("a"), until(f"ui.screen == 'load_slots' and plus_source == {source}", "source",
                          expect=[f"save_cycle == {5 if tier == 5 else 0}"]),
        press("down", expect=["not plus_source"]), press("a", expect=["not plus_target"]),
        press("up"), press("a", expect=[f"plus_target == {source + 1}"]),
        press("up"), press("a", shot="protected", expect=["'ngplus.yes' not in menu_controls",
                                                          f"plus_source == plus_target == {source}"]),
        press("b", expect=["not plus_target"]), press("a"), press("up" if overwrite else "down"),
    ]
    if overwrite:
        route.extend([
            press("up", expect=["plus_target == 1"]),
            press("a", shot="overwrite", expect=["'ngplus.focus.no' in menu_texts"]),
            press("a", expect=["'ngplus.yes' not in menu_controls", "plus_target == 1"]),
            press("a"), press("b", expect=["'ngplus.yes' not in menu_controls"]),
            press("a"), press("left", shot="yes", expect=["'ngplus.focus.yes' in menu_texts"]),
        ])
    else:
        route.append(press("a", shot="empty", expect=["plus_target == 3", "'ngplus.focus.yes' in menu_texts",
                                                       f"plus_tier == {tier}"]))
    return route


def start(mode, from_credits=False, full=False, source_name=None, four_digits=False):
    title = until("ui.screen == 'title' and ui.title.live == 1 and ui.title.cursor == 1 and ui.title.since >= 1",
                  timeout=120)
    play = playable()
    cycle = 6 if full else 1
    name = source_name if source_name is not None else "BBB"
    expected = [f"mode == {mode}", f"cycle == {cycle}", "map == 5 and room == 1", f"name == {name!r}", "disk_ok"]
    if from_credits:
        expected += ["player.exp == 180", "player.gold == 45", "player.hp_max == 130",
                     "len(evo.devils) == 1", "devil_out.id == 1"]
    else:
        if four_digits:
            expected += ["player.hp_max == 1234", "player.hp == 1156"]
        else:
            expected += [f"player.hp_max == {220 if mode == 2 else 311}"]
        if mode == 2:
            expected += ["player.mp_max == 90", "not evo.devils"]
        else:
            expected += ["player.exp == 30202", "player.gold == 3353",
                         f"len(evo.devils) == {59 if full else 5}", "devil_out.id == 5"]
    load = steps("title-continue")
    dest = 1 if from_credits else 3
    select = until(f"ui.screen == 'load_slots' and save_cursor == {dest}", "resume",
                   poll_by=[[f"ui.screen == 'load_slots' and save_cursor != {dest}",
                           "0f:up:4f,6f:wait:12f" if from_credits else "0f:down:4f,6f:wait:12f"]],
                   expect=["not plus_source and not plus_target", f"save_cycle == {cycle}"])
    walk = {"press": "0f:lsu:40f,42f:wait:5f", "shot": "walk",
            "expect": ["player.pos[2] - prev.player.pos[2] > 100", f"mode == {mode}"]}
    if source_name is not None:
        choose = title_picker(from_credits, min(5, cycle))
    else:
        choose = [
            press("up"), until("ui.title.cursor == 0"), press("a"), until("ui.screen == 'name'"),
            {"press": "0f:right:4f,20f:a:4f,38f:a:4f,56f:a:4f,74f:start:4f,100f:a:4f"},
            until("ui.screen == 'name_confirm' and ui.yes_no == 0"), press("a"),
            until("ui.screen == 'save_slots' and plus_source == 1 and not plus_target", "eligible"),
            press("y", shot="ask", expect=["plus_target == 2", f"plus_tier == {min(5, cycle)}",
                                            f"any('Difficulty {min(5, cycle)}/5' in t for t in menu_texts)",
                                            "'ngplus.from' in menu_controls",
                                            "'ngplus.to' in menu_controls", "'ngplus.actions' in menu_controls"]),
            press("left", shot="last", expect=["plus_target == 5"]),
            press("b", shot="cancel", expect=["not plus_target", "plus_source == 1", "ui.screen == 'save_slots'"]),
            press("down", shot="guide", expect=["not plus_source", "'ngplus.hint' in menu_controls"]),
            press("y", expect=["not plus_target"]),
            press("up"), press("y"), press("right", expect=["plus_target == 3"]),
        ]
    return [title, *choose,
            press("a", 3), until("ui.msg == 'saved' and ui.screen == 'away'", "written", stable=1,
                                expect=["disk_ok", f"cycle == {cycle}"]),
            {**play, "shot": "started", "expect": expected}, walk,
            {"press": "0:back+start:1850,1950:wait:100"}, title,
            *load[1:3], select, *load[3:], {**play, "shot": "reloaded", "expect": expected}]


def change_summon():
    # The player's Summons page starts on the first pocket. Choose the
    # second, confirm Yes, then check the summoned actor back in play.
    return [press("start", 60, expect=["menu"]), press("a", 65, shot="summons", expect=["menu"]),
            press("down", 27), press("a", 72, shot="choose", expect=["menu"]),
            press("a", 90), playable(),
            {"press": "0f:wait:60f", "shot": "changed",
             "expect": ["not menu", "devil_out.id == 2", "devil_out.hearts == 169", "len(evo.devils) == 5"]}]


def full_roster():
    # Enter a room that offers a class missing from this roster. A failed
    # allocation here used to leave the screen black indefinitely.
    visit = {"press": "0:warp=11.13,5f:wait:45f"}
    return [visit,
            until("map == 11 and room == 13 and not loading and not modal and 'ngplus.full' in menu_controls",
                  "full", expect=["len(evo.devils) == 59", "devil_out.id == 5"]),
            # Release one of the synthetic stored copies through Julia.
            {"press": "0:warp=13.18,5f:wait:30f"}, playable(),
            {"press": "0f:lsu:90f", "expect": ["map == 13 and room == 18", "'ngplus.full' not in menu_controls"]},
            press("b", 45), press("down"), press("a", 50), press("down"), press("down"), press("a", 50),
            press("a", 50, shot="deposited"), press("a", 50), press("up"),
            press("a", 50, shot="space", expect=["len(evo.devils) == 58"]),
            {"press": "0f:b:5f,52f:b:5f,100f:b:5f,148f:b:5f,197f:wait:60f"}, playable(), visit,
            until("map == 11 and room == 13 and player.active and not loading and not cutscene and not modal "
                  "and not menu and len(evo.devils) == 59 and devil_out.id == 9",
                  "award", timeout=80, stable=3, poll="0f:wait:18f",
                  poll_by=[["ui.screen == 'name'", "0f:a:4f,20f:start:4f,40f:a:4f,50f:wait:20f"],
                           ["ui.kind == 5", "0:a,35f:wait"], ["modal", "0:a,42f:wait"],
                           ["cutscene", "0:start,45f:wait"], ["menu", "0:b,32f:wait"]],
                  expect=["'ngplus.full' not in menu_controls"])]


class CheckGame(cvtest.Game):
    def __init__(self, build, folder, scenario, **kwargs):
        self.before = slots(Path(scenario["save"]))
        self.source = self.before[1 if scenario["name"] == "plus-credits" else 0]
        self.dest = 0 if scenario["name"] == "plus-credits" else 2
        self.mode = word(self.source, INFO)
        assert word(self.source, STORY) & 0x2000
        self.checked = False
        super().__init__(build, folder, scenario, **kwargs)

    def play(self, entries, limit=None):
        state, seconds, error = super().play(entries, limit)
        if state:
            ui = state.get("ui") or {}
            if not self.checked and ui.get("msg") == "saved" and ui.get("screen") == "away":
                after = slots(self.folder / "hdd")
                errors = checks(self.source, after[self.dest], self.mode)
                for i in range(5):
                    if i != self.dest and after[i] != self.before[i]:
                        errors.append(f"slot {i + 1} changed")
                if errors:
                    print("slot comparison failed", errors)
                self.checked = not errors
            state["disk_ok"] = self.checked
        return state, seconds, error


def main():
    name, build = sys.argv[1:3]
    from_credits = name == "plus-credits"
    full = name == "plus-full-eu"
    mode = 1 if from_credits or full or "crazy" in name else 2 if "trevor" in name else 0
    eu = name.endswith("-eu")
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        save = root / "cleared"

        def run(label, route, **opts):
            path = root / (label + ".json")
            case = {"name": label, "release": "eu" if eu else "usa", "steps": route, **opts,
                    "settings": {"title_combo": True, "game_language": 1, "button_layout": int(eu)}}
            path.write_text(json.dumps(case), encoding="utf-8")
            return cvtest.run(path, Path(build), False, review="none",
                              game_type=CheckGame if label == name else cvtest.Game)

        if from_credits:
            if not run(name + "-ending", credits(save), save="user1118"):
                return 1
            if slots(save)[0] != slots(cvtest.SAVES / "user1118")[0]:
                print("original unfinished slot changed")
                return 1
        elif not run(name + "-seed", seed(mode, eu, save, full)):
            return 1
        # Exercise both entry points. The title path reuses the slot name.
        source_name = None
        if eu or from_credits:
            source = slots(save)[1 if from_credits else 0]
            source_name = source[INFO + 16:INFO + 48].split(b"\0")[0].decode("ascii")
        route = start(mode, from_credits, full, source_name, four_digits=eu and not from_credits)
        if full:
            route.extend(full_roster())
        elif mode != 2 and not from_credits:
            route.extend(change_summon())
        # Force a fresh spawn after Continue. Check the room before a
        # carried Devil has time to damage any of the Skeletons.
        hp = 219 if full else 133 if mode == 1 else 108
        route += [{"press": "0:warp=5.3,5f:wait:10f"},
                  until("map == 5 and room == 3 and not loading and len(enemies) >= 2", "skeletons",
                        stable=1, expect=[f"all(e.type == 7 and e.hp == {hp} for e in enemies)"])]
        return 0 if run(name, route, save=str(save)) else 1


if __name__ == "__main__":
    sys.exit(main())
