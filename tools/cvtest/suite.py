r"""The regression suite: every feature of the port, each by the tests that cover it (tools/cvtest/SUITE.md lists
which), run in full before every release, on Windows and on Linux.

usage: python -I tools/cvtest/suite.py [--quick] [--only <test>[,<test>...]] [--from <test>] [--list]
                                       [--no-packages] [--alone] [--linux] [--build <folder>] [--packages <folder>]
                                       [--linux-build <WSL folder>] [--tier smoke|release|weekly]
                                       [--area <area>[,<area>...]] [--changed [<base>]] [--all-languages]
                                       [--slot <folder>] [--chunk-minutes <n>] [--no-rerun]
       python -I tools/cvtest/suite.py --check
       python -I tools/cvtest/suite.py --retry-failed <full run folder>

Runs here (Windows, or Linux and WSL) every test of the list below, one after another: the gameplay scenarios on
this platform's dev build (cvtest.py), then the release packages in out/release as a player installs them
(install.py with each disc, launcher_test.py, discs.py). The scenarios of a session (SESSIONS) play in one game, the
new game they come after once (cvtest.py --session), each still a test with its own result and report; --alone
plays each in a game of its own instead. --quick runs the shorter list marked so, --only some of them, --from the
list from one on; --no-packages leaves the packages out; --linux, run on Windows, then runs the Linux half in WSL.
A test that needs what this PC lacks (a disc, the HD texture pack, a package, the other platform, a folder of
suite.json's, a GeForce RTX) is skipped and said so, never passed. --build plays another build's game (a private
one: every cvtest run, the graphics cards' listing and the receipt take it), --packages installs the packages of
another folder than out/release; --linux-build is the Linux half's --build. The graphics cards are listed once: a
listing that failed fails the row gpu, none listed skips it.
--area plays the smoke set (SMOKE) and the tests of those areas (AREAS), --changed those of the files changed since
base (the last release by default) and in the working tree (PATH_AREAS), each of the core cells (USA, the European
release in English, the Brazilian Portuguese translation, ALWAYS_LANGUAGE) and German, French, Spanish and Italian
only for a language-specific file (LANGUAGE_PATHS) or with --all-languages; both say what they chose and why first.
The weekly run plays one of those four languages a week by the ISO week (ROTATION), all with --all-languages, plays
its failures again alone once (--no-rerun not) and starts its summary with a line for the morning. --slot <folder>
shares this PC's game slot: held for --chunk-minutes (30) of tests, given back between two, 30 s left to the others.
--tier plays a tier (TESTING.md, Tiers); --list lists what the others would play, each test's tier and areas.

The summary is out/test/suite-<time>/summary.md, with each test's own report. The release run (--tier release: the
release tier and what changed since the last release, --quick the same) that passed with nothing skipped writes
out/test/suite-<platform>-release.json: the commits it ran on (this repository's and the SDK's beside it, neither
with changes), the packages' SHA-256, the build, the base what changed was counted from, its tests and the time. The
weekly run (--tier weekly, or no option: every test) writes out/test/suite-<platform>-weekly.json whatever its
result. --check says whether both platforms' release runs are there for the commits checked out now, the packages in
out/release and the release tier as it is now, which a release needs, and each weekly run's age and result (loudly
when older than ten days or failed; a release does not wait for it). --retry-failed keeps a release or weekly run's
passing results and logs and reruns its failed or skipped tests. It needs the same clean checkouts, package, dev
binaries, configuration, and test list. Each attempt gets its own report folder.

This PC's own paths are in out/test/suite.json (out/ is not in the repository):
  {"discs": {"usa": "<the USA xiso>", "eu": "<the European disc image>", "other": "<another release's image>",
             "folder": "<the extracted USA disc>"},
   "wsl": {"distro": "Ubuntu", "repo": "/mnt/c/.../CastlevaniaCOD-PC",
           "env": {"CV_BUILD": "<the Linux build>", "VK_DRIVER_FILES": "<a Vulkan driver's manifest>"}},
   "movies": "<an HD movie pack's folder (movies.toml)>",
   "materials": "<an HD texture pack's textures folder with material maps (PlatinumMimic's v4)>",
   "vendor": "<AMD's FSR DLLs and a streamline folder, as the launcher downloads them>",
   "translation": "<a mods folder with a fan translation in it: Neguchads' PTBR-PS2 pack>"}
On Linux the discs' and folders' paths are the Windows ones, read through /mnt (or given apart as "linux_discs").
"""
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
SDK = REPO.parent / "XboxXBE-Recomp"
LINUX = sys.platform.startswith("linux")
PLATFORM = "linux" if LINUX else "windows"
PY = [sys.executable, "-I"]
OUT = REPO / "out" / "test"
CONFIG = OUT / "suite.json"


