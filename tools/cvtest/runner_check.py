r"""The test runner's own checks (cvtest.py), no game needed: a stand-in game plays steps through cvtest's play_steps
and end_game, each case one of the ways a step could pass with nothing checked.

usage: python -I tools/cvtest/runner_check.py [--cvtest <cvtest.py>]

  ask-shot    two questions on the same saved screenshot, a missing reference scored as a failure
  capture     a screenshot that could not be taken: the step fails (it passed: "not screen.flat" holds of nothing),
              and passes where the step says "capture": false
  state       a step that ends with no game state: it fails (its expects were skipped and it passed)
  sweep       a sweep with no rooms: the run fails (its row failed, the run did not)
  last-shot   the step's own shot is among shots in its expects (they saw the earlier ones only: a check over every
              try missed the last)
  retries     a click played again is counted (only warned of); one whose expect reads the step's log is not played
              again for it (the replay's check sees no log: it was clicked three times)
  kill        a game that does not close is killed: a failure in a test about closing ("clean_exit"), a warning
              in the report's end row elsewhere (said nowhere)
  exited      a game that had already ended with code 42 when it is closed: a failure in a test about closing (it
              passed, its code never collected), a warning elsewhere
  discs-exit an empty-disc game writes its message and exits during the same poll: the log is still checked
  bars       a step's "bars": shots of a still scene registered (a moved one found, one with nothing to register
              by not), a grille's bars strong over the sky between them, 1 without them
  column      a step's "column": the screen's last physical column in step with the rows a column inside it ends,
              and not when it alone is a row lower, the bars stop short of it or it is black
  samples     a step's "samples": several frames, each measured and kept by its index and frame number, the step's
              value their median, a moved one registered; one frame twice or a capture missing fails the step;
              "play" played between the frames
  until       an until that never holds fails its step and stops the run; one on the settings, an earlier shot
              (shots["<shot>"]) or the release holds as the same expect would (until saw no settings: always None);
              "stable": 2 takes a page held two polls in a row, not one passed through
  late        an until whose state holds only in a poll that came back after its time (a stalled game) fails (the
              late true passed); one that holds in time passes
  watchdog    a scenario's "watchdog" ends an until waiting past it and fails it; a timed-out until says its "why"
  areas       suite.py's areas: every row (both platforms) in one or more of the vocabulary, every area a row's,
              every tracked file in PATH_AREAS; a changed file chooses its areas' rows, one nobody mapped the release tier
  check       suite.py --check: ready with both platforms' release runs, an old or failed weekly run said loudly but
              not blocking; not ready without a release-tier test, on another commit, package or base, or failed
  cache-list  a shader cache that cannot be listed is None, not an empty cache (a missing or empty one is [])
  rotation    suite.py's languages: one of German, French, Spanish, Italian a week by the ISO week, the rows that
              play every week never rotated out, a focused run's four languages only for a language-specific file
  sound       suite.py on Linux: a sound server's socket that comes late is waited for, one that never comes (or the
              dummy driver) is said and fails the tests about sound, unplayed
  title-state Back + Start's snapshots and the log's times: return_state and armed_state read from the live folder
              (None when the game wrote none: the expect fails), timed has the step's lines with their seconds and
              when() the first match's (a return that came too soon after the focus did fails)
  words       menu-language's Back + Start description in the seven languages is words.h's row (a change of one
              without the other)
  gpu-times   timings count the step's whole seconds, separating AO from all the lighting work

--cvtest checks another copy of the runner (an older one, to see the gaps it had). Each case prints ok or GAP; the
exit code is 1 if any is a gap. The kill case waits the 8 s cvtest gives a game to close.
"""
import importlib.util
import json
import signal
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent


def load(path):
    spec = importlib.util.spec_from_file_location("cvtest_checked", path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def picture(level, w=64, h=36):
    """a screenshot of one brightness with a stripe, so it is not one colour: width, height, BGRA rows"""
    px = bytearray()
    for y in range(h):
        for x in range(w):
            v = level if x % 8 else 255 - level
            px += bytes((v, v, v, 255))
    return w, h, bytes(px)


class FakeGame:
    """what play_steps asks of a game: each command's state from states (a list, or a function of the command's
    number), screenshots from pictures (None: none could be taken)"""

    def __init__(self, folder, states, pictures=None, controls=()):
        self.folder, self.live, self.n, self.hwnd = folder, folder / "live", 0, 1
        self.live.mkdir(parents=True, exist_ok=True)
        self.states, self.pictures, self.controls = states, pictures, list(controls)

    def alive(self):
        return True

    def play(self, entries, limit=None):
        self.n += 1
        s = self.states(self.n) if callable(self.states) else self.states[min(self.n, len(self.states)) - 1]
        return s, 0.1, None

    def screen(self):
        p = self.pictures
        return p(self.n) if callable(p) else p

    def new_log_lines(self):
        return []

    def menu_controls(self):
        return self.controls

    def menu_texts(self):
        return []

    def menu_places(self):
        return {name: [0, 0, 1, 1] for name in self.controls}

    def menu_control(self, name, timeout=0):
        return [0, 0, 1, 1] if name in self.controls else None

    def click(self, name):
        return None


class LoggingGame(FakeGame):
    """a stand-in whose first command logs lines, with the game's seconds"""

    def __init__(self, folder, states, pictures=None, lines=()):
        super().__init__(folder, states, pictures)
        self.lines = list(lines)

    def new_log_lines(self):
        lines, self.lines = self.lines, []
        return lines


STATE = {"frame": 100, "map": 5, "room": 1, "player": {"active": True, "hp": 100}}


def steps(cv, game, scenario, folder):
    """play_steps' verdict and rows for a scenario"""
    shots = folder / "shots"
    shots.mkdir(parents=True, exist_ok=True)
    results = []
    ok = cv.play_steps(game, dict({"name": "check"}, **scenario), dict(cv.DEFAULT_SETTINGS), shots,
                       {"prev": None, "runlog": []}, results)
    return ok, results


def case_capture(cv, folder):
    game = FakeGame(folder / "a", [dict(STATE, frame=110)], pictures=None)
    ok, rows = steps(cv, game, {"steps": [{"press": "0f:wait:10f", "shot": "s", "expect": ["not screen.flat"]}]},
                     folder / "a")
    if ok:
        return "a step whose screenshot could not be taken passed (not screen.flat held of no screen)"
    game = FakeGame(folder / "b", [dict(STATE, frame=110)], pictures=None)
    ok, rows = steps(cv, game, {"steps": [{"press": "0f:wait:10f", "capture": False, "expect": ["map == 5"]}]},
                     folder / "b")
    if not ok:
        return "a step that says \"capture\": false failed for the screenshot it expects none of: " + str(rows[-1]["errors"])
    return None


def case_state(cv, folder):
    for empty in ({}, None):
        game = FakeGame(folder / f"s{empty!r}", [empty], pictures=picture(120))
        ok, rows = steps(cv, game, {"steps": [{"press": "0f:wait:10f", "expect": ["map == 99"]}]},
                         folder / f"s{empty!r}")
        if ok:
            return f"a step that ended with no game state ({empty!r}) passed, its expect never checked"
    return None


def case_sweep(cv, folder):
    game = FakeGame(folder / "sw", [STATE], pictures=picture(120))  # no rooms.json in live
    ok, rows = steps(cv, game, {"steps": [{"sweep": {}}, {"press": "0f:wait:10f", "expect": ["map == 5"]}]},
                     folder / "sw")
    if ok:
        bad = [r for r in rows if not r["ok"]]
        return "a sweep of no rooms left the run passed" + (f" with a failed row: {bad[0]['errors']}" if bad else "")
    return None


def case_last_shot(cv, folder):
    # three tries, the last bright: "every try dark" must see it and fail, "a try bright" must see it and pass
    pictures = lambda n: picture(200 if n == 3 else 40)
    box = {"mid": [0.1, 0.1, 0.9, 0.9]}
    tries = [{"press": "0f:wait:10f", "shot": f"try{i}", "luma": box} for i in (1, 2)]
    every = "all(s.luma.mid < 100 for k, s in shots.items() if k.startswith('try'))"
    some = "any(s.luma.mid > 100 for k, s in shots.items() if k.startswith('try'))"
    game = FakeGame(folder / "l1", lambda n: dict(STATE, frame=100 + n), pictures=pictures)
    ok, rows = steps(cv, game, {"steps": tries + [{"press": "0f:wait:10f", "shot": "try3", "luma": box,
                                                   "expect": [every]}]}, folder / "l1")
    if ok:
        return "a check over every try passed with its last try (the step's own shot) against it"
    game = FakeGame(folder / "l2", lambda n: dict(STATE, frame=100 + n), pictures=pictures)
    ok, rows = steps(cv, game, {"steps": tries + [{"press": "0f:wait:10f", "shot": "try3", "luma": box,
                                                   "expect": [some]}]}, folder / "l2")
    if not ok:
        return "a check that a try succeeded failed when only the last try (the step's own shot) did"
    return None


def case_retries(cv, folder):
    # the first try of the click leaves the setting as it was, the second takes
    states = [dict(STATE, frame=101, settings_menu=True, fps_counter=False),
              dict(STATE, frame=102, settings_menu=True, fps_counter=True)]
    game = FakeGame(folder / "r", states, pictures=picture(120), controls=["fps_counter"])
    ok, rows = steps(cv, game, {"steps": [{"click": "fps_counter", "press": "0f:wait:4f",
                                           "expect": ["fps_counter"]}]}, folder / "r")
    if not ok:
        return f"the click's second try did not pass: {rows[-1]['errors']}"
    if rows[-1].get("retries") != 1:
        return "a click played again was not counted (only warned of: " + "; ".join(rows[-1]["warnings"]) + ")"
    # a click whose expect reads the step's log (which the replay's check has not) is played once, not three times
    game = LoggingGame(folder / "log", [dict(STATE, frame=103, settings_menu=True)], pictures=picture(120),
                       lines=["[    1.000] live: fps_counter = true"])
    game.controls = ["fps_counter"]
    ok, logged = steps(cv, game, {"steps": [{"click": "fps_counter", "press": "0f:wait:4f",
                                             "expect": ["settings_menu", "found(log, 'fps_counter = true')"]}]},
                       folder / "log")
    if not ok or logged[-1].get("retries"):
        return (f"a click whose expect reads the log was played again {logged[-1].get('retries')} times"
                f" ({logged[-1]['errors'] or 'passed'})")
    if not hasattr(cv, "tally") or "1 click retry" not in cv.tally(rows):
        return "the run's line does not count the click played again"
    return None


def stubborn_game(cv, folder):
    """a game standing in for one that does not close when asked (a process that ignores SIGTERM and has no
    window to get WM_CLOSE): Game.close as cvtest has it"""
    game = cv.Game.__new__(cv.Game)
    game.folder = folder
    folder.mkdir(parents=True, exist_ok=True)
    game.hwnd = None
    game.proc = subprocess.Popen([sys.executable, "-c", "import signal, time; signal.signal(signal.SIGTERM, "
                                  "signal.SIG_IGN); print('ready', flush=True); time.sleep(120)"],
                                 stdout=subprocess.PIPE, text=True)
    game.proc.stdout.readline()  # SIGTERM ignored from here
    return game


def case_kill(cv, folder):
    rows = []
    cv.end_game(stubborn_game(cv, folder / "k1"), rows, True) if "clean_exit" in cv.end_game.__code__.co_varnames \
        else cv.end_game(stubborn_game(cv, folder / "k1"), rows)
    if all(r["ok"] for r in rows):
        return "a game killed for not closing left a test about closing passed" + ("" if rows else " (no end row)")
    rows = []
    cv.end_game(stubborn_game(cv, folder / "k2"), rows, False)
    if not rows or not rows[-1]["ok"] or not any("killed" in w for w in rows[-1]["warnings"]):
        return "a game killed for not closing is not reported as a warning in another test"
    return None


def case_ask_shot(cv, folder):
    """Two questions can read one captured PNG even after another frame is presented."""
    from unittest.mock import patch
    import judge

    game = FakeGame(folder, [STATE], pictures=lambda n: picture(n * 25))
    question = {"question": "read this", "choices": {"read": "readable"}}
    answer = ({"answer": "read", "why": "stand-in"}, {})
    with patch.object(judge, "codex_exec", return_value=answer) as ask:
        ok, rows = steps(cv, game, {"steps": [
            {"press": "0f:wait:1f", "shot": "wide", "ask": question},
            {"press": "0f:wait:1f", "shot": "narrow", "ask": dict(question, shot="wide", reference="narrow", warn_on=["read"])},
            {"press": "0f:wait:1f", "ask": dict(question, shot="missing"), "expect": ["screen.ask is not None"]},
        ]}, folder)
    paths = [call.args[0] for call in ask.call_args_list]
    wide = folder / "shots" / "001_wide.png"
    narrow = folder / "shots" / "002_narrow.png"
    if paths != [[wide], [wide, narrow]] or wide.read_bytes() == narrow.read_bytes():
        return f"questions used {paths} for two different frames"
    if not any("secondary picture check: read" in w for w in rows[1]["warnings"]):
        return "a flagged secondary answer was missing from the report"
    if ok or not rows[0]["ok"] or not rows[1]["ok"] or rows[2]["ok"]:
        return "a missing named screenshot must fail its scored question"
    outage = folder / "outage"
    with patch.object(judge, "codex_exec", side_effect=RuntimeError("judge offline")):
        ok, rows = steps(cv, FakeGame(outage, [STATE], picture(70)), {"steps": [{
            "press": "0f:wait:1f", "ask": question,
            "expect": ["screen.ask is not None", "screen.ask is None or screen.ask.answer == 'read'"],
        }]}, outage)
    if ok or len(rows[0]["errors"]) != 1 or "ask: judge offline" not in rows[0]["warnings"]:
        return "an unavailable judge must fail separately from a wrong answer"
    return None


def case_find(cv, folder):
    """a step's "find": the bounds of a colour in a box, as fractions of the window; none of it, None"""
    w, h = 64, 36
    px = bytearray()
    for y in range(h):
        for x in range(w):
            px += bytes((40, 40, 200, 255)) if 8 <= x < 24 and 9 <= y < 27 else bytes((90, 90, 90, 255))
    game = FakeGame(folder, [dict(STATE, frame=110)], pictures=(w, h, bytes(px)))
    red = {"min": [150, 0, 0], "max": [255, 80, 80]}
    ok, rows = steps(cv, game, {"steps": [{"press": "0f:wait:10f", "find": {
        "red": dict(red, box=[0, 0, 0.5, 1]), "none": dict(red, box=[0.5, 0, 1, 1]),
        "lead": {"box": [0, 0, 1, 1], "lead": ["r", 150]}, "nolead": {"box": [0, 0, 1, 1], "lead": ["r", 161]}},
        "expect": [
        "screen.find.red.x == [0.125, 0.375] and screen.find.red.y == [0.25, 0.75]",
        "screen.find.red.cx == 0.25 and screen.find.red.n == 288", "screen.find.none is None",
        "screen.find.lead.n == 288 and screen.find.nolead is None"]}]}, folder)
    if not ok:
        return "find measured otherwise: " + str(rows[-1].get("screen", {}).get("find")) + " " + str(rows[-1]["errors"])
    return None


def bar_picture(shift=0, bars=True, plain=False):
    """a scene of 128x72: a light block (the registration's edges) and three dark bars 2 pixels wide in rows 20 to
    49, all moved right by shift; plain: one grey, nothing to register by"""
    w, h = 128, 72
    px = bytearray()
    for y in range(h):
        for x in range(w):
            v = 100
            if not plain and 10 + shift <= x < 30 + shift and 8 <= y < 60:
                v = 200 if (x - shift) % 7 else 160
            if bars and not plain and 20 <= y < 50 and (x - shift) in (60, 61, 70, 71, 80, 81):
                v = 60
            px += bytes((v, v, v, 255))
    return w, h, bytes(px)


def case_bars(cv, folder):
    """a step's "bars": shots registered against a reference (one moved 2 pixels is found there, one with nothing to
    register by is not), and the bars' contrast over the sky between them: strong with the bars, 1 without; the
    bars found in a reference whose scene moved 4 pixels with "anchor" (the light block's edges), not without"""
    pics = {1: bar_picture(), 2: bar_picture(2), 3: bar_picture(0, False), 4: bar_picture(plain=True),
            5: bar_picture(4)}
    game = FakeGame(folder, lambda n: dict(STATE, frame=100 + n), pictures=lambda n: pics.get(n, pics[1]))
    spec = {"ref": "a", "register": [0.0, 0.05, 0.4, 0.9], "search": 0.04, "band": [0.28, 0.69],
            "at": [60 / 128, 70 / 128, 80 / 128], "half": 1 / 128, "seek": 1 / 128,
            "sky": [[64 / 128, 66 / 128], [74 / 128, 76 / 128]]}
    ok, rows = steps(cv, game, {"steps": [
        {"press": "0f:wait:1f", "shot": "a"}, {"press": "0f:wait:1f", "shot": "b"},
        {"press": "0f:wait:1f", "shot": "c"}, {"press": "0f:wait:1f", "shot": "d"},
        {"press": "0f:wait:1f", "shot": "e", "bars": {"moved": dict(spec, ref="e", shots=["e"],
                                                                    anchor={"at": [9 / 128, 29 / 128], "search": 6 / 128}),
                                                      "unmoved": dict(spec, ref="e", shots=["e"])},
         "expect": ["screen.bars.moved.anchor == 4 and screen.bars.moved.low > 10 and screen.bars.unmoved.low < 2"]},
        {"press": "0f:wait:1f", "bars": {
            "both": dict(spec, shots=["a", "b"]), "none": dict(spec, shots=["c"]), "lost": dict(spec, shots=["d"]),
            "noref": dict(spec, ref="x", shots=["a"])},
         "expect": [
             "screen.bars.both.registered == 2 and screen.bars.both.frame[1].dx == 2 and screen.bars.both.low > 10",
             "all(abs(o) <= 1 for o in screen.bars.both.offsets)",
             "screen.bars.none.registered == 1 and screen.bars.none.low == 1",
             "screen.bars.lost.registered == 0 and screen.bars.lost.low is None", "screen.bars.noref is None"]}]},
        folder)
    if not ok:
        return "bars measured otherwise: " + str(rows[-1].get("screen", {}).get("bars")) + " " + str(rows[-1]["errors"])
    return None


def status_picture(last="good", w=320, h=180):
    """a status page's right edge, 320x180: rows of bars 12 pixels apart (dark at a row's top, light at its bottom)
    over a grey backdrop. last: "good" (the last column as the rest), "stepped" (it alone a row lower), "short"
    (the bars end 6 columns before the edge, the backdrop's grey there), "black" (the last column black)"""
    px = bytearray()
    for y in range(h):
        for x in range(w):
            yy = y - 1 if last == "stepped" and x == w - 1 else y
            v = 40 + 12 * (yy % 12) if 20 <= yy < 150 else 90
            if last == "short" and x >= w - 6:
                v = 90 + (x + y) % 3
            if last == "black" and x == w - 1:
                v = 0
            px += bytes((v, v, v, 255))
    return w, h, bytes(px)


def case_column(cv, folder):
    """a step's "column": the last physical column in step with the rows a column inside it ends (each transition at
    the same row), stepped a row down (none matched, shift 1), the bars short of it (flat: contrast low) or black
    (contrast 0)"""
    pics = {1: status_picture(), 2: status_picture("stepped"), 3: status_picture("short"), 4: status_picture("black")}
    spec = {"band": [0.08, 0.86], "inner": 16}
    game = FakeGame(folder, lambda n: dict(STATE, frame=100 + n), pictures=lambda n: pics.get(n, pics[1]))
    good = "screen.column.c.edges >= 8 and screen.column.c.matched == screen.column.c.edges and screen.column.c.shift == 0"
    ok, rows = steps(cv, game, {"steps": [
        {"press": "0f:wait:1f", "column": {"c": spec}, "expect": [
            good, "screen.column.c.x == 319 and screen.column.c.inner == 311 and screen.column.c.contrast > 0.95"], "stop_on_fail": False},
        {"press": "0f:wait:1f", "column": {"c": spec}, "expect": [
            "screen.column.c.matched == 0 and screen.column.c.shift == 1 and screen.column.c.own >= 8"],
         "stop_on_fail": False},
        {"press": "0f:wait:1f", "column": {"c": spec}, "expect": [
            "screen.column.c.edges >= 8 and screen.column.c.own == 0 and screen.column.c.contrast < 0.3"],
         "stop_on_fail": False},
        {"press": "0f:wait:1f", "column": {"c": spec}, "expect": [
            "screen.column.c.matched == 0 and screen.column.c.contrast == 0 and screen.column.c.shift is None"],
         "stop_on_fail": False}]}, folder)
    if not ok:
        return "column measured otherwise: " + "; ".join(f"{r.get('screen', {}).get('column')} {r['errors']}"
                                                         for r in rows if not r["ok"])
    return None


def case_samples(cv, folder):
    """a step's "samples": five frames, each measured and kept by its index with its frame, the step's own value
    their median, a sample moved 2 pixels registered by that; a frame not presented anew (the same frame number) or
    a capture missing fails the step"""
    levels = {1: 50, 2: 60, 3: 70, 4: 200, 5: 80}
    pics = lambda n: bar_picture(2) if n == 3 else picture(levels.get(n, 50), 128, 72) if n != 3 else None
    game = FakeGame(folder / "a", lambda n: dict(STATE, frame=100 + 2 * n),
                    pictures=lambda n: bar_picture(2 if n == 3 else 0) if n in (1, 3) else picture(levels[n], 128, 72))
    ok, rows = steps(cv, game, {"steps": [{"press": "0f:wait:1f", "shot": "s", "luma": {"all": [0, 0, 1, 1]},
                                           "samples": {"n": 5, "every": 2, "register": [0.0, 0.05, 0.4, 0.9],
                                                       "search": 0.04}, "expect": [
        "screen.samples.n == 5 and [f.i for f in screen.samples.frames] == [0, 1, 2, 3, 4]",
        "[f.frame for f in screen.samples.frames] == [102, 104, 106, 108, 110]",
        "len(screen.samples.luma.all) == 5 and screen.luma.all == median(screen.samples.luma.all)",
        "screen.samples.frames[2].dx == 2 and screen.samples.frames[0].dx == 0",
        "screen.samples.boxes.all == [0, 0, 128, 72]"]}]}, folder / "a")
    if not ok:
        return "samples measured otherwise: " + str(rows[-1].get("screen", {}).get("samples")) + " " + str(rows[-1]["errors"])
    game = FakeGame(folder / "b", lambda n: dict(STATE, frame=100 + (n if n < 3 else 3)), pictures=picture(80, 128, 72))
    ok, rows = steps(cv, game, {"steps": [{"press": "0f:wait:1f", "shot": "s", "luma": {"all": [0, 0, 1, 1]},
                                           "samples": {"n": 4, "every": 1}, "expect": ["screen.luma.all > 0"]}]},
                     folder / "b")
    if ok:
        return "samples of one frame again (no new frame presented) passed"
    game = FakeGame(folder / "c", lambda n: dict(STATE, frame=100 + n),
                    pictures=lambda n: None if n == 2 else picture(80, 128, 72))
    ok, rows = steps(cv, game, {"steps": [{"press": "0f:wait:1f", "shot": "s", "luma": {"all": [0, 0, 1, 1]},
                                           "samples": {"n": 3, "every": 1}, "expect": ["screen.luma.all > 0"]}]},
                     folder / "c")
    if ok:
        return "samples with a capture missing passed"
    game = FakeGame(folder / "d", lambda n: dict(STATE, frame=100 + n), pictures=picture(80, 128, 72))
    played = []
    plain = game.play
    game.play = lambda entries: (played.append(entries), plain(entries))[1]
    ok, rows = steps(cv, game, {"steps": [{"press": "0f:wait:1f", "shot": "s", "luma": {"all": [0, 0, 1, 1]},
                                           "samples": {"n": 3, "play": "0f:rs=0.25/0:2f,0f:wait:4f"},
                                           "expect": ["screen.samples.n == 3"]}]}, folder / "d")
    if not ok or played[1:] != ["0f:rs=0.25/0:2f,0f:wait:4f"] * 2:
        return f"samples with \"play\" did not play it between the frames: {played} {rows[-1]['errors']}"
    return None


def case_until(cv, folder):
    """an until that never holds fails its step (and stops the run); one on the settings, an earlier shot or the
    release holds as the same expect would"""
    game = FakeGame(folder / "t", lambda n: dict(STATE, frame=100 + n), pictures=picture(120))
    ok, rows = steps(cv, game, {"steps": [{"until": "map == 99", "timeout": 0.2, "poll": "0f:wait:1f"},
                                          {"press": "0f:wait:1f", "expect": ["map == 5"]}]}, folder / "t")
    if ok or len(rows) != 1 or rows[0]["ok"] or not any("did not hold" in e for e in rows[0]["errors"]):
        return "an until that timed out did not fail its step and stop the run: " + str(
            [(r["label"], r["ok"], r["errors"]) for r in rows])
    game = FakeGame(folder / "s", lambda n: dict(STATE, frame=100 + n), pictures=picture(120))
    until = ("settings.texture_pack == True and settings.display_mode == 'windowed' and release == 'usa'"
             " and frame > shots['first'].state.frame and frame > prev.frame")
    ok, rows = steps(cv, game, {"steps": [{"press": "0f:wait:1f", "shot": "first"},
                                          {"until": until, "timeout": 0.5, "poll": "0f:wait:1f"}]}, folder / "s")
    if not ok:
        return ("an until on the settings, an earlier shot and the release did not hold where an expect would: "
                + str(rows[-1]["errors"]))
    # "stable": 2: a page passed through in one poll (the 2nd) is not taken; the 4th and 5th in a row are
    pages = {1: "a", 2: "b", 3: "a", 4: "b", 5: "b", 6: "b"}
    game = FakeGame(folder / "p", lambda n: dict(STATE, frame=100 + n, ui={"screen": pages.get(n, "b")}),
                    pictures=picture(120))
    ok, rows = steps(cv, game, {"steps": [{"until": "ui.screen == 'b'", "stable": 2, "timeout": 5,
                                           "poll": "0f:wait:1f"}]}, folder / "p")
    if not ok or rows[0]["state"]["frame"] != 105:
        return f"an until with \"stable\": 2 did not wait for two polls in a row: {rows[0].get('state', {}).get('frame')}"
    return None


def case_watchdog(cv, folder):
    """a scenario's "watchdog" ends an until waiting past it (before the until's own timeout) and fails it; a
    timed-out until says its "why" (where the game was instead)"""
    import time
    game = FakeGame(folder / "w", lambda n: dict(STATE, frame=100 + n, ui={"screen": "slots"}), pictures=picture(120))
    t0 = time.monotonic()
    ok, rows = steps(cv, game, {"watchdog": 0.3, "steps": [{"until": "map == 99", "timeout": 3, "poll": "0f:wait:1f"}]},
                     folder / "w")
    took = time.monotonic() - t0
    if ok or took > 2 or not any("watchdog" in e for e in rows[0]["errors"]):
        return f"an until past the scenario's watchdog (0.3 s) was not ended by it ({took:.1f} s): {rows[0]['errors']}"
    game = FakeGame(folder / "y", lambda n: dict(STATE, frame=100 + n, ui={"screen": "slots"}), pictures=picture(120))
    ok, rows = steps(cv, game, {"why": "ui.screen", "steps": [{"until": "ui.screen == 'confirm'", "timeout": 0.2,
                                                                "poll": "0f:wait:1f"}]}, folder / "y")
    if ok or not any("ui.screen: 'slots'" in e for e in rows[0]["errors"]):
        return f"a timed-out until did not say where the game was (why): {rows[0]['errors']}"
    return None


def case_exited(cv, folder):
    """a game that had already ended with a code other than 0 when the run closes it (a crash between its last step
    and the close, no dump): a test about closing fails, another's end row warns of the code"""
    for clean in (True, False):
        game = cv.Game.__new__(cv.Game)
        game.folder = folder / f"e{clean}"
        game.folder.mkdir(parents=True, exist_ok=True)
        game.hwnd = None
        game.proc = subprocess.Popen([sys.executable, "-c", "raise SystemExit(42)"])
        game.proc.wait()
        rows = []
        cv.end_game(game, rows, clean)
        said = [e for r in rows for e in r["errors"] + r["warnings"] if "42" in e]
        if clean and (all(r["ok"] for r in rows) or not said):
            return "a game that had ended with code 42 before the close left a test about closing passed"
        if not clean and not said:
            return "a game that had ended with code 42 before the close is not reported in another test's end row"
    return None


def case_discs_exit(cv, folder):
    """The no-disc prompt can be logged just as the game exits."""
    import discs
    from unittest.mock import Mock, patch

    path = folder / "logs" / "castlevania.log"
    prompt = "setup: no game in assets, asking for it"

    def exit_after_writing():
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(f"[0.002] {prompt}\n[0.002] message box: Put your copy in the assets folder.\n", encoding="utf-8")
        return 1

    proc = Mock(pid=123456)
    proc.poll.side_effect = exit_after_writing
    with (patch.object(discs.subprocess, "Popen", return_value=proc), patch.object(discs.lt, "end_family"),
          patch.object(discs.lt, "family_names", return_value={}),
          patch.object(discs.cvtest, "display", return_value=":0", create=True),
          patch.object(discs.cvtest, "windows", return_value=[]), patch.object(discs.time, "sleep")):
        _, _, held = discs.start(folder, {}, 30, lambda log, dialog: prompt in log and bool(discs.boxed(log)))
    return None if held else "the no-disc prompt written before process exit was missed"


class LateGame(FakeGame):
    """a game whose command comes back only after the until's time has run out (a stall), with the state it waits for"""

    def play(self, entries, limit=None):
        import time
        self.n += 1
        time.sleep(2.5)
        return dict(STATE, frame=100 + self.n, map=99), 2.5, None


def case_late(cv, folder):
    """an until whose state holds only in a poll that came back after its time (and the poll's own length) fails:
    the late true is not taken, on the first poll and on a later one"""
    game = LateGame(folder / "l", [STATE], pictures=picture(120))
    ok, rows = steps(cv, game, {"steps": [{"until": "map == 99", "timeout": 0.3, "poll": "0f:wait:1f"}]}, folder / "l")
    if ok:
        return "an until that held only in a poll that came back 2.2 s after its time passed (a late true)"
    # in time it holds: a poll that comes back within its own length is taken
    game = FakeGame(folder / "m", lambda n: dict(STATE, frame=100 + n, map=99 if n >= 2 else 5), pictures=picture(120))
    ok, rows = steps(cv, game, {"steps": [{"until": "map == 99", "timeout": 1, "poll": "0f:wait:1f"}]}, folder / "m")
    if not ok:
        return f"an until that held in time failed: {rows[0]['errors']}"
    return None


def case_areas(cv, folder):
    """suite.py's areas: every row of both platforms has one or more, all of the vocabulary, and every area a row;
    every file the repository tracks is in PATH_AREAS (an area, the release tier, a scenario or route, or none on
    purpose) with only areas of the vocabulary; the smoke set and the release tier are rows. The graphics cards are
    not listed (two made-up ones): no launcher runs"""
    spec = importlib.util.spec_from_file_location("suite_checked", HERE / "suite.py")
    suite = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(suite)
    suite._GPUS = (["Made-up GeForce RTX", "Made-up Radeon"], None)
    rows, problems = {}, []
    for platform in ("windows", "linux"):
        suite.PLATFORM, suite.LINUX = platform, platform == "linux"
        for t in suite.tests():
            rows[t["name"]] = t
            bad = [a for a in t["areas"] if a not in suite.AREAS]
            if not t["areas"] or bad:
                problems.append(f"{t['name']} ({platform}): areas {t['areas']}")
    unused = [a for a in suite.AREAS if not any(a in t["areas"] for t in rows.values())]
    if unused:
        problems.append(f"areas no row has: {', '.join(unused)}")
    for k, v in suite.PATH_AREAS.items():
        if isinstance(v, tuple) and any(a not in suite.AREAS for a in v):
            problems.append(f"PATH_AREAS[{k!r}]: {v}")
    listed = subprocess.run(["git", "-C", str(suite.REPO), "ls-files"], capture_output=True, text=True)
    tracked = listed.stdout.split()
    if listed.returncode != 0:  # a copy of the test tree, not a checkout: its files are checked where it is one
        print(f"           (not a git checkout, {suite.REPO}: the tracked files are not checked)")
    elif not tracked:
        problems.append("no tracked files listed (git)")
    unmapped = [f for f in tracked if suite.path_areas(f) is None]
    if unmapped:
        problems.append(f"files in no area: {', '.join(unmapped[:8])}" + (" ..." if len(unmapped) > 8 else ""))
    missing = [n for n in suite.SMOKE + suite.RELEASE_ROWS if n not in rows]
    if missing:
        problems.append(f"smoke or release rows that are none: {', '.join(missing)}")
    # a file of one area chooses its rows and the smoke set, a file nobody mapped the release tier
    said = []
    chosen = suite.select(list(rows.values()), files=["src/common/texpack.cpp"], say=said.append)
    if not {"runner", "texpack", "buttons-ps2"} <= {t["name"] for t in chosen} or "dullahan" in {t["name"] for t in chosen}:
        problems.append(f"texpack.cpp chose {[t['name'] for t in chosen][:12]}")
    chosen = suite.select(list(rows.values()), files=["src/common/new_thing.cpp"], say=said.append)
    if not set(suite.RELEASE_ROWS) & {t["name"] for t in chosen} or not any("in no area" in s for s in said):
        problems.append("a file nobody mapped did not choose the release tier, said so")
    return "; ".join(problems) or None


def case_check(cv, folder):
    """suite.py --check: ready with both platforms' release runs on the commits checked out (their release tier in
    them, what changed counted from the last release, the packages they tested), whatever the weekly runs; not ready
    when one lacks a release-tier test, ran on another commit or another package; a weekly run older than ten days or
    failed said loudly, never blocking"""
    import contextlib
    import io
    import time
    spec = importlib.util.spec_from_file_location("suite_checked2", HERE / "suite.py")
    suite = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(suite)
    out, pkgs = folder / "out", folder / "packages"
    out.mkdir(parents=True)
    pkgs.mkdir()
    for plat in ("windows", "linux"):
        (pkgs / suite.package_name(plat)).write_bytes(plat.encode())
    suite.OUT, suite.PACKAGES = out, pkgs
    at = {"port": "a" * 40, "port_changes": False, "sdk": "b" * 40, "sdk_changes": False}
    suite.commits = lambda: dict(at)
    suite.last_release = lambda: "c" * 40
    real_git = suite.git
    suite.git = lambda path, *args: "c" * 40 if args[:1] == ("rev-parse",) else real_git(path, *args)

    def receipt(plat, kind, **over):
        names = suite.release_names(plat)
        r = dict(at, tier=kind, base="c" * 40, tests=names, passed=True, package=suite.sha256(
            pkgs / suite.package_name(plat)), when=time.strftime("%Y-%m-%d %H:%M"), counts={"passed": len(names)},
                 results={n: "passed" for n in names})
        r.update(over)
        (out / f"suite-{plat}-{kind}.json").write_text(json.dumps(r), encoding="utf-8")

    def run():
        said = io.StringIO()
        with contextlib.redirect_stdout(said):
            code = suite.check()
        return code, said.getvalue()
    for plat in ("windows", "linux"):
        receipt(plat, "release")
    code, said = run()
    if code != 0 or "WARNING" not in said or "no weekly run" not in said:
        return f"both release runs passed, no weekly run: not ready, or the weekly run not said ({said!r})"
    old = time.strftime("%Y-%m-%d %H:%M", time.localtime(time.time() - 12 * 86400))
    receipt("windows", "weekly", when=old)
    receipt("linux", "weekly", passed=False, results={"lockon": "failed"})
    code, said = run()
    if code != 0 or "OLDER THAN" not in said or "IT DID NOT PASS" not in said:
        return f"an old and a failed weekly run blocked the release or were not said loudly: {said!r}"
    for over, what in ((dict(tests=["runner"]), "a release run without its tier's tests"),
                       (dict(port="d" * 40), "a release run on another commit"),
                       (dict(package="0" * 64), "a release run of another package"),
                       (dict(base="e" * 40), "a release run counting what changed from another commit"),
                       (dict(passed=False), "a release run that did not pass")):
        receipt("linux", "release", **over)
        code, said = run()
        if code == 0:
            return f"{what} was taken for ready: {said!r}"
    return None


def case_sound(cv, folder):
    """suite.py on Linux: a sound server's socket that comes a moment after the run starts is waited for; one that never
    comes (or the dummy driver asked for) is the run's sound problem, and its tests about sound fail for it, unplayed"""
    import os
    import threading
    import time
    from unittest.mock import patch
    for controls, expected in (({}, "1"), ({"CV_TEST_SOUND": "0"}, "1"), ({"CV_TEST_SOUND": "1"}, None),
                               ({"CV_TEST_SOUND": "1", "XBE_MUTE": "1"}, "1")):
        env = {}
        with patch.dict(os.environ, controls, clear=True):
            cv.test_audio(env)
            if env.get("XBE_MUTE") != expected or dict(os.environ) != controls:
                return f"test sound: {controls} gave child {env} and parent {dict(os.environ)}"
    spec = importlib.util.spec_from_file_location("suite_checked3", HERE / "suite.py")
    suite = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(suite)
    folder.mkdir(parents=True, exist_ok=True)
    late = folder / "PulseServer"
    threading.Timer(0.4, late.write_text, ("",)).start()
    if not suite.wait_sound(late, 3, poll=0.05):
        return "a socket that came 0.4 s in was not waited for"
    t0 = time.monotonic()
    if suite.wait_sound(folder / "never", 0.3, poll=0.05) or time.monotonic() - t0 > 2:
        return "a socket that never came was taken, or waited for past the time"
    saved = dict(os.environ)
    suite.LINUX, suite.SOUND_WAIT = True, 0.3
    try:
        os.environ.pop("SDL_AUDIODRIVER", None)
        os.environ["PULSE_SERVER"] = f"unix:{folder / 'never'}"
        why = suite.sound_problem()
        if not why or "did not come" not in why:
            return f"a sound server that never came was no problem: {why!r}"
        os.environ["PULSE_SERVER"] = f"unix:{late}"
        if suite.sound_problem() is not None:
            return "a sound server that is there was taken for a problem"
        os.environ["SDL_AUDIODRIVER"] = "dummy"
        if not suite.sound_problem():
            return "the dummy driver was taken for real sound"
    finally:
        os.environ.clear()
        os.environ.update(saved)
    rows = [{"name": "newgame", "areas": ("boot", "movies", "audio")}, {"name": "lockon", "areas": ("lockon",)}]
    got = suite.without_sound(rows, "no sound server")
    if set(got) != {"newgame"} or got["newgame"]["result"] != "failed" or "environment" not in got["newgame"]["why"]:
        return f"the tests about sound were not failed for the environment alone: {got}"
    return None


def case_rotation(cv, folder):
    """suite.py's language rotation: one of German, French, Spanish, Italian a week by the ISO week (weeks 47 to 50:
    Italian, German, French, Spanish), each in turn; the rows that play every week (ALWAYS_LANGUAGE) never rotated
    out; a focused run of an area plays the four languages only for a language-specific file"""
    import datetime
    spec = importlib.util.spec_from_file_location("suite_checked4", HERE / "suite.py")
    suite = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(suite)
    suite._GPUS = (["Made-up GeForce RTX"], None)
    suite.PLATFORM, suite.LINUX = "windows", False  # every language row (Linux plays some on Windows only)
    weeks = [suite.week_language(datetime.date.fromisocalendar(2026, w, 3)) for w in (47, 48, 49, 50)]
    if weeks != ["it", "de", "fr", "es"]:
        return f"weeks 47 to 50 play {weeks}, not Italian, German, French, Spanish"
    rows = suite.tests()
    by = {t["name"]: t for t in rows}
    for name in suite.ALWAYS_LANGUAGE:
        if name not in by or suite.language_of(by[name]) is not None:
            return f"{name}, a row that plays every week, is rotated (or is no row)"
    if suite.language_of(by["moai-on-eu-de"]) != "de" or suite.language_of(by["moai-on-eu"]) is not None:
        return "a German row is not German's week's, or European English is rotated"
    if suite.cell_of(by["subtitles"]) != "eu-es":
        return "subtitles (its scenario sets Spanish) is not of the Spanish cell"
    said = []
    plain = {t["name"] for t in suite.select(rows, files=["src/game/camera.cpp"], say=said.append)}
    every = {t["name"] for t in suite.select(rows, files=["src/common/translation.cpp"], say=said.append)}
    if "boom-fade-eu-de" in plain or "boom-fade" not in plain or "lockon-eu-es" not in plain:
        return "a camera change played German's boom-fade, or not USA's, or not the always-played Spanish lock-on"
    if not {"translation-eu-de", "translation-name-eu-it"} <= every:
        return "a translation.cpp change left out German or Italian"
    return None


def case_gpu_times(cv, folder):
    host = ("perf: 60.0 fps 16.67 ms/frame | host 5.0 (draw 4.0: compile 0.0 pso 0.0;"
            " present 1.0 [swap 0.0 wait 0.0]) other 11.67")
    gpu = ("perf: GPU per frame {} ms: 3D 2.00, motion and depth 0.10, {} 6.00, anti-aliasing 2.50, "
           "after it (UI, output) 0.40 | the ray tracing's parts: scene and guides 1.50 (the scene built 0.50, "
           "the guides 1.00), ambient occlusion 0.75, bounce lighting 3.25, reflections and water 0.45, light shafts 0.05")
    cpu = cv.perf_of([host, host])
    if not cpu or "gpu_ms" in cpu:
        return f"missing GPU timestamps should leave just host timings, got {cpu}"
    for field in ("ambient occlusion", "lighting and occlusion"):
        times = cv.perf_of([host, gpu.format("99.00", field), host, gpu.format("11.00", field),
                            host, gpu.format("13.00", field)])
        expected = dict(seconds=2, gpu_ms=12, gpu_motion_depth=0.1, gpu_lighting=6, gpu_aa=2.5, gpu_output=0.4,
                        gpu_3d=2, gpu_scene=0.5, gpu_guides=1, gpu_ao=0.75, gpu_bounce=3.25, gpu_reflections=0.45,
                        gpu_shafts=0.05)
        if any(times.get(k) != v for k, v in expected.items()):
            return f"unexpected timings with {field}: {times}"
    detail = gpu.format("11.00", field) + " | of those: AO filter 0.43, AA writeback 0.12"
    times = cv.perf_of([host, detail, host, detail])
    if times.get("gpu_ao_filter") != 0.43 or times.get("gpu_aa_writeback") != 0.12:
        return f"missing pass timings: {times}"


def case_cache_list(cv, folder):
    """a shader cache folder that cannot be listed (here a file where the folder should be) is not an empty cache:
    cache_files says None, a missing folder (a cold cache) and an empty one []"""
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "empty").mkdir()
    (folder / "file").write_text("not a folder")
    got = (cv.cache_files(folder / "missing"), cv.cache_files(folder / "empty"), cv.cache_files(folder / "file"))
    if got != ([], [], None):
        return f"missing, empty and unlistable caches listed as {got}, not [], [] and None"
    return None