def config():
    try:
        return json.loads(CONFIG.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return {}


def linux_path(p):
    """a Windows path as WSL reads it (C:\a\b to /mnt/c/a/b)"""
    m = re.match(r"^([A-Za-z]):[\\/](.*)$", p)
    return f"/mnt/{m.group(1).lower()}/{m.group(2).replace(chr(92), '/')}" if m else p


def discs():
    """the copies of the game this PC has, by kind, as paths this platform reads; those missing left out"""
    c = config()
    given = c.get("linux_discs", {}) if LINUX else {}
    out = {}
    for k, v in c.get("discs", {}).items():
        p = Path(given.get(k) or (linux_path(v) if LINUX else v))
        if p.exists():
            out[k] = p
    return out


def folder(key):
    """one of suite.json's folders (movies, materials, vendor) as this platform reads it, or None"""
    v = config().get(key)
    if not v:
        return None
    p = Path(linux_path(v) if LINUX else v)
    return p if p.is_dir() else None


def folder_env(key, variable):
    """the environment a test of one of those folders plays with: the folder named in variable"""
    f = folder(key)
    return {variable: str(f)} if f else {}


def version():
    m = re.search(r"project\(castlevania VERSION ([\d.]+)", (REPO / "CMakeLists.txt").read_text(encoding="utf-8"))
    return m.group(1) if m else "0"


# --build <folder>: the dev build the scenarios play (cvtest --build), the graphics cards are listed from and the
# receipt records, instead of this platform's own (out/build/release on Windows, CV_BUILD on Linux); --packages
# <folder>: the release packages the package tests install, instead of out/release. Set by main() before anything
# reads them, so a private build's run never starts or reads the owner's
BUILD = None
PACKAGES = None


def package_name(platform=PLATFORM):
    return f"CastlevaniaCOD-PC-{version()}" + ("-linux.tar.xz" if platform == "linux" else ".zip")


def package():
    p = Path(PACKAGES or REPO / "out" / "release") / package_name()
    return p if p.exists() else None


def dev_build():
    if BUILD:
        return Path(BUILD)
    return Path(os.environ.get("CV_BUILD", REPO.parent / "build")) if LINUX else REPO / "out" / "build" / "release"


_GPUS = None


def gpus():
    """the graphics cards the launcher offers (--list-gpus) that the game can draw with, listed once a run: (names,
    None), or ([], why) when the listing itself failed (no launcher, a crash, a timeout), which is not zero cards"""
    global _GPUS
    if _GPUS is None:
        exe = dev_build() / ("CastlevaniaLauncher" + ("" if LINUX else ".exe"))
        try:
            r = subprocess.run([str(exe), "--list-gpus"], capture_output=True, text=True, timeout=60)
            _GPUS = ([l.split(" ", 1)[1] for l in r.stdout.splitlines()
                      if l.startswith("d3d12 ") and "(software)" not in l], None) if r.returncode == 0 else (
                [], f"{exe.name} --list-gpus ended with code {r.returncode}")
        except (OSError, subprocess.TimeoutExpired) as e:
            _GPUS = ([], f"{exe} --list-gpus: {type(e).__name__}: {e}")
    return _GPUS


def scenario(name, *args, test=None, quick=False, needs=(), before=None, env=None, platforms=("windows", "linux")):
    """a cvtest run of scenarios/<name>.json; its --set settings and --release also apart, for a session"""
    sets, release = {}, None
    for flag, value in zip(args, args[1:]):
        if flag == "--set":
            k, v = value.split("=", 1)
            try:
                sets[k] = json.loads(v)
            except ValueError:
                sets[k] = v
        elif flag == "--release":
            release = value
    path = str(HERE / "scenarios" / f"{name}.json")
    return {"name": test or name, "cmd": [str(HERE / "cvtest.py"), path, *args], "scenario": path, "set": sets,
            "release": release, "quick": quick, "needs": list(needs), "before": before, "env": env or {},
            "platforms": platforms}


# tests played one after another in one game (cvtest.py --session): the new game they come after once, then each from
# the courtyard where it starts Hector, each with its own report. Each in the order played: those that need the game
# as a new game leaves it first (the texture census of the first courtyard, the first save point's boxes), the
# settings menu, whose Reset to defaults leaves every setting the game's own, last. A session's tests share its
# settings read at the start (the texture pack, the window size of filters and qol); --alone plays every test alone.
# lockon and widescreen never share a game: the first-save route kills the Executioner lockon locks on to for good,
# and once lockon has let him out of his wall that route is stuck in his corridor
# A session's parts start the same (cvtest's START_ONLY: release, language, translation, pack) with the same scenario
# settings (the window's size) and one environment. hud-levelup goes first (Hector at his first level); moai-off before
# moai-on (the Moai's pickup is for good); widescreen, whose first-save route kills the Executioner, last but for menu,
# and never with lockon (once out of his wall the route is stuck in his corridor).
# Played alone, and why (SUITE.md, Sessions): ao (its regions are a new game's view of the courtyard: a session's warp
# back leaves Hector by the fountain, its water scrolling where ao looks for still ground); the fights a game has once
# (dullahan, hud-boss: the Dullahan's arena); bot and first-save (a fresh game's route and fight are what they test);
# playtime (the first-save route again, with the clock); the Evo Crystals (each picks up the save's first crystal
# for good, and a session cannot load the save again: the game has no way back to its title without restarting); sprint-ps2 and sprint-eu-ps2 (their lock-on by R1 at the
# Executioner, whom the sprint before it let out of his wall: in the European session it found him no more);
# mouse-camera-new (the log's line of the mouse turning the camera comes once a game, at the first mouse_camera on);
# speed-door, speed-door-eu (the SDK's line of a frame not shown at the speed-up comes once a game: on Linux speed-eu
# before it in the session had it); a whole-run scenario (cvtest's WHOLE_RUN: a save, timings, a
# shader cache, telemetry, a dump, the vendor's libraries, a live folder made late); xinput and texpack-drawn (an
# environment that changes the whole game's input or textures); the two motors (the muted one an environment of each);
# settings read at the start that differ from every other test (pause-bars' columns, levelup-text's 1920x1080,
# save-grille's 1280x720, keys-menu's keys, taa, surface, lock-twin, status-labels-ptbr, status-names-es, the 1024 pack)
LOCALES = (("de", 3), ("fr", 4), ("es", 5), ("it", 6))
SESSIONS = {
    "usa": ["newgame", "texpack", "texpack-live", "fps", "fps-uncapped", "stick", "widescreen", "route", "moai-off", "moai-on",
            "buttons-xbox", "buttons-live", "shadow", "warp", "rooms", "keyboard", "speed", "menu-fit", "menu-scroll", "menu"],
    "usa-2": ["hud-levelup", "buttons-ps2", "vpad", "vpad-ps2", "menu-pad", "sprint", "sprint-stays",
              "door-arrows", "mouse-camera", "boom-balcony", "boom-channel",
              "boom-temple-slope", "boom-warp-pad", "boom-clock", "boom-open", "boom-corner", "boom-fade", "volume"],
    "usa-lock": ["lockon-new", "mouse-lockon"],
    "wide": ["filters-pack", "qol", "wide-1610", "wide-ultra", "lockon"],
    "eu": ["newgame-eu", "texpack-eu", "hud-levelup-eu", "buttons-xbox-eu", "speed-eu", "wide-1610-eu", "moai-off-eu",
           "moai-on-eu", "sprint-eu", "sprint-stays-eu", "shadow-eu", "stick-eu", "vpad-eu",
           "vpad-ps2-eu", "door-arrows-eu", "mouse-camera-eu", "boom-clock-eu", "boom-open-eu", "boom-corner-eu",
           "boom-fade-eu", "rooms-eu",
           "widescreen-eu"],
    **{f"eu-{code}": [f"{name}-eu-{code}" for name in ("hud-levelup", "buttons-xbox", "speed", "wide-1610", "moai-off",
                                                       "moai-on", "boom-open", "boom-corner", "boom-fade", "widescreen")
                       if code == "es" or not name.startswith(("boom-open", "boom-corner"))] for code, _ in LOCALES},
    "wide-eu": ["qol-eu", "lockon-eu"],
    **{f"wide-eu-{code}": [f"qol-eu-{code}", f"lockon-eu-{code}"] for code, _ in LOCALES},
    "ptbr": ["hud-levelup-ptbr", "buttons-xbox-ptbr", "speed-ptbr", "wide-1610-ptbr", "moai-off-ptbr", "moai-on-ptbr",
             "boom-open-ptbr", "boom-corner-ptbr", "boom-fade-ptbr", "widescreen-ptbr"],
    # the sky of the Wyvern's scene seen from below, its field of view as the game's and then wider (fov, live)
    "sky-usa": ["sky-lid", "sky-lid-fov"], "sky-eu": ["sky-lid-eu", "sky-lid-eu-fov"],
    "wide-ptbr": ["qol-ptbr", "lockon-ptbr"],
    "pack-off": ["filters-nopack", "texpack-off", "texpack-live-on"],
    # DJBLOPA's save continued once (save-user19eu.json), then the HUD panel on 5.7's rampart and a steal's words in
    # 5.3, each warped to: neither changes what the other reads (a steal's gold is counted from before it)
    "save-usa": ["hud-panel", "steal-words-usa"], "save-ptbr": ["hud-panel-ptbr", "steal-words-ptbr"],
    "save-eu": ["hud-panel-eu", "steal-words-eu-en"], "save-eu-es": ["hud-panel-eu-es", "steal-words"],
    **{f"save-eu-{code}": [f"hud-panel-eu-{code}", f"steal-words-eu-{code}"] for code in ("de", "fr", "it")},
}


# --- areas: what each test is about, and which tests a change of a file calls for (--area, --changed) -------------
# the fixed vocabulary; every row has one or more (a scenario's by AREAS_BY_SCENARIO, a row with the Brazilian
# Portuguese translation also translation), every area at least one row (runner_check: areas)
AREAS = ("boot", "saves", "camera", "lockon", "widescreen", "hud", "map", "view", "texpack", "buttons", "movies",
         "subtitles", "audio", "text-pc", "language", "translation", "names-codes", "combat", "devils", "speed",
         "input-pad", "input-keys-mouse", "settings-menu", "settings-file", "render-aa-upscale", "render-rt",
         "shadows", "shader-cache", "adapters", "display", "launcher", "install-update", "discs", "runner",
         "presence")
AREAS_BY_SCENARIO = {
    # the return to the title's rows (title-*): saves only where saving or loading is what the test is about (the core
    # case's Load, a write held, the load page, the save point, the fixtures compared, a new game's save, the save
    # slots' words); elsewhere the Load after a return is the same Load as theirs and the row is input-pad's and boot's
    "newgame": ("boot", "movies", "audio"), "newgame-timed": ("boot", "movies", "audio"), "warp": ("boot",), "presence": ("presence", "settings-menu"),
    "rooms": ("boot", "view"),
    "bot": ("combat",), "route": ("boot", "combat"), "first-save": ("saves", "combat"),
    "keep-save": ("saves",), "load-save": ("saves",), "slot-layout": ("saves", "hud", "widescreen"),
    "trevor": ("names-codes", "combat"),
    "crazy": ("names-codes", "combat"), "moai": ("saves", "settings-file"), "buttons": ("buttons", "input-pad"),
    "buttons-live": ("buttons", "settings-menu"), "button-pictures": ("buttons", "texpack"), "pause-arrows": ("buttons", "texpack"),
    "filters": ("texpack", "view"), "widescreen": ("widescreen", "hud", "map", "text-pc"),
    "pause-bars": ("widescreen", "hud"), "devil-name": ("devils", "hud", "text-pc"),
    "sky-lid": ("camera", "view", "widescreen"), "qol": ("settings-menu", "input-pad", "widescreen"),
    "lockon": ("lockon", "hud", "camera"), "chain-punch": ("devils", "hud", "combat"),
    "big-bang": ("devils", "combat", "widescreen"),
    "chair-feathers": ("camera", "view"),
    "devil-chart": ("devils",), "devil-chart-defeat": ("devils",),
    "invincible-vase": ("devils", "combat"), "steal-words": ("devils", "hud", "text-pc"),
    "devil-skills": ("devils", "combat", "input-pad"),
    "minimap": ("map", "hud", "settings-menu", "settings-file"),
    "hud-panel": ("hud", "devils"), "evo-crystals": ("devils",), "evo-crystals-usa": ("devils",),
    "skeleton-exp": ("devils", "combat"),
    "health-limit": ("hud", "combat", "settings-menu"),
    "player-options": ("settings-menu", "combat", "devils", "hud"),
    "hud-levelup": ("hud", "combat"), "levelup-text": ("hud", "text-pc", "widescreen"),
    "hud-boss": ("hud", "combat", "widescreen"), "shadow": ("shadows",), "texpack": ("texpack",),
    "texpack-drawn": ("texpack",), "texpack-live": ("texpack", "settings-menu"),
    "texpack-live-on": ("texpack", "settings-menu"), "texpack-extras": ("texpack",),
    "texpack-names": ("texpack",), "texpack-names-live": ("texpack", "settings-menu"),
    "texpack-extras-nested": ("texpack",), "save-grille": ("texpack",), "shadercache-cold": ("shader-cache",),
    "shadercache-warm": ("shader-cache",), "cache-versions-usa": ("shader-cache",),
    "cache-versions-eu": ("shader-cache",), "cache-versions-usa-warm": ("shader-cache",),
    "stick": ("input-pad", "camera"), "vpad": ("input-pad",), "vpad-motors": ("input-pad",),
    "vpad-motors-right": ("input-pad",),
    "xinput": ("input-pad",), "lock-twin": ("input-pad", "lockon"), "menu": ("settings-menu", "settings-file"),
    "menu-pad": ("settings-menu", "input-pad"), "keys-menu": ("input-keys-mouse", "settings-menu"),
    "mouse-camera": ("input-keys-mouse", "camera"), "mouse-lockon": ("input-keys-mouse", "lockon", "camera"),
    "boom-open": ("camera",), "boom-corner": ("camera",), "boom-balcony": ("camera",), "boom-channel": ("camera",),
    "boom-temple-slope": ("camera",), "boom-warp-pad": ("camera",), "boom-clock": ("camera",),
    "boom-mouse-curve": ("camera", "input-keys-mouse"),
    "boom-sprint": ("camera",), "boom-cave-slope": ("camera",),
    "boom-ramp-framing": ("camera",), "boom-ramp-framing-eu": ("camera",),
    "boom-stair-edge": ("camera",), "boom-ramp-entry": ("camera",),
    "boom-save-stairs": ("camera",),
    "camera-framing": ("camera", "view"), "lock-tilt": ("camera", "lockon", "input-pad", "input-keys-mouse"),
    "boom-fade": ("camera",), "sprint": ("input-pad",), "sprint-stays": ("input-pad",),
    "sprint-keys": ("input-keys-mouse",), "speed": ("speed", "input-pad", "hud"),
    "frame-skip-key-order": ("settings-menu", "input-keys-mouse"), "frame-skip-r3-movie": ("movies",),
    "frame-skip-fg": ("render-aa-upscale",),
    "frame-skip-rt-menu": ("render-rt", "settings-menu"), "frame-skip-tap": ("settings-menu",),
    "frame-skip": ("speed", "settings-menu"), "frame-skip-door": ("speed",), "frame-skip-movie": ("speed", "movies"),
    "speed-keys": ("speed", "input-keys-mouse"), "speed-door": ("speed",), "door-arrows": ("view",),
    "picture-edges": ("widescreen", "shadows", "render-aa-upscale"),
    "pillar-wide": ("widescreen", "view"), "settings-migrate": ("settings-file",),
    "settings-current": ("settings-file",), "translation": ("translation", "audio", "movies"),
    "translation-nodub": ("translation", "audio", "movies"), "translation-eu": ("translation", "language"),
    "translation-name": ("translation", "text-pc"), "translation-map": ("translation", "map"),
    "status-labels-ptbr": ("translation", "text-pc", "hud"), "status-names-es": ("text-pc", "language"),
    "title-localized": ("boot", "input-pad", "saves", "language", "text-pc"),
    "title-pause-devil": ("boot", "input-pad", "devils"),
    "title-pause-devil-list": ("boot", "input-pad", "devils"),
    "title-pause-devil-abilities": ("boot", "input-pad", "devils"),
    "title-pause-confirm": ("boot", "input-pad"),
    "title-assets": ("boot", "input-pad", "movies", "widescreen", "texpack", "lockon"),
    "title-subtitles": ("boot", "input-pad", "subtitles", "movies", "language"),
    "title-evo": ("boot", "input-pad", "devils"),
    "title-shop": ("boot", "input-pad"),
    "title-hint": ("boot", "input-pad"),
    "title-jump": ("boot", "input-pad", "devils"),
    "title-attack": ("boot", "input-pad", "devils", "combat"),
    "title-running": ("boot", "input-pad", "devils"),
    "title-difficulty": ("boot", "input-pad", "names-codes"),
    "title-attract": ("boot", "input-pad", "movies"),
    "title-load-page": ("boot", "input-pad", "saves"),
    "title-game-over": ("boot", "input-pad"),
    "title-story": ("boot", "input-pad"),
    "title-idle": ("boot", "input-pad", "saves", "movies", "audio"),
    "title-write": ("boot", "input-pad", "saves"),
    "title-overwrite": ("boot", "input-pad", "saves"),
    "title-map": ("boot", "input-pad", "map"),
    "title-boss": ("boot", "input-pad", "combat"),
    "title-door": ("boot", "input-pad"),
    "title-statue": ("boot", "input-pad", "saves"),
    "title-speed": ("boot", "input-pad", "speed", "camera"),
    "title-pause-root": ("boot", "input-pad"),
    "title-pause-item": ("boot", "input-pad"),
    "title-pause-excluded": ("boot", "input-pad"),
    "title-pause-equip": ("boot", "input-pad"),
    "title-pause-skill": ("boot", "input-pad"),
    "title-pause-options": ("boot", "input-pad"),
    "title-focus-gap": ("boot", "input-pad"),
    "dullahan": ("combat",), "title-combo": ("input-pad", "boot", "saves", "settings-menu"), "title-combo-pause": ("input-pad", "boot", "movies"), "playtime": ("saves", "text-pc", "speed"),
    "menu-scroll": ("settings-menu",), "menu-fit": ("settings-menu",), "menu-drag": ("settings-menu",),
    "menu-language": ("settings-menu", "language"),
    "quit-pad": ("settings-menu", "input-pad"), "quit-keys": ("settings-menu", "input-keys-mouse"),
    "quit-title": ("boot", "input-pad", "language", "saves"), "quit-sound": ("boot", "input-pad"),
    "quit-languages": ("boot", "language", "settings-file"),
    "quit-pause": ("settings-menu", "input-pad", "language", "saves"),
    "totitle-pad": ("settings-menu", "input-pad", "boot", "saves"), "totitle-keys": ("settings-menu", "input-keys-mouse", "boot"),
    "totitle-movie": ("settings-menu", "input-pad", "boot", "movies"),
    "keys-rebind": ("input-keys-mouse", "settings-menu", "settings-file"), "keys-rebind-play": ("input-keys-mouse", "settings-menu"), "ao": ("shadows", "render-aa-upscale"),
    "keys-capture": ("input-keys-mouse", "settings-menu", "language"), "keys-capture-held": ("input-keys-mouse", "settings-menu"),
    "settings-file": ("settings-file", "settings-menu"), "settings-file-folder": ("settings-file",),
    "taa": ("render-aa-upscale",), "wide-1610": ("widescreen", "hud"), "wide-ultra": ("widescreen", "hud"), "movies-hd": ("movies",),
    "movie-volume": ("movies", "audio", "settings-file"),
    "movie-focus": ("movies", "audio", "subtitles", "input-pad"),
    "movie-brightness": ("movies",), "subtitles": ("subtitles", "movies"), "volume": ("audio", "settings-menu"),
    "surface": ("texpack",), "aa": ("render-aa-upscale",), "aa-dlss": ("render-aa-upscale",),
    "fg": ("render-aa-upscale",), "dlss-linux": ("render-aa-upscale",), "fsr-linux": ("render-aa-upscale",),
    "hud-upscale": ("render-aa-upscale", "hud"), "rt-memory": ("render-rt",), "door-arrows-rt": ("render-rt", "view"),
    "dlss-rr": ("render-rt", "render-aa-upscale", "settings-menu"),
    "hdr-linux": ("display",), "display": ("display",), "wayland": ("display",), "keyboard": ("input-keys-mouse",),
    "keys-remap": ("input-keys-mouse",), "fps": ("speed", "settings-menu"), "language": ("language", "text-pc"),
    "pctext": ("text-pc", "saves"), "pctext-eu": ("text-pc", "saves", "language"), "gpu": ("adapters",),
    "gpu-eu": ("adapters",), "player-switches": ("combat", "input-pad"), "player-evo": ("devils",),
    "player-motors": ("input-pad",), "observed-switches": ("runner",),
}
# rows that are no scenario: the runner's own checks, the packages' tests (and "gpu", the cards' listing failed)
PLUS_RUNS = ("plus-hector", "plus-crazy", "plus-trevor", "plus-hector-eu", "plus-crazy-eu", "plus-trevor-eu",
             "plus-credits", "plus-full-eu")
PLUS_AREAS = ("saves", "names-codes", "devils", "input-pad")
AREAS_BY_ROW = {
    **{name: PLUS_AREAS for name in PLUS_RUNS},
    "chart-specials": ("devils",), "chart-specials-eu": ("devils",),
    "title-loads": ("boot", "input-pad", "saves"), "title-endurance": ("boot", "input-pad"),
    "runner": ("runner",), "install-usa": ("install-update", "discs"), "install-eu": ("install-update", "discs"),
    "launcher-nav": ("launcher", "input-pad", "settings-file"),
    "recomplauncher": ("install-update", "discs", "settings-file", "saves"),
    "install-eu-folder": ("install-update", "discs"), "install-eu-de": ("install-update", "discs", "language"),
    "install-ptbr": ("install-update", "translation"), "launcher-ptbr": ("launcher", "translation"), "launcher-keep": ("launcher", "settings-file"),
    "install-dlss": ("install-update", "render-aa-upscale"), "update": ("install-update", "launcher"),
    "download": ("launcher", "install-update"), "download-core": ("launcher", "install-update"),
    "update-fail": ("install-update", "launcher"),
    "launcher": ("launcher", "install-update", "settings-file"), "discs": ("discs",), "gpu": ("adapters",),
}
# what the files of the repository are about: a changed file's areas (--changed), by its path's longest prefix in
# here. () is a file no test plays (documents, offline tools): nothing more than the smoke set. RELEASE_TIER: a file
# every part of the game hangs on (the recompilation's configuration, the build, the European release's addresses):
# the whole release tier. A path in none of these is said on the console and gets the release tier too; runner_check
# (areas) wants every tracked file in here
RELEASE_TIER = "release-tier"
RENDER = ("render-aa-upscale", "render-rt", "shadows", "shader-cache", "adapters", "widescreen", "hud", "texpack",
          "movies", "view", "display", "boot")
GAME_HOOKS = ("translation", "text-pc", "camera", "view", "input-pad", "saves", "devils", "names-codes", "combat",
              "speed")
PATH_AREAS = {
    "src/common/presence.cpp": ("presence",), "src/common/presence_rules.h": ("presence",),
    "tools/cvtest/presence_test.py": ("presence",),
    "src/common/bot.cpp": ("combat", "runner"), "src/common/game_info.cpp": ("language", "settings-file", "boot"),
    "src/common/icon.cpp": ("boot", "launcher"),
    "src/common/shader_warmup.cpp": ("boot", "shader-cache"),
    "src/common/keyboard.cpp": ("input-pad", "input-keys-mouse", "speed", "settings-menu", "runner"),
    "src/common/menu.cpp": ("settings-menu", "settings-file"), "src/common/movies.cpp": ("movies", "subtitles"),
    "src/common/movie_clock.h": ("movies", "audio", "subtitles", "input-pad"),
    "src/common/minimap.cpp": ("map", "hud"), "src/common/minimap_model.h": ("map", "hud"),
    "src/common/new_game_plus.h": PLUS_AREAS,
    "src/common/player_options.h": ("settings-menu", "combat", "devils", "hud", "saves"),
    "src/game/new_game_plus.cpp": PLUS_AREAS, "src/game_eu/new_game_plus.cpp": PLUS_AREAS,
    "src/common/native_quit.h": ("boot", "input-pad", "settings-menu", "language", "saves"),
    "src/common/quit_art.h": ("boot", "settings-menu", "language", "texpack"),
    "src/common/picture.h": ("boot", "settings-menu", "widescreen", "hud", "map"),
    "src/launcher/gamepad_win.cpp": ("launcher", "input-pad"),
    "src/common/pc_text.cpp": ("text-pc", "translation"), "src/common/setup.cpp": ("boot", "install-update"),
    "src/common/telemetry.cpp": ("runner",), "src/common/texpack.cpp": ("texpack", "buttons"),
    "src/common/translation.cpp": ("translation", "map"),
    "src/common/translation_packs.h": ("translation", "launcher"),
    "src/common/widescreen.cpp": ("widescreen", "hud", "map", "lockon"), "src/common/crest.h": ("launcher", "boot"),
    "src/common/guest_read.h": ("translation", "runner"),
    "src/game/devil_chart.cpp": ("devils",), "src/game_eu/devil_chart.cpp": ("devils",),
    "src/game/chair.cpp": ("view",), "src/game_eu/chair.cpp": ("view",),
    "src/common/keys.h": ("input-keys-mouse", "launcher", "settings-menu"),
    "src/common/marks.h": ("settings-menu", "launcher", "runner"), "src/common/ps2_buttons.h": ("buttons",), "src/common/ps2_cells.h": ("buttons",),
    "src/common/read_patch.h": ("translation", "map"), "src/common/release.h": RELEASE_TIER,
    "src/common/settings_version.h": ("settings-file",),
    "src/common/words.h": ("launcher", "settings-menu", "language"),
    "src/game/camera.cpp": ("camera", "lockon"), "src/game/enemies.cpp": ("combat", "lockon", "runner"),
    "src/game/hooks.cpp": GAME_HOOKS, "src/game/view.cpp": ("view", "camera"), "src/game/warp.cpp": ("runner", "boot"),
    "src/game_eu/camera.cpp": ("camera", "lockon"), "src/game_eu/enemies.cpp": ("combat", "lockon", "runner"),
    "src/game_eu/hooks.cpp": GAME_HOOKS, "src/game_eu/view.cpp": ("view", "camera"),
    "src/game_eu/warp.cpp": ("runner", "boot"), "src/launcher/": ("launcher", "install-update", "settings-file"),
    "sdk-patches/": RENDER, "config/": RELEASE_TIER, "CMakeLists.txt": RELEASE_TIER, "CMakePresets.json": RELEASE_TIER,
    "build.bat": RELEASE_TIER, "release.bat": ("install-update", "launcher", "discs"),
    "tools/release/": ("install-update",), "tools/linux/": ("install-update", "render-aa-upscale"),
    "tools/xbe_icon.cpp": ("boot", "launcher"), "tools/extract_iso.ps1": ("discs", "install-update"),
    "tools/cvtest/cvtest.py": ("runner",), "tools/cvtest/suite.py": ("runner",), "tools/cvtest/judge.py": ("runner",),
    "tools/cvtest/audio_rules.cpp": ("audio", "movies"),
    "tools/cvtest/new_game_plus.py": PLUS_AREAS, "tools/cvtest/feature_rules.cpp": PLUS_AREAS + ("map",),
    "tools/cvtest/title_loads.py": ("boot", "input-pad", "saves"),
    "tools/cvtest/devil_chart_cases.py": ("devils",),
    "tools/cvtest/menu_key_order.py": ("speed", "settings-menu", "input-keys-mouse"),
    "tools/cvtest/frame_cadence.cpp": ("speed",), "tools/cvtest/frame_cadence.py": ("speed",),
    "tools/cvtest/return_memory.py": ("boot", "input-pad", "saves"),
    "tools/cvtest/runner_check.py": ("runner",), "tools/cvtest/install.py": ("install-update", "discs"),
    "recomplauncher.json": ("install-update", "discs", "settings-file", "saves"),
    "tools/cvtest/recomplauncher_test.py": ("install-update", "discs", "settings-file", "saves"),
    "tools/cvtest/launcher_test.py": ("launcher",), "tools/cvtest/launcher_play.py": ("launcher", "translation"),
    "tools/cvtest/launcher_keep.py": ("launcher", "settings-file"),
    "tools/cvtest/update_test.py": ("install-update",), "tools/cvtest/discs.py": ("discs",),
    "tools/cvtest/download_test.py": ("launcher", "install-update"),
    "tools/cvtest/download_server.py": ("launcher", "install-update"),
    "tools/cvtest/update_fail_test.py": ("install-update", "launcher"),
    "tools/cvtest/probe": ("texpack",), "tools/cvtest/bakeoff.py": (),
    # a scenario or a route: the rows that play it (scenario_rows), not an area
    "tools/cvtest/scenarios/": "scenario", "tools/cvtest/routes/": "route",
    "tools/cvtest/SUITE.md": (), "tools/cvtest/TESTING.md": (), "README.md": (), "docs/": (), "LICENSE": (),
    ".gitignore": (), ".gitattributes": (), "tools/texpack/": (), "tools/movies/": (), "tools/scripts/": (),
    "tools/release_map.py": (), "tools/run_test.ps1": (), "tools/shot_full.ps1": (),
}
# the SDK beside this repository (XboxXBE-Recomp): every render area and the boot
SDK_AREAS = RENDER
# --- tiers: smoke (in every focused run), release (before every release, both platforms), weekly (everything) -------
# the smoke set: the runner's checks and both releases' new games, played by every focused run (--area, --changed)
SMOKE = ("runner", "newgame", "newgame-eu")
# the release tier, besides the smoke set: per release a shared game that boots, plays and touches each headline
# feature once (SESSIONS usa and eu), a save made by one release loaded in the other, the Brazilian Portuguese
# translation playing; the fixes of the last releases that bit twice (the lock-on marker, the pause menu's last column,
# the Spanish status names, the European release's Dullahan callback) and the localized cells where one language broke
# alone (Spanish: the lock-on marker's HUD sheet, the subtitles); Back + Start's return to the title once (title-combo,
# its core case); the packages as a player installs them. Everything else is weekly (TESTING.md, Tiers)
RELEASE_ROWS = (
    "texpack", "fps", "stick", "widescreen", "shadow", "warp", "rooms", "speed", "menu",  # SESSIONS usa
    "widescreen-eu", "rooms-eu",  # SESSIONS eu
    "wide-1610", "wide-ultra", "lockon",  # SESSIONS wide, without the Executioner's widescreen
    "save-usa", "load-save-eu", "slot-layout", "translation", "lockon-ptbr", "lockon-eu-es", "pause-bars", "status-names-es",
    "camera-framing", "lock-tilt", "lockon-new", "subtitles", "dullahan-eu",
    "minimap", "minimap-eu", "plus-hector", "plus-crazy-eu", "plus-trevor",
    "invincible-vase", "devil-skills-eu",  # #49: feedback bandwidth and the cursor after a passive ability
    "title-combo",  # 1.15: Back + Start back to the title in the same game, then Continue and Load (the core case)
    "quit-pad",  # issue 39: the menu's Quit game by controller, the game ended by itself with code 0 (about a minute)
    "quit-title", "quit-pause-eu", "quit-sound",
    "launcher-nav",  # desktop navigation on the test build, including controller focus and save-on-change
    "download-core",  # 1.15.1 (issue 38): a download cut once continued, a 404 said, a close during a stall not waited
    "install-usa", "install-eu", "recomplauncher", "update", "launcher", "discs")


def tier_of(test):
    return "smoke" if test["name"] in SMOKE else "release" if test["name"] in RELEASE_ROWS else "weekly"


def scenario_chain(path):
    """a scenario's file and those it comes after ("after"), itself first: [(stem, its JSON)]"""
    out, pending, seen = [], [Path(path)], set()
    while pending:
        p = pending.pop()
        if p in seen or not p.is_file():
            continue
        seen.add(p)
        raw = json.loads(p.read_text(encoding="utf-8"))
        out.append((p.stem, raw))
        pending.extend(p.parent / step["include"] for step in raw.get("steps", []) if "include" in step)
        if raw.get("after"):
            pending.append(p.parent / raw["after"])
    return out


def rows_of_file(kind, stem, chosen):
    """the rows a changed scenario or route plays: a scenario's own rows, else (a scenario no row plays itself, as
    title-new) those that come after it; a route's, the rows whose scenario (or one it comes after) walks it"""
    rows = []
    for t in chosen:
        if not t.get("scenario"):
            continue
        chain = scenario_chain(t["scenario"])
        if kind == "scenario" and chain and chain[0][0] == stem:
            rows.append(t)
        elif kind == "route" and any(s.get("route") == stem for _, raw in chain for s in raw.get("steps", [])):
            rows.append(t)
    if kind == "scenario" and not rows:
        rows = [t for t in chosen if t.get("scenario") and stem in [s for s, _ in scenario_chain(t["scenario"])[1:]]]
    return rows


def last_release():
    """the commit of the last release: its tag (v<version>), else the commit that set the version CMakeLists.txt has"""
    tag = f"v{version()}"
    if git(REPO, "rev-parse", "-q", "--verify", f"refs/tags/{tag}"):
        return tag
    return git(REPO, "log", "-1", "--format=%H", f"-SVERSION {version()}", "--", "CMakeLists.txt") or "HEAD"


def changed_files(base):
    """the repository's files changed since base (base...HEAD), staged, changed in the working tree or new; and whether
    the SDK beside it changed (a commit after base's time, or a change not committed)"""
    files = set()
    for args in (("diff", "--name-only", f"{base}...HEAD"), ("diff", "--name-only", "HEAD"),
                 ("ls-files", "--others", "--exclude-standard")):
        files.update(l.strip() for l in git(REPO, *args).splitlines() if l.strip())
    when = git(REPO, "log", "-1", "--format=%cI", base)
    sdk = bool(git(SDK, "status", "--porcelain", "-uno")) or bool(when and git(SDK, "log", "-1", "--format=%H",
                                                                               f"--since={when}"))
    return sorted(files), sdk


def select(all_tests, areas=(), files=(), sdk=False, say=print, all_cells=False):
    """the rows a focused run plays: the smoke set, every row of the areas and of the files' areas of USA, European
    English and PT-BR and the rows that play every week (all four other languages too for a language-specific file,
    LANGUAGE_PATHS, or with all_cells: --all-languages), every row of the scenarios and routes changed; the release tier
    for a file that every part of the game hangs on or nobody mapped. Each reason said with say"""
    want, named, release = set(areas), set(), False
    languages = [f for f in files if f in LANGUAGE_PATHS]
    if languages and not all_cells:
        say(f"  {', '.join(languages)}: language-specific: German, French, Spanish and Italian too")
        all_cells = True
    for f in files:
        a = path_areas(f)
        if a is None:
            say(f"  {f}: in no area (PATH_AREAS): the release tier")
            release = True
        elif a == RELEASE_TIER:
            say(f"  {f}: every part of the game hangs on it: the release tier")
            release = True
        elif a in ("scenario", "route"):
            rows = rows_of_file(a, Path(f).stem, all_tests)
            say(f"  {f}: its {a}'s rows: {', '.join(t['name'] for t in rows) or 'none'}")
            named |= {t["name"] for t in rows}
        else:
            say(f"  {f}: {', '.join(a) or 'no test plays it'}")
            want |= set(a)
    if sdk:
        say(f"  the SDK ({SDK.name}) changed: {', '.join(SDK_AREAS)}")
        want |= set(SDK_AREAS)
    if areas:
        say(f"  areas asked for: {', '.join(areas)}")
    inside = [t for t in all_tests if want & set(t["areas"])]
    left = [t for t in inside if not all_cells and language_of(t) and t["name"] not in named]
    chosen = [t for t in all_tests if t["name"] in SMOKE or t["name"] in named or (t in inside and t not in left)
              or (release and t["tier"] != "weekly")]
    say(f"  {len(chosen)} tests: the smoke set ({', '.join(SMOKE)})" + (f", areas {', '.join(sorted(want))}" if want
                                                                      else "") + (", the release tier" if release else ""))
    if left:
        say(f"  left to the weekly run (other languages of the same areas; --all-languages plays them): {len(left)} tests, "
            + ", ".join(t["name"] for t in left))
    return chosen


def last_seconds():
    """each test's seconds in the newest of this platform's suite runs that has it (out/test/suite-*/summary.md):
    for an estimate, a test in a session without the new game it came after"""
    out = {}
    for summary in sorted(OUT.glob(f"suite-*-{PLATFORM}/summary.md"), reverse=True):
        for line in summary.read_text(encoding="utf-8", errors="replace").splitlines():
            cells = [c.strip() for c in line.split("|")]
            if len(cells) > 4 and cells[3].isdigit() and cells[1] not in out and cells[2] != "skipped":
                out[cells[1]] = int(cells[3])
    return out


# The Linux matrix: the European release's German, French, Spanish and Italian copies of a test play on Linux only
# where Linux can differ from Windows for that language: a language's own files read from the disc (the title's and the
# save messages' files, each language's movies and subtitles: a path or a file name the Linux file system takes
# otherwise). The others draw, play and judge by the same code with another language's pictures and words, which the
# USA release, the European one in English and the Brazilian Portuguese translation check on Linux in every feature:
# Windows-only, each scenario with the reason (a row's "linux"), SUITE.md's Linux matrix
LINUX_SAME = {
    "moai": "the Moai's pickup by the same code, its notice the language's picture",
    "buttons": "the button icons drawn by the same code, the sheet the language's picture",
    "pause-arrows": "the arrows' PS2 cells drawn by the same code, the sheet the language's picture",
    "widescreen": "the frame squeezed by the same code whatever the words",
    "pause-bars": "the pause menu's columns by the same code, the words the language's pictures",
    "devil-name": "the name's title bar by the same code",
    "qol": "the settings by the same code",
    "lockon": "the marker from the HUD's sheet by the same code, the sheet the language's picture",
    "steal-words": "the words placed by the same code",
    "hud-panel": "the HUD panel placed by the same code",
    "hud-levelup": "the level up's HUD by the same code",
    "levelup-text": "the words' box by the same code",
    "boom-open": "the camera's code, no words", "boom-corner": "the camera's code, no words",
    "boom-fade": "the camera's code, no words", "speed": "the speed-up by the same code, its icon the language's",
    "wide-1610": "the 16:10 frame by the same code", "hud-upscale": "the HUD over the upscaled 3D by the same code",
    "playtime": "the clock by the same code", "mouse-camera": "the camera's code, no words",
}
LOCALIZED = ("eu-de", "eu-fr", "eu-es", "eu-it")


def areas_of(test):
    """the row's areas: its scenario's (or its own, not a scenario), and translation with the Brazilian Portuguese pack"""
    stem = Path(test["scenario"]).stem if test.get("scenario") else None
    got = list(AREAS_BY_SCENARIO.get(stem, ()) if stem else AREAS_BY_ROW.get(test["name"], ()))
    if test["name"].startswith("frame-skip-") and "speed" not in got:
        got.append("speed")
    if (test.get("set", {}).get("translation") or "CV_MODS" in test.get("env", {})) and "translation" not in got:
        got.append("translation")
    return tuple(got)


# a row's cell: the release and language it plays (usa, eu-en, eu-de, eu-fr, eu-es, eu-it) or ptbr, the Brazilian
# Portuguese translation. USA, European English and PT-BR (CORE_CELLS) play in every run; German, French, Spanish and
# Italian (ROTATION) one a week in the weekly run, by the ISO week's number, all four with --all-languages, and in a
# focused run only when the change touches what is language-specific (LANGUAGE_PATHS) or with --all-languages
CORE_CELLS = ("usa", "eu-en", "ptbr")
LANGUAGES = {1: "en", 3: "de", 4: "fr", 5: "es", 6: "it"}
ROTATION = ("de", "fr", "es", "it")
LANGUAGE_NAMES = {"de": "German", "fr": "French", "es": "Spanish", "it": "Italian"}
# rows of one of those languages that play in every run all the same: that language broke alone before
ALWAYS_LANGUAGE = {
    "status-names-es": "issue 21: the Spanish status screen's Hieloo and Oscur",
    "steal-words": "issue 19: a steal's words in European Spanish (the long item name, the gold words)",
    "pctext-eu-es": "the Spanish gold words' space before Oro (global2ep.dar), Spanish only",
    "lockon-eu-es": "1.10.3, issues 5 and 15: the lock-on marker from the Spanish HUD sheet",
    "pause-bars-eu-es": "1.14.1: the pause menu's last column, first proven in Spanish",
    "subtitles": "issue 32: a movie's subtitles in Spanish",
}
# files whose change can break one language alone: a focused run plays all four languages for them
LANGUAGE_PATHS = ("src/common/translation.cpp", "src/common/pc_text.cpp", "src/common/widescreen.cpp",
                  "src/common/game_info.cpp", "src/common/words.h")


def cell_of(test):
    s = test.get("set", {})
    if s.get("translation"):
        return "ptbr"
    if test.get("release") == "eu" or (test.get("needs") and "eu" in test["needs"] and not test.get("scenario")):
        language = s.get("game_language")
        if language is None and test.get("scenario"):  # one set in the scenario itself (subtitles: Spanish)
            try:
                language = json.loads(Path(test["scenario"]).read_text(encoding="utf-8")).get("settings", {}).get(
                    "game_language")
            except (OSError, ValueError):
                pass
        return "eu-" + LANGUAGES.get(language or 1, str(language))
    return "ptbr" if "CV_MODS" in test.get("env", {}) else "usa"


def week_language(day=None):
    """the language this ISO week's weekly run plays in full (week n: ROTATION[n % 4])"""
    return ROTATION[(day or __import__("datetime").date.today()).isocalendar()[1] % len(ROTATION)]


def rotation_text(day=None):
    """this week's language and when each other one comes"""
    import datetime
    day = day or datetime.date.today()
    monday = day - datetime.timedelta(days=day.weekday())
    now = week_language(day)
    later = []
    for k in range(1, len(ROTATION)):
        d = monday + datetime.timedelta(weeks=k)
        later.append(f"{LANGUAGE_NAMES[week_language(d)]} in week {d.isocalendar()[1]} (from {d.isoformat()})")
    return f"this week (ISO week {day.isocalendar()[1]}) plays {LANGUAGE_NAMES[now]}; next " + ", ".join(later)


def language_of(test):
    """the rotated language a row plays (de, fr, es, it), None for USA, European English, PT-BR and the rows that play
    every week (ALWAYS_LANGUAGE)"""
    c = cell_of(test)
    return c[3:] if c[3:] in ROTATION and test["name"] not in ALWAYS_LANGUAGE else None


def path_areas(path):
    """a repository path's entry in PATH_AREAS (its longest prefix): a tuple of areas, RELEASE_TIER, "scenario",
    "route", or None when nobody mapped it"""
    best = max((k for k in PATH_AREAS if path == k or (k.endswith("/") and path.startswith(k))
                or (not k.endswith("/") and "." not in k.rsplit("/", 1)[-1] and path.startswith(k))),
               key=len, default=None)
    return PATH_AREAS[best] if best is not None else None


def empty_shader_cache():
    shutil.rmtree(OUT / "shader-cache" / "suite", ignore_errors=True)


CACHE_VERSIONS = ("cache-versions-usa", "cache-versions-eu", "cache-versions-usa-warm")


def empty_versions_cache():
    shutil.rmtree(OUT / "shader-cache" / "versions", ignore_errors=True)


def extract_eu_folder():
    """the European disc's files in out/test/eu-folder (default.xbe with its data, movie and sound), as build.bat
    extracts a disc image (tools/extract_iso.ps1), once"""
    eu = discs().get("eu")
    if eu and not (OUT / "eu-folder" / "default.xbe").is_file():
        subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                        str(REPO / "tools" / "extract_iso.ps1"), str(eu), str(OUT / "eu-folder")], check=True)


def tests():
    """the suite, in the order it runs: the dev build's scenarios, then the packages"""
    eu = ["--release", "eu"]
    t = [
        # the runner's own checks, no game: a step with nothing to check (no screenshot, no state, a sweep of no
        # rooms, its own shot left out of its expects) fails, retried clicks and a forced close are reported
        {"name": "runner", "cmd": [str(HERE / "runner_check.py")], "quick": True, "needs": []},
        scenario("newgame", quick=True),
        scenario("newgame", *eu, test="newgame-eu", quick=True),
        # the new game by the clock (fixed presses and waits, as newgame.json was through 1.15, newgame.json now going by
        # the game's pages): a slow start's timetable, the save prompt a timed press missed, a fresh save, per release
        scenario("newgame-timed"),
        scenario("newgame-timed", *eu, test="newgame-timed-eu"),
        scenario("warp"),
        # the status on Discord, a stand-in for its app played with (never one that runs on this PC)
        {"name": "presence", "cmd": [str(HERE / "presence_test.py")], "scenario":
         str(HERE / "scenarios" / "presence.json"), "needs": []},
        {"name": "presence-eu", "cmd": [str(HERE / "presence_test.py"), *eu, "--override"], "scenario":
         str(HERE / "scenarios" / "presence.json"), "needs": ["eu"]},
        scenario("rooms", quick=True),
        scenario("rooms", *eu, test="rooms-eu"),
        scenario("bot"),
        scenario("bot", *eu, "--set", "game_language=1", test="bot-eu", needs=["eu"]),
        scenario("route"),
        scenario("first-save"),
        # a save made by one release loads in the other, both ways
        scenario("keep-save", test="save-usa"),
        scenario("load-save", *eu, test="load-save-eu"),
        scenario("slot-layout"),
        scenario("slot-layout", *eu, "--set", "game_language=5", "--set", "widescreen_aspect=219",
                 "--set", "width=1290", "--set", "height=540", test="slot-layout-eu", needs=["eu"]),
        scenario("keep-save", *eu, test="save-eu"),
        scenario("load-save", test="load-save-usa"),
        scenario("trevor"),
        scenario("trevor", *eu, "--set", "game_language=1", test="trevor-eu", needs=["eu"]),
        scenario("crazy"),
        scenario("crazy", *eu, "--set", "game_language=1", test="crazy-eu", needs=["eu"]),
        scenario("moai", "--set", "lament_save=true", test="moai-on"),
        scenario("moai", *eu, "--set", "game_language=1", "--set", "lament_save=true", test="moai-on-eu", needs=["eu"]),
        scenario("moai", "--set", "lament_save=true", "--set", "translation=PTBR-PS2", test="moai-on-ptbr", needs=["translation"], env=folder_env("translation", "CV_MODS")),
        scenario("moai", *eu, "--set", "game_language=3", "--set", "lament_save=true", test="moai-on-eu-de", needs=["eu"]),
        scenario("moai", *eu, "--set", "game_language=4", "--set", "lament_save=true", test="moai-on-eu-fr", needs=["eu"]),
        scenario("moai", *eu, "--set", "game_language=5", "--set", "lament_save=true", test="moai-on-eu-es", needs=["eu"]),
        scenario("moai", *eu, "--set", "game_language=6", "--set", "lament_save=true", test="moai-on-eu-it", needs=["eu"]),
        scenario("moai", "--set", "lament_save=false", test="moai-off"),
        scenario("moai", *eu, "--set", "game_language=1", "--set", "lament_save=false", test="moai-off-eu", needs=["eu"]),
        scenario("moai", "--set", "lament_save=false", "--set", "translation=PTBR-PS2", test="moai-off-ptbr", needs=["translation"], env=folder_env("translation", "CV_MODS")),
        scenario("moai", *eu, "--set", "game_language=3", "--set", "lament_save=false", test="moai-off-eu-de", needs=["eu"]),
        scenario("moai", *eu, "--set", "game_language=4", "--set", "lament_save=false", test="moai-off-eu-fr", needs=["eu"]),
        scenario("moai", *eu, "--set", "game_language=5", "--set", "lament_save=false", test="moai-off-eu-es", needs=["eu"]),
        scenario("moai", *eu, "--set", "game_language=6", "--set", "lament_save=false", test="moai-off-eu-it", needs=["eu"]),
        scenario("buttons", "--set", "button_layout=0", test="buttons-xbox"),
        scenario("buttons", "--set", "translation=PTBR-PS2", "--set", "button_layout=0", test="buttons-xbox-ptbr", needs=["translation"],
                 env=folder_env("translation", "CV_MODS")),
        scenario("buttons", *eu, "--set", "game_language=1", "--set", "button_layout=0", test="buttons-xbox-eu", needs=["eu"]),
        scenario("buttons", *eu, "--set", "game_language=3", "--set", "button_layout=0", test="buttons-xbox-eu-de", needs=["eu"]),
        scenario("buttons", *eu, "--set", "game_language=4", "--set", "button_layout=0", test="buttons-xbox-eu-fr", needs=["eu"]),
        scenario("buttons", *eu, "--set", "game_language=5", "--set", "button_layout=0", test="buttons-xbox-eu-es", needs=["eu"]),
        scenario("buttons", *eu, "--set", "game_language=6", "--set", "button_layout=0", test="buttons-xbox-eu-it", needs=["eu"]),
        scenario("buttons", "--set", "button_layout=1", "--set", "texture_pack=true", test="buttons-ps2", needs=["textures"]),
        scenario("buttons", "--set", "translation=PTBR-PS2", "--set", "button_layout=1", "--set", "texture_pack=true", test="buttons-ps2-ptbr", needs=["textures", "translation"],
                 env=folder_env("translation", "CV_MODS")),
        scenario("buttons", *eu, "--set", "game_language=1", "--set", "button_layout=1", "--set", "texture_pack=true", test="buttons-ps2-eu", needs=["textures", "eu"]),
        scenario("buttons", *eu, "--set", "game_language=3", "--set", "button_layout=1", "--set", "texture_pack=true", test="buttons-ps2-eu-de", needs=["textures", "eu"]),
        scenario("buttons", *eu, "--set", "game_language=4", "--set", "button_layout=1", "--set", "texture_pack=true", test="buttons-ps2-eu-fr", needs=["textures", "eu"]),
        scenario("buttons", *eu, "--set", "game_language=5", "--set", "button_layout=1", "--set", "texture_pack=true", test="buttons-ps2-eu-es", needs=["textures", "eu"]),
        scenario("buttons", *eu, "--set", "game_language=6", "--set", "button_layout=1", "--set", "texture_pack=true", test="buttons-ps2-eu-it", needs=["textures", "eu"]),
        # 1.12.0: the PS2 layout's icons with no texture pack
        scenario("buttons", "--set", "button_layout=1", "--set", "texture_pack=false", test="buttons-ps2-own"),
        scenario("buttons", "--set", "translation=PTBR-PS2", "--set", "button_layout=1", "--set", "texture_pack=false", test="buttons-ps2-own-ptbr", needs=["translation"],
                 env=folder_env("translation", "CV_MODS")),
        scenario("buttons", *eu, "--set", "game_language=1", "--set", "button_layout=1", "--set", "texture_pack=false", test="buttons-ps2-own-eu", needs=["eu"]),
        scenario("buttons", *eu, "--set", "game_language=3", "--set", "button_layout=1", "--set", "texture_pack=false", test="buttons-ps2-own-eu-de", needs=["eu"]),
        scenario("buttons", *eu, "--set", "game_language=4", "--set", "button_layout=1", "--set", "texture_pack=false", test="buttons-ps2-own-eu-fr", needs=["eu"]),
        scenario("buttons", *eu, "--set", "game_language=5", "--set", "button_layout=1", "--set", "texture_pack=false", test="buttons-ps2-own-eu-es", needs=["eu"]),
        scenario("buttons", *eu, "--set", "game_language=6", "--set", "button_layout=1", "--set", "texture_pack=false", test="buttons-ps2-own-eu-it", needs=["eu"]),
        scenario("buttons-live", needs=["textures"]),  # the layout changed while the game runs
        # 1.14.0: a picture's version for the PS2 layout (the HD extras pack's tips with a triangle for the Y)
        scenario("button-pictures"),
        # issue 36: the pause pages' arrows (their L and R, the PS2's L1 and R1 in the PS2 layout), both layouts with
        # the pack off and on, from DJBLOPA's save (the arrows come with an Innocent Devil)
        scenario("pause-arrows", needs=["textures", "save:user19eu"]),
        scenario("pause-arrows", "--set", "translation=PTBR-PS2", test="pause-arrows-ptbr",
                 needs=["textures", "save:user19eu", "translation"], env=folder_env("translation", "CV_MODS")),
        *(scenario("pause-arrows", *eu, "--set", f"game_language={language}", test=f"pause-arrows-eu{suffix}",
                   needs=["textures", "eu", "save:user19eu"])
          for suffix, language in (("", 1), ("-de", 3), ("-fr", 4), ("-es", 5), ("-it", 6))),
        scenario("filters", test="filters-pack", needs=["textures"]),
        scenario("filters", "--set", "texture_pack=false", test="filters-nopack"),
        scenario("widescreen", quick=True),
        scenario("widescreen", *eu, test="widescreen-eu"),
        scenario("widescreen", "--set", "translation=PTBR-PS2", test="widescreen-ptbr",
                 needs=["translation"], env=folder_env("translation", "CV_MODS")),
        *(scenario("widescreen", *eu, "--set", f"game_language={language}", test=f"widescreen-eu-{code}", needs=["eu"])
          for code, language in (("de", 3), ("fr", 4), ("es", 5), ("it", 6))),
        scenario("picture-edges"),
        scenario("picture-edges", *eu, test="picture-edges-eu", needs=["eu"]),
        # 1.14.1: the status page's bars run off a wide screen's right edge, the menu's columns in the middle and out
        # (switched while playing), at 960x540 and 1920x1080, each its own step; the screen's last physical column in
        # step with the rows it ends (the USA release's frame pass alone left it to the frame under it). (pause-bars-spread,
        # the same with menu_spread true at the start, went in 1.15: its first step set it false as this one's does, and
        # every other test starts with the columns out, the game's own value)
        scenario("pause-bars"),
        # and in every European language and with the Brazilian Portuguese translation
        scenario("pause-bars", *eu, "--set", "game_language=5", test="pause-bars-eu-es"),
        scenario("pause-bars", "--set", "translation=PTBR-PS2", test="pause-bars-ptbr", needs=["translation"],
                 env=folder_env("translation", "CV_MODS")),
        *(scenario("pause-bars", *eu, "--set", f"game_language={language}", test=f"pause-bars-eu-{code}", needs=["eu"])
          for code, language in (("en", 1), ("de", 3), ("fr", 4), ("it", 6))),
        # 1.14.1: an Innocent Devil's name on its page's title bar, whole (DJBLOPA's save: Charizard)
        scenario("devil-name", needs=["save:user19eu"]),
        scenario("devil-name", "--set", "translation=PTBR-PS2", test="devil-name-ptbr",
                 needs=["save:user19eu", "translation"], env=folder_env("translation", "CV_MODS")),
        *(scenario("devil-name", *eu, "--set", f"game_language={lang}", test="devil-name-eu" + suffix,
                   needs=["save:user19eu", "eu"])
          for lang, suffix in ((1, ""), (3, "-de"), (4, "-fr"), (5, "-es"), (6, "-it"))),
        # 1.14.1 (issue 31): the sky of the scene before the Wyvern's fight, seen from straight below, to the screen's
        # corners; with a wider field of view too, and in the European release
        scenario("sky-lid"),
        scenario("sky-lid", "--set", "fov=150", test="sky-lid-fov"),
        scenario("sky-lid", *eu, test="sky-lid-eu"),
        scenario("sky-lid", *eu, "--set", "fov=150", test="sky-lid-eu-fov", needs=["eu"]),
        # (9.12's sky is measured against the HD pack's clouds: without the pack, drawn right, 0.32 against > 0.38)
        scenario("qol", needs=["textures"]),
        scenario("qol", *eu, "--set", "game_language=1", test="qol-eu", needs=["eu", "textures"]),
        scenario("qol", "--set", "translation=PTBR-PS2", test="qol-ptbr",
                 needs=["translation", "textures"], env=folder_env("translation", "CV_MODS")),
        *(scenario("qol", *eu, "--set", f"game_language={language}", test=f"qol-eu-{code}", needs=["eu", "textures"])
          for code, language in (("de", 3), ("fr", 4), ("es", 5), ("it", 6))),
        scenario("lockon", quick=True),
        scenario("lockon", "--set", "new_camera=true", test="lockon-new"),
        scenario("lockon", *eu, test="lockon-eu"),
        # 1.10.3: the HUD's sheet has its words drawn in, one per language; only the English one was known, so in
        # Spanish the marker and the Innocent Devil's panel were not the HUD's (issues 5, 15)
        scenario("lockon", *eu, "--set", "game_language=5", test="lockon-eu-es"),
        scenario("lockon", "--set", "translation=PTBR-PS2", test="lockon-ptbr",
                 needs=["translation"], env=folder_env("translation", "CV_MODS")),
        scenario("lockon", *eu, "--set", "game_language=3", test="lockon-eu-de",
                 needs=["eu"]),
        scenario("lockon", *eu, "--set", "game_language=4", test="lockon-eu-fr",
                 needs=["eu"]),
        scenario("lockon", *eu, "--set", "game_language=6", test="lockon-eu-it",
                 needs=["eu"]),
        # 1.12.0: a steal's words in the middle beside the Innocent Devil's panel, not at the left with it (issue 19:
        # with DJBLOPA's save, which stays out of the repository)
        scenario("chain-punch", needs=["save:user19eu", "vendor"], env=folder_env("vendor", "CV_VENDOR_DIR")),
        scenario("big-bang", needs=["save:user19eu"]),
        scenario("chair-feathers"),
        scenario("chair-feathers", "--set", "width=960", "--set", "widescreen=true", "--set", "new_camera=true",
                 test="chair-feathers-wide"),
        scenario("chair-feathers", *eu, "--set", "game_language=3", test="chair-feathers-eu", needs=["eu"]),
        scenario("devil-chart", needs=["save:user19eu"]),
        scenario("devil-chart-defeat", needs=["save:user19eu"]),
        scenario("devil-chart-defeat", *eu, test="devil-chart-defeat-eu", needs=["eu", "save:user19eu"]),
        {"name": "chart-specials", "cmd": [str(HERE / "devil_chart_cases.py"), "usa", str(dev_build())],
         "needs": ["save:user19eu"]},
        {"name": "chart-specials-eu", "cmd": [str(HERE / "devil_chart_cases.py"), "eu", str(dev_build())],
         "needs": ["save:user19eu", "eu"]},
        scenario("devil-chart", "--set", "translation=PTBR-PS2", test="devil-chart-ptbr",
                 needs=["save:user19eu", "translation"], env=folder_env("translation", "CV_MODS")),
        *(scenario("devil-chart", *eu, "--set", f"game_language={language}", test="devil-chart-eu-" + code,
                   needs=["save:user19eu", "eu"]) for code, language in (("en", 1), ("de", 3), ("fr", 4), ("es", 5), ("it", 6))),
        scenario("big-bang", "--set", "width=640", "--set", "height=480", "--set", "widescreen=false",
                 test="big-bang-43", needs=["save:user19eu"]),
        scenario("big-bang", *eu, test="big-bang-eu", needs=["eu", "save:user19eu"]),
        scenario("invincible-vase", needs=["save:user19eu", "vendor"], env=folder_env("vendor", "CV_VENDOR_DIR")),
        scenario("devil-skills", needs=["save:user19eu"]),
        scenario("minimap", needs=["save:first-save"]),
        scenario("minimap", *eu, "--set", "game_language=1", "--set", "widescreen=false",
                 test="minimap-eu", needs=["save:first-save", "eu"]),
        *({"name": run, "cmd": [str(HERE / "new_game_plus.py"), run, str(dev_build())],
           "needs": ([] if "trevor" in run else ["save:user1118" if run == "plus-credits" else "save:user19eu"]) +
                    (["eu"] if run.endswith("-eu") else [])}
          for run in PLUS_RUNS),
        scenario("devil-skills", *eu, test="devil-skills-eu", needs=["eu", "save:user19eu"]),
        # and on the European release: the devil's record found by its ID there (telemetry evo.devils, live devil=)
        *(scenario(name, *eu, test=name + "-eu", needs=["eu", "save:user19eu", "vendor"],
                   env=folder_env("vendor", "CV_VENDOR_DIR")) for name in ("chain-punch", "invincible-vase")),
        scenario("steal-words", *eu, "--set", "game_language=5", needs=["save:user19eu"]),
        # and in every release, language and the translation: the words of a steal of the Ceremonial Tool (its name
        # long in each), by the test hook textfill (translation.cpp), never written over the game's texts
        scenario("steal-words", test="steal-words-usa", needs=["save:user19eu"]),
        scenario("steal-words", "--set", "translation=PTBR-PS2", test="steal-words-ptbr",
                 needs=["save:user19eu", "translation"], env=folder_env("translation", "CV_MODS")),
        *(scenario("steal-words", *eu, "--set", f"game_language={language}", test=f"steal-words-eu-{code}",
                   needs=["eu", "save:user19eu"]) for code, language in (("en", 1), ("de", 3), ("fr", 4), ("it", 6))),
        # 1.14.0: the Innocent Devil's panel at the screen's corner once the health bar has faded, in English and with
        # the Brazilian Portuguese translation, whose HUD has a sheet of its own (a report on Reddit)
        scenario("hud-panel", needs=["save:user19eu"]),
        scenario("hud-panel", "--set", "translation=PTBR-PS2", test="hud-panel-ptbr",
                 needs=["save:user19eu", "translation"], env=folder_env("translation", "CV_MODS")),
        scenario("hud-panel", *eu, "--set", "game_language=1", test="hud-panel-eu",
                 needs=["eu", "save:user19eu"]),
        scenario("hud-panel", *eu, "--set", "game_language=3", test="hud-panel-eu-de",
                 needs=["eu", "save:user19eu"]),
        scenario("hud-panel", *eu, "--set", "game_language=4", test="hud-panel-eu-fr",
                 needs=["eu", "save:user19eu"]),
        scenario("hud-panel", *eu, "--set", "game_language=5", test="hud-panel-eu-es",
                 needs=["eu", "save:user19eu"]),
        scenario("hud-panel", *eu, "--set", "game_language=6", test="hud-panel-eu-it",
                 needs=["eu", "save:user19eu"]),
        # 1.13.0: one Evo Crystal from DJBLOPA's save (issue 18), each setting on both releases; CV_TEST_EVO_ONE_PICKUP
        # (the scenarios' env) lets only the first crystal add, so the crystals lying near it do not count
        scenario("evo-crystals-usa", "--set", "evo_crystals=1", needs=["save:user19eu"]),
        scenario("evo-crystals-usa", "--set", "evo_crystals=2", test="evo-crystals-usa-2x", needs=["save:user19eu"]),
        scenario("evo-crystals-usa", "--set", "evo_crystals=4", test="evo-crystals-usa-4x", needs=["save:user19eu"]),
        scenario("evo-crystals-usa", "--set", "evo_crystals=8", test="evo-crystals-usa-8x", needs=["save:user19eu"]),
        scenario("evo-crystals", *eu, "--set", "game_language=1", "--set", "evo_crystals=1",
                 needs=["eu", "save:user19eu"]),
        scenario("evo-crystals", *eu, "--set", "game_language=1", "--set", "evo_crystals=2",
                 test="evo-crystals-2x", needs=["eu", "save:user19eu"]),
        scenario("evo-crystals", *eu, "--set", "game_language=1", "--set", "evo_crystals=4",
                 test="evo-crystals-4x", needs=["eu", "save:user19eu"]),
        scenario("evo-crystals", *eu, "--set", "game_language=1", "--set", "evo_crystals=8",
                 test="evo-crystals-8x", needs=["eu", "save:user19eu"]),
        scenario("player-options", needs=["save:user19eu"]),
        scenario("health-limit"),
        scenario("health-limit", *eu, "--set", "game_language=1", test="health-limit-eu", needs=["eu"]),
        # level 1 Skeletons give no EXP (issue 40): off, made live on, live off again, on both releases (the
        # skeleton is type 7 on both, with a base of its own)
        scenario("skeleton-exp", needs=["save:user19eu"]),
        scenario("skeleton-exp", *eu, "--set", "game_language=1", test="skeleton-exp-eu", needs=["eu", "save:user19eu"]),
        # in a game of its own: Hector's level up comes from the knights only at his first level (a session's game may
        # have him at his second)
        scenario("hud-levelup"),
        scenario("hud-levelup", "--set", "translation=PTBR-PS2", test="hud-levelup-ptbr",
                 needs=["translation"], env=folder_env("translation", "CV_MODS")),
        scenario("hud-levelup", *eu, "--set", "game_language=1", test="hud-levelup-eu",
                 needs=["eu"]),
        scenario("hud-levelup", *eu, "--set", "game_language=3", test="hud-levelup-eu-de",
                 needs=["eu"]),
        scenario("hud-levelup", *eu, "--set", "game_language=4", test="hud-levelup-eu-fr",
                 needs=["eu"]),
        scenario("hud-levelup", *eu, "--set", "game_language=5", test="hud-levelup-eu-es",
                 needs=["eu"]),
        scenario("hud-levelup", *eu, "--set", "game_language=6", test="hud-levelup-eu-it",
                 needs=["eu"]),
        scenario("levelup-text"),  # 1.10.2: the "Level up" words in 16:9, not in copies
        # and with the translation and in the European release's English, German, French, Spanish and Italian: wording and glass geometry
        scenario("levelup-text", "--set", "translation=PTBR-PS2", test="levelup-text-ptbr", needs=["translation"],
                 env=folder_env("translation", "CV_MODS")),
        scenario("levelup-text", *eu, test="levelup-text-eu"),
        *(scenario("levelup-text", *eu, "--set", f"game_language={language}", test="levelup-text-eu-" + code)
          for language, code in ((3, "de"), (4, "fr"), (5, "es"), (6, "it"))),
        # a boss's health bar centred at the bottom while the HUD keeps its corner (the Dullahan's arena)
        scenario("hud-boss"),
        scenario("hud-boss", *eu, test="hud-boss-eu"),
        scenario("hud-boss", "--set", "translation=PTBR-PS2", test="hud-boss-ptbr", needs=["translation"],
                 env=folder_env("translation", "CV_MODS")),
        scenario("shadow", quick=True),
        scenario("shadow", *eu, test="shadow-eu", needs=["eu"]),  # the corridor's shadow on the European release
        scenario("texpack", needs=["textures"]),
        scenario("texpack", "--set", "texture_pack=false", test="texpack-off"),
        scenario("texpack", "--set", "texture_pack_size=1024", test="texpack-1024", needs=["textures"]),
        # 1.15: what the courtyard DREW with a pack's pictures and a material's maps, read from the frame
        # (tools/cvtest/probe-courtyard's made-up colours): the binds above count what was handed to the renderer
        scenario("texpack-drawn"),
        scenario("texpack-drawn", *eu, "--set", "game_language=1", test="texpack-drawn-eu", needs=["eu"]),
        # 1.15: the courtyard's checks on the European release too (its textures and their names are the USA's)
        scenario("texpack", *eu, "--set", "game_language=1", test="texpack-eu", needs=["eu", "textures"]),
        scenario("texpack", *eu, "--set", "game_language=1", "--set", "texture_pack=false", test="texpack-off-eu",
                 needs=["eu"]),
        scenario("texpack", *eu, "--set", "game_language=1", "--set", "texture_pack_size=1024", test="texpack-1024-eu",
                 needs=["eu", "textures"]),
        # the pack switched off and on while the game runs, and on in a game started without it
        scenario("texpack-live", needs=["textures"]),
        scenario("texpack-live-on", "--set", "texture_pack=false", needs=["textures"]),
        # 1.15: a pack's own picture before the HD extras' of the same name, whatever order the folders list in
        scenario("texpack-extras"),
        # 1.15: a pack in a folder named outside the Windows code page (the game ended), at the start and switched on
        # while playing; a folder only named like the extras; CV_TEXTURES naming a folder inside the extras
        scenario("texpack-names"),
        scenario("texpack-names-live"),
        scenario("texpack-extras-nested"),
        # 1.9.1: the save room's grille drawn with the pack (its near-transparent texels no longer pass the alpha test)
        scenario("save-grille", needs=["textures"]),
        scenario("save-grille", *eu, "--set", "game_language=1", test="save-grille-eu", needs=["eu", "textures"]),
        scenario("shadercache-cold", before=empty_shader_cache),
        scenario("shadercache-warm"),
        # the cache across both releases, one of their own (never the suite's): the USA release cold, the European
        # release on it, the USA release again warm
        scenario(CACHE_VERSIONS[0], before=empty_versions_cache),
        scenario(CACHE_VERSIONS[1], *eu, needs=["eu"]),
        scenario(CACHE_VERSIONS[2]),
        scenario("stick"),
        scenario("stick", *eu, test="stick-eu", needs=["eu"]),
        scenario("vpad", quick=True),
        scenario("vpad", "--set", "button_layout=1", test="vpad-ps2"),
        # and on the European release, in both layouts; the two motors apart, each muted in turn (the device gets the
        # other motor's strongest request and nothing of the muted one)
        scenario("vpad", *eu, test="vpad-eu", needs=["eu"]),
        scenario("vpad", *eu, "--set", "button_layout=1", test="vpad-ps2-eu", needs=["eu"]),
        scenario("vpad-motors", *eu, test="vpad-motors-eu-left", needs=["eu"], env={"CV_TEST_RUMBLE_MUTE": "left"}),
        scenario("vpad-motors-right", *eu, test="vpad-motors-eu-right", needs=["eu"], env={"CV_TEST_RUMBLE_MUTE": "right"}),
        # 1.14.1 (issue 34): a controller SDL does not find read through XInput itself, its stand-in a test's
        scenario("xinput", platforms=("windows",)),
        # 1.10.2: one controller seen twice (DS4Windows) in the PS2 layout: R1 and L1 leave the lock-on as it is
        scenario("lock-twin"),
        scenario("menu", quick=True),
        scenario("menu-pad"),
        # 1.11.0: the keyboard's keys the launcher changed (common/keys.h): read at the start, listed in the settings
        # menu, changed while the game runs, kept when the menu saves; pressed, on Linux (keys-remap, below)
        scenario("keys-menu"),
        scenario("keys-menu", *eu, test="keys-menu-eu", needs=["eu"]),
        # 1.15 (playtest 2026-11-26): the keys changed in the settings menu itself: taken, the conflict, Escape, the
        # menu's key refused, X clearing, Default keys; saved as the launcher saves them; pressed, on Linux
        scenario("keys-rebind"),
        scenario("keys-rebind-play", platforms=["linux"]),
        # 1.15 (review of 2026-11-27): the capture's edges: a right-click taken once, the wait ended with the page,
        # the mouse's buttons and a nameless key in the menu's language, F10 free with the menu on F1, the refusal
        # redrawn in a language changed live; on Linux, the menu closed with the key just taken held, F10 opens it
        scenario("keys-capture"),
        scenario("keys-capture-held", platforms=["linux"]),
        # 1.15 (review of 2026-11-27): the settings file written as one checked step: only what the game changed,
        # unknown keys kept, a broken file never written over, a read-only or locked file left whole and said so; and
        # read and written in a folder with an accented name
        scenario("settings-file"),
        scenario("settings-file-folder"),
        # 1.12.0: the mouse turns the camera, as far as it moved, the way it moved (issue 25); 1.14.0: the camera itself,
        # a fast move as fast (issue 10), the play camera found by its callback in each release
        scenario("mouse-camera"),
        scenario("mouse-camera", *eu, test="mouse-camera-eu"),
        scenario("mouse-camera", "--set", "new_camera=true", test="mouse-camera-new"),
        # 1.14.0: the mouse moved while locked on (the lock-on camera's view was taken for the play camera and the
        # game's camera pointers written over: a crash), and its wheel changing the enemy locked on; both releases
        scenario("mouse-lockon"),
        scenario("mouse-lockon", *eu, test="mouse-lockon-eu"),
        scenario("mouse-lockon", "--set", "new_camera=true", test="mouse-lockon-new"),
        # 1.15: the camera on its boom (new_camera on): in the open, a fling of the mouse drawn whole in the next
        # frame, eased at mouse_smoothing 50, the stick's turn as the game's; against room 5.12's north wall the camera
        # turning on where the game's stops, its boom short and long again, never past the wall; Hector see-through
        # with the camera on him; new_camera=0 the game's own camera in each. Both releases. boom-corner enters 5.12 again
        # before each scored part, its knights back asleep (they wake some 180 frames after an entry, whatever the
        # camera shows), and checks each push was taken at the wall with them far off (2026-11-28)
        scenario("boom-open"),
        scenario("boom-open", *eu, test="boom-open-eu"),
        scenario("boom-corner"),
        scenario("boom-mouse-curve"),
        scenario("boom-sprint"),
        scenario("boom-cave-slope"),
        scenario("boom-stair-edge"),
        scenario("boom-save-stairs", needs=["save:user1118"]),
        scenario("camera-framing"),
        scenario("camera-framing", *eu, "--set", "game_language=5", test="camera-framing-eu", needs=["eu"]),
        scenario("lock-tilt"),
        scenario("lock-tilt", *eu, "--set", "game_language=5", test="lock-tilt-eu", needs=["eu"]),
        scenario("boom-ramp-entry"),
        scenario("boom-ramp-framing"),
        scenario("boom-ramp-framing", *eu, test="boom-ramp-framing-eu"),
        scenario("boom-balcony"),
        scenario("boom-channel"),
        scenario("boom-temple-slope"),
        scenario("boom-warp-pad"),
        scenario("boom-clock"),
        scenario("boom-clock", *eu, test="boom-clock-eu"),
        scenario("boom-corner", *eu, test="boom-corner-eu"),
        scenario("boom-fade"),
        scenario("boom-fade", *eu, test="boom-fade-eu"),
        *(scenario(name, *eu, "--set", "game_language=5", test=name + "-eu-es")
          for name in ("boom-open", "boom-corner", "boom-fade")),
        *(scenario(name, "--set", "translation=PTBR-PS2", test=name + "-ptbr", needs=["translation"],
                   env=folder_env("translation", "CV_MODS"))
          for name in ("boom-open", "boom-corner", "boom-fade")),
        *(scenario("boom-fade", *eu, "--set", f"game_language={language}", test="boom-fade-eu-" + code)
          for language, code in ((3, "de"), (4, "fr"), (6, "it"))),
        # Hector's sprint, by a controller in both button layouts and both releases, and by the keyboard (Linux)
        scenario("sprint", "--set", "button_layout=0", quick=True),
        scenario("sprint", "--set", "button_layout=1", test="sprint-ps2"),
        scenario("sprint", *eu, "--set", "game_language=1", "--set", "button_layout=0", test="sprint-eu", needs=["eu"]),
        scenario("sprint", *eu, "--set", "game_language=1", "--set", "button_layout=1", test="sprint-eu-ps2", needs=["eu"]),
        scenario("sprint-stays"),  # 1.13.0: the sprint on through Hector's stops, until the next click (issue 27)
        scenario("sprint-stays", *eu, "--set", "game_language=1", test="sprint-stays-eu", needs=["eu"]),
        scenario("sprint-keys", platforms=["linux"]),
        # 1.9.0: the speed-up, 2x and 4x by R3 (a controller as SDL reads one), Tab on the keyboard (Linux)
        scenario("speed", quick=True),
        scenario("speed", *eu, "--set", "game_language=1", test="speed-eu", needs=["eu"]),
        scenario("speed", "--set", "translation=PTBR-PS2", test="speed-ptbr", needs=["translation"], env=folder_env("translation", "CV_MODS")),
        scenario("speed", *eu, "--set", "game_language=3", test="speed-eu-de", needs=["eu"]),
        scenario("speed", *eu, "--set", "game_language=4", test="speed-eu-fr", needs=["eu"]),
        scenario("speed", *eu, "--set", "game_language=5", test="speed-eu-es", needs=["eu"]),
        scenario("speed", *eu, "--set", "game_language=6", test="speed-eu-it", needs=["eu"]),
        scenario("speed-keys", platforms=["linux"]),
        # 1.9.2: a door at 2x, its transition's trail the door's, not the picture from when the speed-up came on
        {"name": "frame-skip-cadence", "cmd": [str(HERE / "frame_cadence.py"), "--build", str(dev_build())], "quick": True, "needs": []},
        {"name": "frame-skip-key-order", "cmd": [str(HERE / "menu_key_order.py")], "quick": True, "needs": []},
        scenario("frame-skip-r3-movie", env={"XBE_SLOW_FRAME_MS": "25", "CV_FRAME_MS": "45"}),
        scenario("frame-skip-rt-menu", needs=["vendor", "rtx"], platforms=["windows"],
                 env={**folder_env("vendor", "CV_VENDOR_DIR"), "XBE_D3D12_DEBUG": "1", "XBE_FRAME_SKIP_TRACE": "1", "XBE_SLOW_FRAME_MS": "50", "CV_FRAME_MS": "70"}),
        scenario("frame-skip-boundary", env={"XBE_FRAME_SKIP_TRACE": "1", "XBE_SLOW_FRAME_MS": "18", "CV_FRAME_MS": "45"}),
        scenario("frame-skip-fg", needs=["vendor"], platforms=["windows"],
                 env={**folder_env("vendor", "CV_VENDOR_DIR"), "CV_FRAME_MS": "45"}),
        scenario("frame-skip-near", env={"XBE_SLOW_FRAME_MS": "17", "CV_FRAME_MS": "45"}),
        scenario("frame-skip-tap", env={"XBE_SLOW_FRAME_MS": "50", "CV_FRAME_MS": "70"}),
        *(scenario("frame-skip", *region, test="frame-skip" + suffix, needs=needs,
                   env={"XBE_SLOW_FRAME_MS": "25", "CV_FRAME_MS": "45"})
          for region, suffix, needs in (((), "", []), (eu, "-eu", ["eu"]))),
        *(scenario(name, *region, "--set", "frame_skip=true", test=label + suffix, needs=needs + region_needs,
                   env={"XBE_SLOW_FRAME_MS": "25", "CV_FRAME_MS": "45"})
          for name, label, needs in (("frame-skip-door", "frame-skip-door", []), ("levelup-text", "frame-skip-levelup", []),
                                     ("big-bang", "frame-skip-big-bang", ["save:user19eu"]),
                                     ("pause-bars", "frame-skip-pause", []), ("save-grille", "frame-skip-save", ["textures"]))
          for region, suffix, region_needs in (((), "", []), (eu, "-eu", ["eu"]))),
        scenario("frame-skip-movie", "--set", "frame_skip=true", env={"XBE_SLOW_FRAME_MS": "25", "CV_FRAME_MS": "45"}),
        scenario("subtitles", *eu, "--set", "frame_skip=true", test="frame-skip-subtitles-eu", needs=["eu"],
                 env={"XBE_SLOW_FRAME_MS": "25", "CV_FRAME_MS": "45"}),
        scenario("speed-door"),
        scenario("speed-door", *eu, test="speed-door-eu", needs=["eu"]),
        # 1.9.2: the doors' arrows drawn with the draw distance and fog pushed out (1.8.4 to 1.9.1 hid them)
        scenario("door-arrows"),
        scenario("door-arrows", *eu, test="door-arrows-eu", needs=["eu"]),
        # 1.9.2: 5.19's breakable pillar, drawn apart and laid over the frame, drawn past the 4:3 edge
        scenario("pillar-wide"),
        scenario("pillar-wide", *eu, test="pillar-wide-eu", needs=["eu"]),
        # 1.9.3: a settings file an older release saved, migrated at the game's start (the ray tracing quality to path
        # traced, settings_version written); one this release saved left as it is
        scenario("settings-migrate", quick=True),
        scenario("settings-current"),
        # and on a European launch
        scenario("settings-migrate", *eu, test="settings-migrate-eu", needs=["eu"]),
        scenario("settings-current", *eu, test="settings-current-eu", needs=["eu"]),
        # 1.10.0: a fan translation from mods (Neguchads' Brazilian Portuguese pack): its files, texts and dub; its
        # dub off; the European release left as it is
        scenario("translation", needs=["translation"], env=folder_env("translation", "CV_MODS")),
        scenario("translation-nodub", needs=["translation"], env=folder_env("translation", "CV_MODS")),
        scenario("translation-eu", needs=["translation", "eu"], env=folder_env("translation", "CV_MODS")),
        *(scenario("translation-eu", *eu, "--set", f"game_language={language}", test=f"translation-eu-{code}",
                   needs=["translation", "eu"], env=folder_env("translation", "CV_MODS"))
          for code, language in (("de", 3), ("fr", 4), ("es", 5), ("it", 6))),
        # the name entry by its screens, stopped there: the pack's picture and catalog line, the USA release's own
        # without it, the European release's own in each language with it chosen
        scenario("translation-name", test="translation-name-usa"),
        scenario("translation-name", "--set", "translation=PTBR-PS2", test="translation-name-ptbr", needs=["translation"],
                 env=folder_env("translation", "CV_MODS")),
        *(scenario("translation-name", *eu, "--set", f"game_language={language}", "--set", "translation=PTBR-PS2",
                   test=f"translation-name-eu-{code}", needs=["translation", "eu"], env=folder_env("translation", "CV_MODS"))
          for code, language in (("en", 1), ("de", 3), ("fr", 4), ("es", 5), ("it", 6))),
        # the map screen's area name read whole with it (the pack's Spanish-layout pictures cut as that layout wants),
        # and as it is in the USA release and the European one in German
        scenario("translation-map", "--set", "translation=PTBR-PS2", test="translation-map-ptbr", needs=["translation"],
                 env=folder_env("translation", "CV_MODS")),
        scenario("translation-map", test="translation-map-usa"),
        scenario("translation-map", *eu, "--set", "game_language=3", test="translation-map-eu-de", needs=["eu"]),
        # 1.15: its status page says Destreza, Maldição and Gelo, the pack's sprite table put right as it is read
        scenario("status-labels-ptbr", needs=["translation"], env=folder_env("translation", "CV_MODS")),
        # 1.10.1: the Dullahan's fight (the Infinite Corridor's boss) in both releases: the European one closed at
        # its sword's blue glow, a callback its recompiled code lacked
        scenario("dullahan"),
        scenario("dullahan", *eu, "--set", "game_language=1", test="dullahan-eu", needs=["eu"]),
        # 1.15: a player's game started from a shell that still has the tests' switches set plays as ever (their gate,
        # src/common/keyboard.cpp Testing: its live folder made after its start, "live": "late"): every crystal added,
        # the bot's attacks, both motors, the Dullahan's glow, nothing of the tests' observations run; and a game whose
        # state is recorded (CV_TELEMETRY) keeps its read-only observations, the switches still off
        scenario("player-switches"),
        scenario("player-switches", *eu, "--set", "game_language=1", test="player-switches-eu", needs=["eu"]),
        scenario("player-evo", needs=["save:user19eu"]),
        scenario("player-motors"),
        scenario("observed-switches"),
        # 1.9.1: Back + Start (Select + Start) held a second, the setting on: the game started again at its title
        scenario("title-combo"),
        scenario("title-combo", *eu, "--set", "game_language=1", test="title-combo-eu", needs=["eu"]),
        # 1.15 (playtest 2026-11-26): and with the pause on focus loss on, as a player has it: the relaunched game's
        # window, hidden until its second frame, held by the pause (CV_TEST_FOCUS=shown has it act in a driven game)
        scenario("title-combo-pause"),
        # 1.15 (review of the return, finding 1): a hold across the pause on focus loss starts over when the window is
        # back, the buttons let go and pressed again unseen meanwhile (the live entry blur)
        scenario("title-focus-gap"),
        {"name": "title-loads", "cmd": [str(HERE / "title_loads.py"), "loads", str(dev_build())],
         "needs": ["save:first-save", "eu", "translation"], "env": folder_env("translation", "CV_MODS")},
        {"name": "title-endurance", "cmd": [str(HERE / "title_loads.py"), "endurance", str(dev_build())],
         "needs": ["save:first-save"]},
        scenario("title-localized", "--set", "translation=PTBR-PS2", test="title-ptbr",
                 needs=["translation"], env=folder_env("translation", "CV_MODS")),
        scenario("title-localized", *eu, "--set", "game_language=3", test="title-eu-de", needs=["eu"]),
        scenario("title-pause-devil"),
        scenario("title-pause-devil-list"),
        scenario("title-pause-devil-abilities"),
        scenario("title-pause-confirm"),
        scenario("title-assets", needs=["textures", "movies"], env=folder_env("movies", "CV_MOVIES")),
        scenario("title-subtitles", *eu, needs=["eu"]),
        scenario("title-evo", needs=["save:user19eu"]),
        scenario("title-shop"),
        scenario("title-hint"),
        scenario("title-jump"),
        scenario("title-attack"),
        scenario("title-running"),
        scenario("title-attract"),
        scenario("title-difficulty"),
        scenario("title-load-page"),
        scenario("title-game-over"),
        scenario("title-story"),
        scenario("title-idle"),
        scenario("title-write"),
        scenario("title-overwrite"),
        scenario("title-map"),
        scenario("title-boss"),
        scenario("title-door"),
        scenario("title-statue"),
        scenario("title-speed"),
        scenario("title-pause-root"),
        scenario("title-pause-item"),
        scenario("title-pause-equip"),
        scenario("title-pause-excluded"),
        scenario("title-pause-skill"),
        scenario("title-pause-options"),
        # 1.9.2: the play time by the PC's clock (any speed, any frame rate), up to 999:59:59, its hours drawn whole
        scenario("playtime"),
        scenario("playtime", "--release", "eu", test="playtime-eu"),
        # and with the translation and in German (its Time line Zeit): the save's slot named, 999 hours on both screens
        scenario("playtime", "--set", "translation=PTBR-PS2", test="playtime-ptbr", needs=["translation"],
                 env=folder_env("translation", "CV_MODS")),
        scenario("playtime", *eu, "--set", "game_language=3", test="playtime-eu-de", needs=["eu"]),
        # 1.9.1: a page of the launcher (launcher_test.py) and of the settings menu opens at its top
        scenario("menu-scroll"),
        scenario("menu-fit"),
        # 1.15 (playtest 2026-11-26): the menu dragged by its title bar, kept inside the picture
        scenario("menu-drag"),
        # 1.15 (playtest 2026-11-26): the menu in the launcher's language, each of its seven (launcher_language)
        *(scenario("menu-language", "--set", f"launcher_language={code}", test=f"menu-language-{code}")
          for code in ("en", "pt-BR", "es", "it", "ru", "fr", "de")),
        # issue 39: Quit game in the menu, asked first, the game ended as its window's close ends it: by controller on
        # the USA release, by keyboard on the European one (the menu is the port's: one run of each)
        scenario("quit-pad", needs=["save:user19eu"]),
        scenario("quit-title"),
        scenario("quit-title", *eu, "--set", "game_language=3", test="quit-title-eu", needs=["eu"]),
        scenario("quit-title", "--set", "translation=PTBR-PS2", test="quit-title-ptbr", needs=["translation"],
                 env=folder_env("translation", "CV_MODS")),
        scenario("quit-languages"),
        scenario("quit-sound"),
        scenario("quit-pause"),
        scenario("quit-pause", *eu, "--set", "game_language=5", test="quit-pause-eu", needs=["eu"]),
        scenario("quit-keys", *eu, test="quit-keys-eu", needs=["eu", "save:user19eu"]),
        # beside issue 39: Return to title in the menu, asked first, then what Back + Start does (its setting off): by
        # controller on the USA release (the entry disabled at the title, then the game's own return from play), by
        # keyboard on the European one at 960x540 (the signs), and over the opening movie (the older way, a relaunch)
        scenario("totitle-pad", needs=["save:user19eu"]),
        scenario("totitle-keys", *eu, test="totitle-keys-eu", needs=["eu", "save:user19eu"]),
        scenario("totitle-movie"),
        # 1.8.0: ambient occlusion with no anti-aliasing, the renderer's own TAA, 16:10 at the Steam Deck's size, an HD
        # movie pack, a texture pack's material maps; anti-aliasing, upscaling and frame generation with AMD's and
        # NVIDIA's files (Windows)
        scenario("ao"),
        scenario("taa"),  # Linux's anti-aliasing, on Windows by XBE_TAA
        scenario("wide-1610", quick=True),
        # 21:9, 32:9 and Auto (the screen's own shape): an ultrawide screen filled without bars (issue 4)
        scenario("wide-ultra"),
        scenario("wide-1610", "--set", "translation=PTBR-PS2", test="wide-1610-ptbr",
                 needs=["translation"], env=folder_env("translation", "CV_MODS")),
        *(scenario("wide-1610", *eu, "--set", f"game_language={lang}", test="wide-1610-eu" + suffix,
                   needs=["eu"])
          for lang, suffix in ((1, ""), (3, "-de"), (4, "-fr"), (5, "-es"), (6, "-it"))),
        scenario("movies-hd", needs=["movies"], env=folder_env("movies", "CV_MOVIES")),
        # 1.10.3: the European release decodes every other movie frame into a target of its own: each frame at Fit's
        # size, none at the game's between them (issue 17)
        scenario("movies-hd", "--release", "eu", test="movies-hd-eu", needs=["movies"], env=folder_env("movies", "CV_MOVIES")),
        # the opening in the Brazilian Portuguese translation, its dub on and off (the same video, its voices or the
        # game's), and in the European languages whose opening is a clip of their own (st00_00d, f, s, i): the pack has
        # no HD version of those, so the game's own frames, advancing (an original-only result, no HD proof)
        scenario("movies-hd", "--set", "translation=PTBR-PS2", test="movies-hd-ptbr", needs=["movies", "translation"],
                 env={**folder_env("movies", "CV_MOVIES"), **folder_env("translation", "CV_MODS")}),
        scenario("movies-hd", "--set", "translation=PTBR-PS2", "--set", "translation_dub=false",
                 test="movies-hd-ptbr-nodub", needs=["movies", "translation"],
                 env={**folder_env("movies", "CV_MOVIES"), **folder_env("translation", "CV_MODS")}),
        *(scenario("movies-hd", *eu, "--set", f"game_language={language}", test=f"movies-hd-eu-{code}",
                   needs=["movies", "eu"], env=folder_env("movies", "CV_MOVIES"))
          for code, language in (("de", 3), ("fr", 4), ("es", 5), ("it", 6))),
        # 1.11.1: the movies as bright as their own pictures, where the console drew them at half (issue 22)
        scenario("movie-brightness"),
        scenario("movie-brightness", "--release", "eu", test="movie-brightness-eu"),
        # 1.14.1 (issue 32): a movie's subtitles down with its picture's bottom edge (the European release in Spanish)
        scenario("subtitles", "--release", "eu"),
        # and the other European languages with subtitles: German, French, Italian (their own opening crawl too)
        *(scenario("subtitles", *eu, "--set", f"game_language={language}", test=f"subtitles-eu-{code}", needs=["eu"])
          for code, language in (("de", 3), ("fr", 4), ("it", 6))),
        # 1.11.1: the volumes, the whole sound and the music and the sound effects apart (issue 24)
        scenario("volume"),
        scenario("movie-volume"),
        scenario("movie-volume", *eu, test="movie-volume-eu", needs=["eu"]),
        scenario("movie-focus"),
        scenario("movie-focus", *eu, test="movie-focus-eu", needs=["eu"]),
        scenario("surface", needs=["materials"], env=folder_env("materials", "CV_TEXTURES")),
        scenario("aa", needs=["vendor"], env=folder_env("vendor", "CV_VENDOR_DIR"), platforms=["windows"]),
        scenario("aa-dlss", needs=["vendor", "rtx"], env=folder_env("vendor", "CV_VENDOR_DIR"), platforms=["windows"]),
        # DLSS must still retire resources when AMD's frame generation owns the swap chain.
        scenario("aa-dlss", "--set", "frame_generation=1", test="aa-dlss-fsr3", needs=["vendor", "rtx"],
                 env=folder_env("vendor", "CV_VENDOR_DIR"), platforms=["windows"]),
        scenario("dlss-linux", needs=["vendor"], env=folder_env("vendor", "CV_VENDOR_DIR"), platforms=["linux"]),
        scenario("fg", needs=["vendor"], env=folder_env("vendor", "CV_VENDOR_DIR"), platforms=["windows"]),
        # 1.9.1: ray tracing's targets given back once it is off (Windows: DXR; needs anti-aliasing, so AMD's files)
        scenario("rt-memory", needs=["vendor", "rtx"], env=folder_env("vendor", "CV_VENDOR_DIR"), platforms=["windows"]),
        scenario("dlss-rr", needs=["vendor", "rtx"], env=folder_env("vendor", "CV_VENDOR_DIR"), platforms=["windows"]),
        # 1.9.3: the doors' arrows' green light with ray tracing on (1.9.2 took their texture for Hector's coat's)
        scenario("door-arrows-rt", needs=["vendor", "rtx"], env=folder_env("vendor", "CV_VENDOR_DIR"),
                 platforms=["windows"]),
        # and the European release's: the same door, the same arrows' texture (no ray tracing claim on Linux)
        scenario("door-arrows-rt", *eu, test="door-arrows-rt-eu", needs=["vendor", "rtx", "eu"],
                 env=folder_env("vendor", "CV_VENDOR_DIR"), platforms=["windows"]),
        # the HUD over the upscaled 3D (Performance) in each HUD sheet: Windows by AMD FSR (vendor) in every cell and
        # NVIDIA DLSS on an RTX in two, Linux by FSR 3 on Vulkan
        *(scenario("hud-upscale", *args, test="hud-upscale" + suffix, needs=["save:user19eu", "vendor", *more],
                   env={**folder_env("vendor", "CV_VENDOR_DIR"), **(folder_env("translation", "CV_MODS") if
                                                                     "translation" in more else {})},
                   platforms=["windows"])
          for suffix, args, more in (
              ("", (), ()), ("-ptbr", ("--set", "translation=PTBR-PS2"), ("translation",)),
              ("-eu", (*eu, "--set", "game_language=1"), ("eu",)), ("-eu-de", (*eu, "--set", "game_language=3"), ("eu",)),
              ("-eu-fr", (*eu, "--set", "game_language=4"), ("eu",)), ("-eu-es", (*eu, "--set", "game_language=5"), ("eu",)),
              ("-eu-it", (*eu, "--set", "game_language=6"), ("eu",)),
              ("-dlss-eu", (*eu, "--set", "game_language=1", "--set", "antialiasing=2"), ("eu", "rtx")),
              ("-dlss-ptbr", ("--set", "translation=PTBR-PS2", "--set", "antialiasing=2"), ("translation", "rtx")))),
        *(scenario("hud-upscale", *args, test="hud-upscale" + suffix, needs=["save:user19eu", *more],
                   env=folder_env("translation", "CV_MODS") if "translation" in more else {}, platforms=["linux"])
          for suffix, args, more in (
              ("", (), ()), ("-ptbr", ("--set", "translation=PTBR-PS2"), ("translation",)),
              ("-eu", (*eu, "--set", "game_language=1"), ("eu",)), ("-eu-de", (*eu, "--set", "game_language=3"), ("eu",)),
              ("-eu-fr", (*eu, "--set", "game_language=4"), ("eu",)), ("-eu-es", (*eu, "--set", "game_language=5"), ("eu",)),
              ("-eu-it", (*eu, "--set", "game_language=6"), ("eu",)))),
        # 1.8.5: Linux's HDR output, made whatever the desktop (XBE_HDR_FORCE), its frame measured
        scenario("hdr-linux", platforms=["linux"]),
        # 1.8.6: Linux's anti-aliasing and upscaling by AMD FSR 3 on Vulkan
        scenario("fsr-linux", platforms=["linux"]),
        # Linux only: on Windows they would take the PC's own screen and keyboard
        scenario("display", env={"CV_WAYLAND": "1"}, platforms=["linux"]),
        scenario("keyboard", platforms=["linux"]),
        scenario("keys-remap", platforms=["linux"]),
        scenario("keys-remap", *eu, test="keys-remap-eu", needs=["eu"], platforms=["linux"]),
        scenario("wayland", env={"CV_WAYLAND": "1"}, platforms=["linux"]),
        scenario("fps"),
        scenario("fps", "--set", "fps_cap=0", "--set", "vsync=false", test="fps-uncapped"),
        scenario("language", "--set", "game_language=3", test="language-usa"),
        # the title's menu in Portuguese with the Brazilian Portuguese translation (its titleue.dar)
        scenario("language", "--set", "translation=PTBR-PS2", test="language-ptbr", needs=["translation"],
                 env=folder_env("translation", "CV_MODS")),
        # the save and load messages as shown at Continue with no save (pctext.json): the USA release's PC words, and with
        # the Brazilian Portuguese translation its own box (its catalog's)
        scenario("pctext", test="pctext-usa"),
        scenario("pctext", "--set", "translation=PTBR-PS2", test="pctext-ptbr", needs=["translation"],
                 env=folder_env("translation", "CV_MODS")),
    ]
    for n, lang in ((1, "en"), (3, "de"), (4, "fr"), (5, "es"), (6, "it")):
        t.append(scenario("language", *eu, "--set", f"game_language={n}", test=f"language-eu-{lang}", quick=n == 4))
        # 1.10.2: its save messages say PC, not Xbox, in each language (as shown: pctext.json)
        t.append(scenario("pctext-eu", *eu, "--set", f"game_language={n}", test=f"pctext-eu-{lang}", needs=["eu"]))
    # 1.11.1: the Spanish status screen says Hielo and Oscuro, not Hieloo and Oscur (issue 21)
    t.append(scenario("status-names-es", *eu, "--set", "game_language=5"))
    cards, failed = gpus()
    for i, g in enumerate(cards):
        t.append(scenario("gpu", "--set", f"gpu={g}", test=f"gpu-{i + 1}"))
        # and the European release's new game played on it: its courtyard drawn, Hector walking
        t.append(scenario("gpu-eu", *eu, "--set", f"gpu={g}", test=f"gpu-{i + 1}-eu", needs=["eu"]))
    if not cards:  # no card rows at all would pass unseen: the listing's failure fails, no card at all is skipped
        t.append({"name": "gpu", "cmd": [], "needs": [], "broken": failed,
                  "lacks": None if failed else "the launcher lists no graphics card the game can draw with"})
    d = discs()
    pkg = package()
    pkgs = str(pkg) if pkg else "<package>"
    t += [
        {"name": "install-usa", "cmd": [str(HERE / "install.py"), pkgs, str(d.get("usa", ""))], "quick": True,
         "needs": ["package", "usa"]},
        {"name": "install-eu", "cmd": [str(HERE / "install.py"), pkgs, str(d.get("eu", ""))], "needs": ["package", "eu"]},
        {"name": "recomplauncher", "cmd": [str(HERE / "recomplauncher_test.py"), pkgs,
                                          str(d.get("usa", "")), str(d.get("eu", ""))]
         + ([str(d["folder"])] if d.get("folder") else []), "needs": ["package", "usa", "eu"]},
        # the European release from its extracted files and from the whole disc, played in German: Castlevania hands
        # it to CastlevaniaEU, whose own match is the European xbe, and the German file's message shows
        {"name": "install-eu-folder", "cmd": [str(HERE / "install.py"), pkgs, str(OUT / "eu-folder"),
                                              str(HERE / "scenarios" / "installed-eu-folder.json")],
         "needs": ["package", "eu"], "before": extract_eu_folder, "platforms": ["windows"]},
        {"name": "install-eu-de", "cmd": [str(HERE / "install.py"), pkgs, str(d.get("eu", "")),
                                          str(HERE / "scenarios" / "installed-eu-disc.json")], "needs": ["package", "eu"]},
        # the Brazilian Portuguese pack in mods beside the installed game, found there (no CV_MODS), its words shown;
        # and chosen in the launcher (in Russian, its own language), Play: the game plays with it
        {"name": "install-ptbr", "cmd": [str(HERE / "install.py"), pkgs, str(d.get("usa", "")),
                                         str(HERE / "scenarios" / "installed-ptbr.json"), "--mods",
                                         str(folder("translation") or "")], "needs": ["package", "usa", "translation"]},
        {"name": "launcher-ptbr", "cmd": [str(HERE / "launcher_play.py"), pkgs, str(d.get("usa", "")),
                                          str(folder("translation") or "")], "needs": ["package", "usa", "translation"]},
        # 1.15 (review of 2026-11-27): the launcher kept open beside the game it started, through a second Play: the
        # game's settings menu's changes and the launcher's both kept, whichever saved last
        {"name": "launcher-keep", "cmd": [str(HERE / "launcher_keep.py"), pkgs, str(d.get("usa", ""))],
         "needs": ["package", "usa"]},
        # Linux: NVIDIA DLSS's files downloaded by the installed launcher, the bridge to NGX built by the package's own
        # clang and ld.lld, then played (DLSS where NVIDIA's driver is, else AMD FSR in its place)
        {"name": "install-dlss", "cmd": [str(HERE / "install.py"), pkgs, str(d.get("usa", "")),
                                         str(HERE / "scenarios" / "installed-dlss-linux.json")],
         "needs": ["package", "usa"], "platforms": ["linux"]},
        # the launcher's own update: the newest release on GitHub downloaded and put in place over an install marked
        # older, the player's files left alone
        {"name": "update", "cmd": [str(HERE / "update_test.py"), pkgs], "needs": ["package"]},
        # 1.15.1 (issue 38's review): the update where it fails, against a GitHub of the test's own on 127.0.0.1
        # (CV_UPDATE_FROM): its download cut once and every time, a package not as listed, one that does not unpack,
        # one without the game, its files not put in place, the game running, the window closed during the download
        # and during the unpack: each step's own sentence, the install untouched and able to update after. Round 3:
        # CV_UPDATE_FROM is the test launcher's alone (the build's CastlevaniaLauncherTest, put in the test's install;
        # the package's own launcher asks the server nothing), the placement taken back byte for byte, two launchers,
        # the lookup's close, https on every hop (Linux). Round 4: a staged folder that cannot be read, a read-only lock,
        # the roll-back removing only its own, a window left open across another's update, Play while files are placed
        # (with the USA disc, when there is one: --disc), links and x bits in a package, mods never touched
        {"name": "update-fail", "cmd": [str(HERE / "update_fail_test.py"), pkgs, "--launcher",
                                        str(dev_build() / ("CastlevaniaLauncherTest" + ("" if LINUX else ".exe")))]
         + (["--disc", str(d["usa"])] if "usa" in d else []),
         "needs": ["package"]},
        # 1.15.1 (issue 38): the launcher's own downloads against the test's server on 127.0.0.1 (cut, reset, statuses,
        # a redirect, to another host too, no Range, a file changed between two requests, a trickle, no connection, a
        # read-only folder, a full disk; Windows' tar; the vendors' files placed only once checked; the note and the
        # update row in each language; the window closed mid-download), the package's launcher, else the build's;
        # download-core its few core cases, in the release tier. Round 6: when Windows' tar is missing or fails the
        # launcher unpacks the zip itself (the same files as tar's, nothing placed from a bad zip, a stop honoured)
        {"name": "download", "cmd": [str(HERE / "download_test.py"), str(pkg or dev_build())], "needs": [],
         "env": folder_env("vendor", "CV_VENDOR_DIR")},  # round 6: the real Streamline zip unpacked, when it is there
        {"name": "download-core", "cmd": [str(HERE / "download_test.py"), str(pkg or dev_build()), "--only",
                                          "cut-once,reset-once,404,redirect-host-cut,window-close,unpack-layout,"
                                          "unpack-climb"], "needs": []},
        {"name": "launcher-nav", "cmd": [str(HERE / "launcher_test.py"), "--navigation", str(dev_build())],
         "needs": []},
        {"name": "launcher", "cmd": [str(HERE / "launcher_test.py"), pkgs, str(d.get("usa", "")), str(d.get("eu", ""))]
         + (["--other", str(d["other"])] if "other" in d else []),
         "quick": True, "needs": ["package", "usa", "eu"]},
        {"name": "discs", "cmd": [str(HERE / "discs.py"), pkgs] + sum(([f"--{k}", str(v)] for k, v in d.items()), []),
         "needs": ["package", "usa"]},
    ]
    for x in t:
        x.setdefault("before", None)
        x.setdefault("env", {})
        x.setdefault("platforms", ("windows", "linux"))
        x.setdefault("quick", False)
        x["areas"], x["tier"] = areas_of(x), tier_of(x)
        stem = Path(x["scenario"]).stem if x.get("scenario") else None
        if stem in LINUX_SAME and cell_of(x) in LOCALIZED and "linux" in x["platforms"]:
            x["platforms"] = tuple(p for p in x["platforms"] if p != "linux")
            x["linux"] = f"Windows only: {LINUX_SAME[stem]} (Linux plays it in English and Portuguese)"
    return [x for x in t if PLATFORM in x["platforms"]]