def case_title_state(cv, folder):
    expects = ["armed_state is not None and armed_state.loading",
               "return_state is not None and not return_state.loading and return_state.frame > armed_state.frame",
               "when(timed, 'title: Back and Start held') - when(timed, 'pause: in front again') >= 0.9"]
    for name, armed, back, ok_wanted in (("good", True, 4.4, True), ("no-armed", False, 4.4, False),
                                         ("soon", True, 3.5, False)):
        game = LoggingGame(folder / name, [STATE], pictures=picture(120),
                           lines=["[    3.400] pause: in front again after 3.0 s",
                                  f"[{back:9.3f}] title: Back and Start held, returning to the title at frame 9"])
        if armed:
            (game.live / "title-armed.json").write_text(json.dumps(dict(STATE, frame=90, loading=True)))
        (game.live / "title-return.json").write_text(json.dumps(dict(STATE, frame=120, loading=False)))
        ok, rows = steps(cv, game, {"steps": [{"press": "0f:wait:10f", "expect": expects}]}, folder / name)
        if ok != ok_wanted:
            return f"{name}: the snapshots and timed log {'passed' if ok else 'failed'}: {rows[-1]['errors']}"
    return None


def case_words(cv, folder):
    import re
    words = (HERE.parents[1] / "src" / "common" / "words.h").read_text(encoding="utf-8")
    at = words.index('{{"Hold both for a second (')
    row = re.findall(r'"((?:[^"\\]|\\.)*)"', words[at:words.index("}},", at)])
    scenario = json.loads((HERE / "scenarios" / "menu-language.json").read_text(encoding="utf-8"))
    step = next((s for s in scenario["steps"] if s.get("shot") == "title-help"), None)
    if step is None:
        return "menu-language has no step reading Back + Start's description"
    pairs = json.loads(re.search(r"for p in \[(\{.*\})\[saved", step["expect"][-1]).group(1))
    codes = ["en", "pt-BR", "es", "it", "ru", "fr", "de"]
    if list(pairs) != codes or len(row) != 7:
        return f"languages {list(pairs)} against words.h's {len(row)} strings"
    for code, text in zip(codes, row):
        head, tail = pairs[code]
        if not (text.startswith(head) and text.endswith(tail) and text.count("{}") == 2):
            return f"{code}: menu-language expects {head!r}...{tail!r}, words.h has {text!r}"
    return None