def lacks(test):
    """what this PC lacks for the test, or None"""
    if test.get("lacks"):
        return test["lacks"]
    d = discs()
    for need in test["needs"]:
        if need == "package" and not package():
            return f"no {('-linux.tar.xz' if LINUX else '.zip')} of {version()} in out/release"
        if need == "textures" and not any((REPO / "textures").rglob("*.dds")) and not any((REPO / "textures").rglob("*.png")):
            return "no HD texture pack in textures"
        if need in ("usa", "eu", "other", "folder") and need not in d:
            return f"no {need} disc in {CONFIG}"
        if need in ("movies", "materials", "vendor", "translation") and not folder(need):
            return f"no {need} folder in {CONFIG}"
        if need == "rtx" and not any("GeForce RTX" in g for g in gpus()[0]):
            return "no GeForce RTX for NVIDIA DLSS"
        # a player's save sent with an issue: in out/test/saves, never in the repository
        if need.startswith("save:") and not (REPO / "out" / "test" / "saves" / need[5:]).is_dir():
            return f"no save {need[5:]} in out/test/saves"
    return None


def cvtest_args():
    """what every cvtest run of the suite is given: the dev build it plays (--build), always named"""
    return ["--build", str(dev_build())]


def command(test):
    """the test's command line: a scenario's (cvtest.py) with the build it plays"""
    return test["cmd"] + (cvtest_args() if test.get("scenario") else [])


# Linux's sound: in WSL the VM stops when nothing runs in it and starts again with the next wsl call, and WSLg's sound
# server (its socket, PULSE_SERVER unix:/mnt/wslg/PulseServer) comes some seconds after the start: a game started
# before it plays with no sound. A run waits for it before its first test, SOUND_WAIT seconds at most
SOUND_WAIT = 60


def sound_socket():
    """the sound server's socket a Linux run plays through (PULSE_SERVER's unix: path, else WSLg's), or None"""
    v = os.environ.get("PULSE_SERVER", "")
    if v.startswith("unix:"):
        return Path(v[5:])
    return Path("/mnt/wslg/PulseServer") if Path("/mnt/wslg").is_dir() else None


def wait_sound(sock, timeout, poll=0.5):
    """whether the socket is there, waited for up to timeout seconds"""
    end = time.monotonic() + timeout
    while not sock.exists():
        if time.monotonic() >= end:
            return False
        time.sleep(poll)
    return True


def sound_problem():
    """on Linux, why a run has no real sound (None when it has one): the dummy driver asked for, or the sound server's
    socket that did not come"""
    if not LINUX:
        return None
    if os.environ.get("SDL_AUDIODRIVER") == "dummy":
        return "SDL_AUDIODRIVER=dummy, no real sound"
    sock = sound_socket()
    if sock is not None and not wait_sound(sock, SOUND_WAIT):
        return f"no sound server: {sock} did not come within {SOUND_WAIT} s"
    return None