CASES = [("capture", case_capture), ("state", case_state), ("sweep", case_sweep), ("last-shot", case_last_shot),
         ("retries", case_retries), ("kill", case_kill), ("exited", case_exited), ("discs-exit", case_discs_exit),
         ("find", case_find), ("ask-shot", case_ask_shot),
         ("bars", case_bars), ("column", case_column), ("samples", case_samples), ("until", case_until),
         ("late", case_late), ("watchdog", case_watchdog), ("areas", case_areas),
         ("check", case_check), ("sound", case_sound), ("rotation", case_rotation), ("gpu-times", case_gpu_times),
         ("cache-list", case_cache_list), ("title-state", case_title_state), ("words", case_words)]


def main():
    args = sys.argv[1:]
    path = Path(args[args.index("--cvtest") + 1]) if "--cvtest" in args else HERE / "cvtest.py"
    sys.path.insert(0, str(HERE))  # judge.py and the rest beside cvtest
    cv = load(path)
    gaps = 0
    with tempfile.TemporaryDirectory(prefix="runner-check-") as tmp:
        for name, case in CASES:
            try:
                why = case(cv, Path(tmp) / name)
            except Exception as e:  # an older runner may lack what a case reads
                why = f"{type(e).__name__}: {e}"
            gaps += why is not None
            print(f"{name:10s} {'GAP ' + why if why else 'ok'}", flush=True)
    print(f"runner checks: {len(CASES) - gaps} of {len(CASES)} ok ({path})")
    return 1 if gaps else 0


if __name__ == "__main__":
    sys.exit(main())