def without_sound(chosen, why):
    """the results of the tests about sound (area audio) on a run with no real sound: failed, for that reason, unplayed"""
    return {t["name"]: {"result": "failed", "why": f"environment: {why}", "seconds": 0, "played": "not played"}
            for t in chosen if "audio" in t["areas"]}


def run_test(test, folder):
    """the test's result: passed, failed or skipped, why, its seconds and its report"""
    if test.get("broken"):
        return {"result": "failed", "why": test["broken"], "seconds": 0}
    missing = lacks(test)
    if missing:
        return {"result": "skipped", "why": missing, "seconds": 0}
    if test["before"]:
        test["before"]()
    log = folder / f"{test['name']}.log"
    started = time.time()
    with open(log, "w", encoding="utf-8", errors="replace") as f:
        code = subprocess.run(PY + command(test), stdout=f, stderr=subprocess.STDOUT, cwd=REPO,
                              env=dict(os.environ, **test["env"])).returncode
    text = log.read_text(encoding="utf-8", errors="replace")
    seconds = round(time.time() - started)
    report = next((m.group(1).strip() for m in re.finditer(r"(?m)^(?:\S+: |passed: |FAILED: )(\S*out[\\/]test[\\/]\S+)", text)), "")
    if re.search(r"(?m)^\S+: skipped", text):
        return {"result": "skipped", "why": text.strip().splitlines()[-1], "seconds": seconds, "log": str(log)}
    last = [l for l in text.splitlines() if l.strip()][-3:]
    retried = re.search(r"(\d+) click retr", text)  # cvtest's last line: clicks it played again
    return {"result": "passed" if code == 0 else "failed", "why": "" if code == 0 else " / ".join(last)[-300:],
            "seconds": seconds, "log": str(log), "report": report, "retries": int(retried.group(1)) if retried else 0}


def run_session(name, members, folder):
    """a session's tests in one cvtest run (one alone runs alone); each's result as run_test gives it"""
    out, playing = {}, []
    for t in members:
        missing = lacks(t)
        if missing:
            out[t["name"]] = {"result": "skipped", "why": missing, "seconds": 0}
        else:
            playing.append(t)
    if len(playing) == 1:
        out[playing[0]["name"]] = run_test(playing[0], folder)
    elif playing:
        releases = {t["release"] for t in playing}
        assert len(releases) == 1, f"session {name}: tests of both releases"
        spec, got = folder / f"session-{name}.json", folder / f"session-{name}-results.json"
        spec.write_text(json.dumps({"name": name, "release": releases.pop(), "parts": [
            {"name": t["name"], "scenario": t["scenario"], "set": t["set"]} for t in playing]}, indent=1), encoding="utf-8")
        env = {}
        for t in playing:
            clash = {k for k, v in t["env"].items() if env.get(k, v) != v}
            assert not clash, f"session {name}: {t['name']} plays with another {', '.join(sorted(clash))}"
            env.update(t["env"])
            if t["before"]:
                t["before"]()
        log = folder / f"session-{name}.log"
        with open(log, "w", encoding="utf-8", errors="replace") as f:
            code = subprocess.run(PY + [str(HERE / "cvtest.py"), "--session", str(spec), "--results", str(got),
                                        *cvtest_args()],
                                  stdout=f, stderr=subprocess.STDOUT, cwd=REPO, env=dict(os.environ, **env)).returncode
        try:
            parts = json.loads(got.read_text(encoding="utf-8"))["parts"]
        except (OSError, ValueError, KeyError):
            parts = {}
        last = " / ".join([l for l in log.read_text(encoding="utf-8", errors="replace").splitlines() if l.strip()][-3:])
        for t in playing:
            r = parts.get(t["name"])
            out[t["name"]] = dict(r, log=str(log)) if r else {
                "result": "failed", "why": f"the session ended before it (code {code}): {last[-300:]}", "seconds": 0,
                "log": str(log)}
    return {t["name"]: dict(out[t["name"]], played=f"session {name}" if len(playing) > 1 else "alone")
            for t in members}


def plan(chosen, alone):
    """the chosen tests as they run: [(session name or None, [tests])], a session where its first chosen test is"""
    units, placed = [], set()
    for t in chosen:
        home = None if alone else next((s for s, names in SESSIONS.items() if t["name"] in names), None)
        if home is None:
            units.append((None, [t]))
        elif home not in placed:
            placed.add(home)
            names = SESSIONS[home]
            units.append((home, sorted((c for c in chosen if c["name"] in names), key=lambda c: names.index(c["name"]))))
    return units


def git(path, *args):
    r = subprocess.run(["git", "-C", str(path), *args], capture_output=True, text=True)
    return r.stdout.strip()


def commits():
    return {"port": git(REPO, "rev-parse", "HEAD"), "port_changes": bool(git(REPO, "status", "--porcelain", "-uno")),
            "sdk": git(SDK, "rev-parse", "HEAD"), "sdk_changes": bool(git(SDK, "status", "--porcelain", "-uno"))}


def sha256(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        while chunk := f.read(1 << 20):
            h.update(chunk)
    return h.hexdigest()


def inputs(at, names):
    """Identify the exact local build and release package a full run exercises."""
    pkg = package()
    if not at["port"] or not at["sdk"] or at["port_changes"] or at["sdk_changes"] or not pkg:
        return None
    exe, code = ("", ".so") if LINUX else (".exe", ".dll")
    files = [name + suffix for name in ("Castlevania", "CastlevaniaEU") for suffix in (exe, code)]
    files.append("CastlevaniaLauncher" + exe)
    build = dev_build()
    if not all((build / f).is_file() for f in files):
        return None
    settings = {k: v for k, v in os.environ.items() if k.startswith(("CV_", "XBE_", "VK_", "SDL_"))
                or k in ("PULSE_SERVER", "GALLIUM_DRIVER", "XDG_RUNTIME_DIR")}
    env_digest = hashlib.sha256(json.dumps(settings, sort_keys=True).encode()).hexdigest()
    return dict(at, platform=PLATFORM, package=sha256(pkg), package_file=str(pkg), tests=names,
                environment=env_digest, config=sha256(CONFIG) if CONFIG.is_file() else None, build=str(build),
                binaries={f: sha256(build / f) for f in files})


def prior_passes(folder, identity):
    """A completed full run's measured passes, with the original report and log paths."""
    previous = json.loads((folder / "full-results.json").read_text(encoding="utf-8"))
    if not identity or previous["inputs"] != identity:
        raise ValueError("the full run used different inputs")
    rows = previous["results"]
    if set(rows) != set(identity["tests"]):
        raise ValueError("the full run did not report every test")
    passed = {name: row for name, row in rows.items() if row["result"] == "passed" and Path(row["log"]).is_file()}
    cache_legs = set(CACHE_VERSIONS) & rows.keys()
    if cache_legs - passed.keys():  # replay the producer and both consumers on the same freshly emptied cache
        for name in cache_legs:
            passed.pop(name, None)
    return passed


def release_names(platform):
    """the release tier's tests on a platform (its smoke set and release rows there), without listing its cards"""
    saved = PLATFORM, LINUX, _GPUS
    globals().update(PLATFORM=platform, LINUX=platform == "linux", _GPUS=([], None))
    try:
        return [t["name"] for t in tests() if t["tier"] in ("smoke", "release")]
    finally:
        globals().update(PLATFORM=saved[0], LINUX=saved[1], _GPUS=saved[2])


WEEKLY_DAYS = 10  # a weekly run older than this is said loudly by --check
LANGUAGE_DAYS = 35  # a language's last full pass older than this (it comes every four weeks), too


def check():
    """whether both platforms passed the release run (the release tier and what changed since the last release) on the
    commits checked out, with the packages in out/release (or --packages); the weekly runs' age and result said, which
    a release does not wait for"""
    now = commits()
    ok = True
    if now["port_changes"] or now["sdk_changes"]:
        print("changes not committed: the suite has not run on them")
        ok = False
    base = git(REPO, "rev-parse", last_release())
    rel = Path(PACKAGES or REPO / "out" / "release")
    for platform in ("windows", "linux"):
        stamp = OUT / f"suite-{platform}-release.json"
        try:
            s = json.loads(stamp.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            print(f"{platform}: no release run passed ({stamp})")
            ok = False
            s = None
        if s is not None:
            problems = []
            if s["port"] != now["port"] or s["sdk"] != now["sdk"]:
                problems.append(f"ran on {s['port'][:7]} / SDK {s['sdk'][:7]}, not {now['port'][:7]} / {now['sdk'][:7]}")
            if s.get("tier") != "release" or not s.get("passed"):
                problems.append("not a release run that passed")
            if s.get("base") != base:
                problems.append(f"what changed was counted from {str(s.get('base'))[:7]}, not the last release {base[:7]}")
            missing = [n for n in release_names(platform) if n not in s.get("tests", [])]
            if missing:
                problems.append(f"the release tier's {', '.join(missing)} not in it")
            p = rel / package_name(platform)
            if not p.exists():
                problems.append(f"no {p.name}")
            elif s.get("package") != sha256(p):
                problems.append(f"{p.name} is not the one it tested")
            print(f"{platform}: {'; '.join(problems) if problems else 'the release run passed on ' + s['when']}")
            ok &= not problems
        weekly = OUT / f"suite-{platform}-weekly.json"
        try:
            w = json.loads(weekly.read_text(encoding="utf-8"))
            days = (time.time() - time.mktime(time.strptime(w["when"], "%Y-%m-%d %H:%M"))) / 86400
            c = w.get("counts", {})
            said = (f"{platform}: the weekly run of {w['when']} ({days:.0f} days ago, port {w['port'][:7]}): "
                    f"{c.get('passed', 0)} passed, {c.get('failed', 0)} failed, {c.get('skipped', 0)} skipped")
            if days > WEEKLY_DAYS or not w.get("passed"):
                said = "WARNING: " + said + (f"; OLDER THAN {WEEKLY_DAYS} DAYS" if days > WEEKLY_DAYS else "") + (
                    "; IT DID NOT PASS: " + ", ".join(k for k, v in w.get("results", {}).items() if v != "passed")[:400]
                    if not w.get("passed") else "")
            print(said)
        except (OSError, ValueError, KeyError):
            print(f"WARNING: {platform}: no weekly run recorded ({weekly})")
        # each rotated language's last full weekly pass (one a week: each should come every four weeks)
        try:
            history = json.loads((OUT / f"suite-{platform}-languages.json").read_text(encoding="utf-8"))
        except (OSError, ValueError):
            history = {}
        ages = []
        for code in ROTATION:
            when = history.get(code)
            days = (time.time() - time.mktime(time.strptime(when, "%Y-%m-%d %H:%M"))) / 86400 if when else None
            ages.append(f"{LANGUAGE_NAMES[code]} " + (f"{days:.0f} days ago" if when else "never"))
            if days is None or days > LANGUAGE_DAYS:
                ages[-1] = ages[-1].upper()
        print(f"{platform}: each language's last full weekly pass: {', '.join(ages)}"
              + (f" (WARNING: over {LANGUAGE_DAYS} days, or never)" if any(a.isupper() for a in ages) else ""))
    print("ready to release" if ok else "not ready to release")
    return 0 if ok else 1


# --slot <folder>: the game slot other runs on this PC share (one game at a time): taken by an atomic mkdir with an
# owner.txt, held for a chunk of --chunk-minutes (30) of tests at most, given back between two of them and SLOT_GAP
# seconds left to the others before it is asked for again (tested every SLOT_POLL s); given back whatever happens
SLOT_GAP, SLOT_POLL = 30, 5


class Slot:
    def __init__(self, folder, minutes, what):
        self.folder, self.limit, self.what = Path(folder) if folder else None, minutes * 60, what
        self.since = self.released = None
        self.active = 0.0  # seconds held: the run's minutes without its waits

    def take(self):
        """held: now or after the others' turn"""
        if not self.folder or self.since is not None:
            return
        while True:
            if self.released is None or time.time() - self.released >= SLOT_GAP:
                try:
                    self.folder.mkdir()
                    break
                except FileExistsError:
                    pass
            time.sleep(SLOT_POLL)
        self.since = time.time()
        (self.folder / "owner.txt").write_text(f"suite.py {self.what}\n{time.strftime('%Y-%m-%d %H:%M:%S')}\n",
                                               encoding="utf-8")

    def due(self):
        """given back if its chunk is over (between two tests)"""
        if self.since is not None and time.time() - self.since >= self.limit:
            self.give()

    def give(self):
        if self.folder and self.since is not None:
            self.active += time.time() - self.since
            (self.folder / "owner.txt").unlink(missing_ok=True)
            try:
                self.folder.rmdir()
            except OSError:
                pass
            self.since, self.released = None, time.time()


def languages_record(played):
    """the date each rotated language last had a full weekly pass on this platform (out/test/suite-<platform>-
    languages.json), these ones now"""
    f = OUT / f"suite-{PLATFORM}-languages.json"
    try:
        history = json.loads(f.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        history = {}
    for code in played:
        history[code] = time.strftime("%Y-%m-%d %H:%M")
    f.write_text(json.dumps(history, indent=1), encoding="utf-8")


def main():
    # a test's why may hold what the console's code page has no letter for (a judge's words): written as "?" then
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(errors="replace")
    args = sys.argv[1:]
    # a word the suite does not know (--help, a mistyped flag) must not start a run: it prints the usage instead
    known = {"--quick", "--list", "--no-packages", "--alone", "--linux", "--check", "--all-cells", "--all-languages",
             "--no-rerun"}
    valued = {"--only", "--from", "--retry-failed", "--build", "--packages", "--linux-build", "--tier", "--area", "--since",
              "--slot", "--chunk-minutes"}
    i = 0
    while i < len(args):
        if args[i] in valued and i + 1 < len(args):
            i += 2
        elif args[i] == "--changed":  # its base is optional
            i += 2 if i + 1 < len(args) and not args[i + 1].startswith("--") else 1
        elif args[i] in known:
            i += 1
        else:
            print(__doc__.split("\n\n")[1] if args[i] in ("--help", "-h") else f"suite.py: unknown argument {args[i]!r}\n\n"
                  + __doc__.split("\n\n")[1])
            return 0 if args[i] in ("--help", "-h") else 2
    global BUILD, PACKAGES
    if "--build" in args:
        BUILD = Path(args[args.index("--build") + 1]).resolve()
        if not BUILD.is_dir():
            print(f"--build: no folder {BUILD}")
            return 2
    if "--packages" in args:
        PACKAGES = Path(args[args.index("--packages") + 1]).resolve()
    if "--all-cells" in args:  # its older name
        args.append("--all-languages")
    if "--check" in args:
        return check()
    all_tests = tests()
    chosen = all_tests
    tier = "release" if "--quick" in args else args[args.index("--tier") + 1] if "--tier" in args else None
    if tier:  # smoke, release (the smoke set in it) or weekly (all)
        if tier not in ("smoke", "release", "weekly"):
            print(f"--tier: smoke, release or weekly, not {tier!r}")
            return 2
        if "--area" in args or "--changed" in args:
            print("--tier is a run of its own: not with --area or --changed (the release tier has what changed)")
            return 2
        chosen = [t for t in chosen if tier == "weekly" or t["tier"] == "smoke" or t["tier"] == tier]
        print(f"the {tier} tier: {len(chosen)} tests")
        if tier == "release":  # and what changed since the last release (or --since), as --changed plays it
            base = args[args.index("--since") + 1] if "--since" in args else last_release()
            files, sdk = changed_files(base)
            print(f"with what changed since the last release ({git(REPO, 'rev-parse', '--short', base)}): "
                  f"{len(files)} files{', the SDK' if sdk else ''}")
            more = select(all_tests, (), files, sdk, all_cells="--all-languages" in args)
            chosen = [t for t in all_tests if t in chosen or t in more]
            print(f"the release run: {len(chosen)} tests")
    if "--area" in args or "--changed" in args:
        areas = [a for a in args[args.index("--area") + 1].split(",") if a] if "--area" in args else []
        unknown = [a for a in areas if a not in AREAS]
        if unknown:
            print(f"--area: no area {', '.join(unknown)}; the areas: {', '.join(AREAS)}")
            return 2
        files, sdk = (), False
        if "--changed" in args:
            k = args.index("--changed")
            base = args[k + 1] if k + 1 < len(args) and not args[k + 1].startswith("--") else last_release()
            files, sdk = changed_files(base)
            print(f"changed since {base} ({git(REPO, 'rev-parse', '--short', base)}), with the working tree: "
                  f"{len(files)} files{', the SDK' if sdk else ''}")
        chosen = select(chosen, areas, files, sdk, all_cells="--all-languages" in args)
    # the weekly run: USA, European English, PT-BR and the rows that play every week, and one of the four other
    # languages, by the ISO week (all four with --all-languages)
    weekly = tier in (None, "weekly") and not any(f in args for f in ("--area", "--changed", "--only", "--from"))
    played = list(ROTATION) if "--all-languages" in args else [week_language()]
    if weekly:
        if "--all-languages" in args:
            print("all four languages: German, French, Spanish, Italian")
        else:
            print(rotation_text())
            chosen = [t for t in chosen if language_of(t) in (None, played[0])]
    if "--list" in args:
        seconds = last_seconds()
        for t in chosen:
            why = "FAILS: " + t["broken"] if t.get("broken") else lacks(t) or ""
            print(f"{t['name']:24s} {t['tier']:7s} {','.join(t['areas']) or 'NO AREA':40s} {why}")
        known_s = [seconds[t["name"]] for t in chosen if t["name"] in seconds]
        print(f"{len(chosen)} tests" + (f"; {round(sum(known_s) / 60)} minutes measured for {len(known_s)} of them "
                                         "(the newest suite runs here)" if known_s else ""))
        return 0
    if "--only" in args:
        names = args[args.index("--only") + 1].split(",")
        chosen = [t for t in chosen if t["name"] in names]
    if "--from" in args:
        first = args[args.index("--from") + 1]
        chosen = chosen[next(i for i, t in enumerate(chosen) if t["name"] == first):]
    if "--no-packages" in args:
        chosen = [t for t in chosen if "package" not in t["needs"]]
    # the runs that leave a record: the release run (the release tier and what changed since the last release) and
    # the weekly one (every test); a run of some of them leaves none
    some = any(flag in args for flag in ("--only", "--from", "--no-packages", "--area", "--changed")) or (
        "--since" in args and git(REPO, "rev-parse", args[args.index("--since") + 1]) != git(REPO, "rev-parse",
                                                                                            last_release()))
    kind = None if some else "release" if tier == "release" else "weekly" if tier in (None, "weekly") else None
    at = commits()
    names = [t["name"] for t in chosen]
    identity = dict(inputs(at, names), tier=kind, base=git(REPO, "rev-parse", last_release())) if kind and inputs(
        at, names) else None
    results = {}
    retry = None
    if "--retry-failed" in args:
        if not kind or "--linux" in args:
            print("--retry-failed takes one platform and the whole release or weekly run's tests")
            return 2
        try:
            retry = Path(args[args.index("--retry-failed") + 1]).resolve()
            results = prior_passes(retry, identity)
        except (IndexError, KeyError, OSError, TypeError, ValueError) as e:
            print(f"cannot resume the full suite: {e}")
            return 2
    folder = OUT / f"suite-{time.strftime('%Y%m%d-%H%M%S')}-{PLATFORM}"
    folder.mkdir(parents=True)
    started = time.time()
    slot = Slot(args[args.index("--slot") + 1] if "--slot" in args else None,
                float(args[args.index("--chunk-minutes") + 1]) if "--chunk-minutes" in args else 30,
                f"{kind or 'some tests'} run on {PLATFORM}, {len(chosen)} tests")
    try:
        code = run_all(args, chosen, names, results, retry, folder, started, slot, kind, identity, at,
                       played if weekly else [])
    finally:
        slot.give()
    if "--linux" in args and not LINUX:
        code |= linux_half(args)
    return code


def run_all(args, chosen, names, results, retry, folder, started, slot, kind, identity, at, played):
    """the chosen tests played (the slot taken for each chunk), a weekly run's failures played again alone once, the
    summary and the records written; the exit code"""
    print(f"suite on {PLATFORM}: {len(chosen)} tests, {folder}")
    i = len(results)
    if retry:
        print(f"{i} passed previously in {retry}; retrying {len(chosen) - i}", flush=True)
    nosound = sound_problem()
    if nosound:  # said once; the tests about sound fail for it, never pass on no sound
        print(f"WARNING: {nosound}: the tests about sound fail, unplayed", flush=True)
        for name, r in without_sound([t for t in chosen if t["name"] not in results], nosound).items():
            i += 1
            results[name] = r
            print(f"  [{i}/{len(chosen)}] {name} ... failed: {r['why']}", flush=True)
    for session, members in plan([t for t in chosen if t["name"] not in results], "--alone" in args):
        slot.due()
        slot.take()
        if session and len(members) > 1:
            print(f"  session {session}: {', '.join(t['name'] for t in members)} ...", flush=True)
            got = run_session(session, members, folder)
        else:
            print(f"  [{i + 1}/{len(chosen)}] {members[0]['name']} ...", end="", flush=True)
            got = {members[0]["name"]: dict(run_test(members[0], folder), played="alone")}
        for name, r in got.items():
            i += 1
            results[name] = r
            line = f" {r['result']} ({r['seconds']} s){': ' + r['why'] if r['why'] else ''}"
            print(f"  [{i}/{len(chosen)}] {name} ...{line}" if session and len(members) > 1 else line, flush=True)
    # a weekly run's failures played again, each alone, once: failed twice, or flaked (passed alone)
    if kind == "weekly" and "--no-rerun" not in args:
        again = [t for t in chosen if results.get(t["name"], {}).get("result") == "failed"
                 and not results[t["name"]].get("why", "").startswith("environment:") and not t.get("broken")]
        if again:
            print(f"  played again alone: {', '.join(t['name'] for t in again)}", flush=True)
        for t in again:
            slot.due()
            slot.take()
            r = run_test(t, folder)
            results[t["name"]]["alone_again"] = r["result"]
            print(f"  {t['name']} alone again: {r['result']} ({r['seconds']} s)", flush=True)
    slot.give()
    passed = bool(results) and set(results) == set(names) and all(r["result"] == "passed" for r in results.values())
    wall = round((time.time() - started) / 60)
    active = round(slot.active / 60) if slot.folder else wall
    failed_twice = [n for n, r in results.items() if r["result"] == "failed" and r.get("alone_again") != "passed"]
    flaked = [n for n, r in results.items() if r["result"] == "failed" and r.get("alone_again") == "passed"]
    morning = (f"{kind or 'some'} run, {PLATFORM}: {active} minutes playing"
               + (f" ({wall} with the waits for the slot)" if active != wall else "")
               + (f"; languages: {', '.join(LANGUAGE_NAMES[c] for c in played)}, with USA, European English and PT-BR"
                  if played else "") + f". Failed: {', '.join(failed_twice) or 'none'}"
               + (f". Flaked (failed, then passed alone): {', '.join(flaked)}" if flaked else "") + ".")
    lines = [f"# Regression suite on {PLATFORM}: {'passed' if passed else 'not passed'}", "", f"**{morning}**", "",
             f"Port {at['port'][:7]}{' (with changes)' if at['port_changes'] else ''}, SDK {at['sdk'][:7]}"
             f"{' (with changes)' if at['sdk_changes'] else ''}, {time.strftime('%Y-%m-%d %H:%M')}, "
             f"{round((time.time() - started) / 60)} minutes.", ""]
    if retry:
        lines.extend([f"Passing tests carried forward from {retry}. Each result's log is in full-results.json.", ""])
    if nosound:
        lines.extend([f"**No real sound: {nosound}.** The tests about sound failed for it, unplayed.", ""])
    # click retries: clicks on the settings menu a test played again (cvtest warns of each): passed, but a dropped
    # click may be a defect, so they are counted apart
    lines.extend(["| test | result | seconds | click retries | played | alone again | why | report |",
                  "|---|---|---|---|---|---|---|---|"])
    for name, r in results.items():
        lines.append(f"| {name} | {'**' + r['result'] + '**' if r['result'] == 'failed' else r['result']} | "
                     f"{r['seconds']} | {r.get('retries') or ''} | {r.get('played', 'alone')} | "
                     f"{r.get('alone_again', '')} | {r['why'].replace('|', '/')} | {r.get('report', '')} |")
    (folder / "summary.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    counts = {k: sum(r["result"] == k for r in results.values()) for k in ("passed", "failed", "skipped")}
    retried = sum(r.get("retries") or 0 for r in results.values())
    print(f"suite on {PLATFORM}: {counts['passed']} passed, {counts['failed']} failed, {counts['skipped']} skipped"
          f"{f', {retried} click retries' if retried else ''}: {folder / 'summary.md'}")
    now = inputs(commits(), names)
    verified = identity is not None and now is not None and dict(now, tier=kind, base=identity["base"]) == identity
    if kind and verified:
        receipt = dict(inputs=identity, results=results, previous=str(retry) if retry else None)
        (folder / "full-results.json").write_text(json.dumps(receipt, indent=1), encoding="utf-8")
    # the release run's record when it passed with nothing skipped (--check needs both platforms'); the weekly run's
    # whatever its result (--check says its age and result, a release does not wait for it)
    if kind and verified and (passed or kind == "weekly"):
        stamp = dict(at, package=identity["package"], when=time.strftime("%Y-%m-%d %H:%M"), tier=kind,
                     base=identity["base"], tests=names, passed=passed, counts=counts, build=identity["build"],
                     minutes=active, wall_minutes=wall, languages=played, failed_twice=failed_twice, flaked=flaked,
                     results={k: v["result"] for k, v in results.items()}, report=str(folder))
        temp = folder / "record.tmp"
        temp.write_text(json.dumps(stamp, indent=1), encoding="utf-8")
        temp.replace(OUT / f"suite-{PLATFORM}-{kind}.json")
        if kind == "weekly":
            languages_record(played)
        print(f"the {kind} run {'passed' if passed else 'did not pass'}: out/test/suite-{PLATFORM}-{kind}.json")
    elif kind and passed:
        print("passed, but the build inputs were missing, dirty, or changed: no record for a release")
    print(morning)
    return 0 if passed else 1


def linux_half(args):
    """the same suite in WSL, as this PC's suite.json sets it up: --linux-build is its --build (a WSL path), the
    packages' folder the same one read through /mnt"""
    w = config().get("wsl", {})
    if not w.get("repo"):
        print(f"--linux: no \"wsl\" in {CONFIG}")
        return 1
    out, i = [], 0
    while i < len(args):
        a = args[i]
        if a == "--linux":
            i += 1
        elif a == "--build":  # this platform's
            i += 2
        elif a == "--linux-build":
            out += ["--build", args[i + 1]]
            i += 2
        elif a in ("--packages", "--slot"):
            out += [a, linux_path(str(Path(args[i + 1]).resolve()))]
            i += 2
        else:
            out.append(a)
            i += 1
    env = " ".join(f"{k}={v!r}" for k, v in w.get("env", {}).items())
    cmd = f"cd {w['repo']!r} && env {env} python3 -I tools/cvtest/suite.py {' '.join(repr(a) for a in out)}"
    print("suite on linux, in WSL:")
    return subprocess.run(["wsl.exe", "-d", w.get("distro", "Ubuntu"), "--", "bash", "-lc", cmd]).returncode


if __name__ == "__main__":
    sys.exit(main())
