r"""Gameplay tests: runs the built game in a test folder of its own (its own settings and saves, the play folder is not
touched), plays a scenario turn by turn through CV_PAD_LIVE (src/common/keyboard.cpp) and checks every step.

usage: python -I tools/cvtest/cvtest.py <scenario.json> [--build out/build/release] [--keep] [--judge[=<model>]]
                                        [--review=<model>|none] [--set <setting>=<value> ...]
                                        [--release eu]   the European release's executable (CastlevaniaEU)
       python -I tools/cvtest/cvtest.py --record <route> [--save <name>]    play, and keep it as routes/<route>.json
       python -I tools/cvtest/cvtest.py --make-route <telemetry.jsonl> <route>
       python -I tools/cvtest/cvtest.py --session <session.json> [--results <file>] [--keep]

A scenario is JSON:
  {"name": "...",
   "after": "<scenario>.json",            optional: that scenario's steps first (a path beside this one)
   "save": "<name>",                      optional: start from the saves a step kept with save_as
   "settings": {"display_mode": ...},     optional: castlevania.toml lines (windowed 960x540 by default, saved by this
                                          release: settings_version); a key set to null left out
   "env": {"CV_RUMBLE_TRACE": "1", ...},  optional: the game's environment besides (XBE_VIRTUAL_PAD=1: the presses go
                                          to a virtual controller the game reads through SDL, src/common/keyboard.cpp;
                                          {repo} in a value: this repository's folder)
   "fixture": {"<path>": "<file>", ...}, optional: a folder made for the run, those files of tools/cvtest at those
                                          paths in it (make_fixture: names a repository holds badly); {fixture} in an
                                          env value is that folder
   "platforms": ["linux"],                optional: where it runs (windows, linux); elsewhere it is skipped
   "folder": "<name>",                    optional: the game's folder in the run's (game by default): a name with
                                          accents, a player's install in such a folder
   "needs": ["textures"],                 optional: skipped without an HD texture pack in the textures folder the
                                          game finds (this repository's); "env:<VARIABLE>" without that folder named
                                          in the environment (CV_MOVIES, CV_TEXTURES, CV_VENDOR_DIR); "save:<name>"
                                          without that save in out/test/saves (a player's, sent with an issue: never
                                          in the repository)
   "vendor": true,                       optional: AMD FSR's and NVIDIA's libraries copied beside the game from
                                          CV_VENDOR_DIR (its DLLs and streamline folder), as the launcher downloads them
   "dump": "<va>:<bytes>,...",            optional: guest memory saved after every command; guest_bytes(va) reads it in an expect
   "telemetry": <frames>,                 optional: the state every that many frames, game/telemetry.jsonl
   "live": "late",                        optional: the live folder made only once the game has logged that no test
                                          drives it (its CV_PAD_LIVE folder not there at its start: keyboard.cpp
                                          Testing), so the game plays as a player's does, the tests' switches off,
                                          and is driven all the same (state tests.driven false)
   "watchdog": <seconds>,                 optional: the scenario's time in all (a monotonic clock from its first
                                          step): an until still waiting at it fails, as does a step it ends in
   "why": "<expression>",                 optional: every until's "why" (below) that has none of its own
   "perf": true,                          optional: the SDK's timings (XBE_PERF, a log line set each second): a
                                          step's own, those of the seconds it played, are its perf, in the report.
                                          Where timestamps are available, perf.gpu_ms and the gpu_* breakdown
                                          in results.json time GPU work per game frame, in milliseconds.
   "shader_cache": "<name>",              optional: compiled shaders kept in out/test/shader-cache/<name> for the
                                          next run with that name (a run's own, so cold, when left out)
   "judge": "gpt-6-luna",                optional: every screenshot judged (judge.py; a step's "judge": false
                                          skips it, true is gpt-6-luna): screen.judge has scene, defect and hector,
                                          and a likely rendering defect or a scene the game state disagrees with is
                                          a warning. A Codex model takes some 4 s a shot; "jev-latest" well under
                                          one, but it is the weaker judge, so it only screens
   "review": "gpt-6-luna",                optional: with Jev, the Codex model that looks again at a shot Jev
                                          flags, its answers then the step's (the default; false for none)
   "steps": [step, ...]}
A step plays one of
  "press": "<entries>"                    keyboard.cpp's syntax, "0:a,500:b:300" or frames "0f:lsu:60f"
  "until": "<expression>"                 plays "poll" (default "30f:wait") again until the expression holds, at most
                                          "timeout" seconds (default 60); "poll_by": [["<expression>", "<entries>"],
                                          ...] plays the first whose expression held after the last poll instead;
                                          the expressions see settings, shots and release as expects do, and prev
                                          is the state before the step; "why": "<expression>" (or the scenario's)
                                          is said with its value in the last state when it times out (where the
                                          game was instead); "stable": n, the polls in a row it must hold (a page
                                          settled: 1 by default)
  "sweep": {"maps": [m, ...]}             warps to every room of those maps (all when left out), from the room
                                          table the game wrote (rooms.json), and keeps a screenshot of each; a room
                                          that fails does not stop the sweep. "rooms": ["m.r", ...] warps to those
                                          instead, "hold": <frames> stands that long in each after (with "perf",
                                          the room's timings); "skip_inactive": true presses Start while Hector is
                                          not in play, for a movie a warp lands in
  "route": "<route>"                      walks routes/<route>.json from its first room: the bot (src/common/bot.cpp)
                                          through each room's points, pressing where the recording pressed and
                                          playing its menus where it played them, out by the way the recording
                                          left; enemies within "guard" (default 600, 0 for none) are fought on the
                                          way and story scenes skipped; "box_shots": true keeps a screenshot of
                                          each box that came up on the way (<step>_box-<n>.png); with it
                                          "box_find" (as "find") and "box_ask" (as "ask") are taken of each box
                                          shot: step.boxes lists them, [{n, where, frame, ui, find, ask}], ui the
                                          state's at the shot (the box's own text there when the game says it)
and may have
  "expect": ["<expression>", ...]         each must hold after the step
  "shot": "<name>"                        keeps the screenshot as <name>.png
  "save_as": "<name>"                     keeps the game's saves (hdd) for a later scenario's "save"
  "measure": {"<name>": [x0, y0, x1, y1]} the edge strength (sharpness) of those parts of the screenshot, as
                                          fractions of the window: screen.edges.<name>, the mean brightness step
                                          between neighbouring pixels (render scale and texture filtering move it)
  "luma": {"<name>": [x0, y0, x1, y1]}    the mean brightness (0 to 255) of those parts: screen.luma.<name>
  "tint": {"<name>": [x0, y0, x1, y1]}    how green those parts are, the mean of green less red's and blue's middle
                                          (-255 to 255): screen.tint.<name>
  "seams": {"<name>": [x0, y0, x1, y1]}   how far the strongest step between two columns there stands out of the
                                          median one: screen.seams.<name> (a straight seam, 70 and more; a continuous
                                          picture some 3)
  "differs": {"<name>": ["<shot>", x0, y0, x1, y1]}   the mean brightness difference (0 to 255) of those parts from
                                          the same parts of an earlier step's shot: screen.differs.<name> (the same
                                          picture 0)
  "find": {"<name>": {"box": [x0, y0, x1, y1], "min": [r, g, b], "max": [r, g, b], "lead": ["g", 30]}}   the
                                          pixels of those parts whose colour lies within min..max (each of red, green
                                          and blue, 0 to 255) and, with "lead", whose named channel is over each of the
                                          other two by that much: screen.find.<name> has their count n, their bounds x
                                          and y ([lo, hi] as fractions of the window, the outermost 2% of them left
                                          out) and middle cx, cy; None when there are none (a HUD piece found where it
                                          was drawn)
  "bars": {"<name>": {"shots": [...], "ref": "<shot>", "register": [x0, y0, x1, y1], "band": [y0, y1],
            "at": [x, ...], "sky": [[x0, x1], ...]}}   thin upright shapes (a grille's bars) over several shots of a
                                          scene held still (fractions of the window): each shot (this step's own
                                          among them) registered against ref by the edges in "register" (the shift,
                                          up to "search" 0.008 of the width, whose edges correlate best; under
                                          "min_corr" 0.5 the shot is not registered), then per bar at "at" the mean
                                          brightness step across its columns ("half" 0.003 either side) over that
                                          across the "sky" columns between the bars, in the rows of "band" (each plus
                                          a quarter step: no bar is 1); with "anchor": {"at": [x, ...], "search":
                                          0.04}, the bars and sky columns are first moved, up to "search", by the
                                          shift that puts those landmarks (strong upright edges that are not bars)
                                          on ref's strongest edges (the camera a little elsewhere):
                                          screen.bars.<name> has frames, registered, anchor (that move, pixels),
                                          frame (each shot's dx, dy, corr), bars (each bar's median over the shots),
                                          offsets (from each bar's place to its strongest column, "seek" 0.0024),
                                          contrast (their median) and low (the lowest); None without ref
  "column": {"<name>": {"band": [y0, y1], "inner": 4, "step": 25}}   the screen's last physical column (x = the
                                          capture's width - 1, nothing trimmed) against one "inner" console pixels in
                                          (w / 640 wide each), over the rows of "band" (fractions of the height): the
                                          inner column's row transitions (steps of "step" brightness levels or more,
                                          a run counted once) each looked for at the same row in the last column.
                                          screen.column.<name> has w, h, x, inner, rows (pixels), edges (the inner
                                          column's transitions), matched (those the last column has at the same row,
                                          same sign, half the size or more), own (the last column's transitions),
                                          shift (the rows its profile lies best moved by, None for a flat column),
                                          contrast (its brightness spread over the inner one's: 0 black or flat) and
                                          diff (their mean difference); None under 64 pixels
  "picture_edges": [x0,y0,x1,y1]          outer adjacent-column or row RGB difference relative to its 12 inner neighbours,
                                          on each side of the picture in pixels (x1, y1 exclusive), middle half only
  "samples": {"n": 5, "every": 2, "register": [x0, y0, x1, y1], "ref": "<shot>", "search": 0.008}   opt-in: the
                                          step's picture and n - 1 more, each after "0f:wait:<every>f" (or "play":
                                          the entries played between frames, a camera turned a little), each a frame
                                          presented after the one before (the state's frame), else the step fails, as
                                          for a capture missing, of another size or a box empty at that size. Every
                                          box measure of the step (measure, luma, tint, differs, column) is taken of
                                          each: screen.samples has n, frames ([{i, frame}], with "register" also each
                                          one's dx, dy and corr against ref's picture, or the step's first, as "bars"
                                          registers), boxes (each box in pixels) and the values by measure and name,
                                          a list in the frames' order (screen.samples.luma.<name>[i]); screen.luma,
                                          .edges, .tint and .differs are their medians (median() in expects), column
                                          the first's. The pictures are kept as "<shot>#<i>" (for differs, bars) and
                                          written as <step>_<shot>#<i>.png
  "click": "<control>" or [...]          clicks the in-game settings menu's controls first, by their names as it
                                          says where they are (CV_MENU_STATE, src/common/menu.cpp): made by the
                                          game as ImGui input (the live entry click=<control>), whatever window
                                          has the focus, a few frames apart; then the step's press plays
  "keys": "<key>[+<key>...]"              Linux: holds those keys (X11 names: F10, k, space, Left) while the step's
                                          press plays (the game reads the keyboard's state, which on Windows only a
                                          real key sets)
  "key_hold_ms": <ms>                    time from key-down to release for each menu_keys tap
  "menu_keys": ["<key>", ...]            keys tapped one after another for the settings menu's navigation (Up,
                                          Down, Left, Right, Return, Escape, F10) before the step's press, which
                                          lets the menu see them: on Windows as window messages (what ImGui reads;
                                          not the keyboard's state, which only a real key sets: F10 and Escape do
                                          nothing there), on Linux as keys of the run's own display; an until's
                                          "poll_keys" taps them before each poll
  "exits": <seconds>                      the step's press ends the game: it must end by itself within that time
                                          with exit code 0, and the settings file and the saves (hdd) must be byte
                                          for byte as they were when the step began (or at the step marked
                                          "files_kept": true before it); give it "capture": false, "state": false
  "settings_file": {"<key>": <value>}     changes the settings file first, as the launcher kept open beside the game
                                          does (null takes a key out); the game looks at it about twice a second
  "settings_text": "<text>"               the settings file's whole text first, as written (a broken one, say)
  "settings_mode": "readonly"             the settings file made read-only first ("writable" again)
  "settings_lock": true                   the settings file's writers' lock (the SDK's runtime/app/settings_file.h:
                                          a named mutex on Windows, the folder's flock on Linux) held by the test
                                          while the step plays, as another writer at work would hold it
  "ask": {"question": "...",              asks a Codex model (judge.py, gpt-6-luna) about the screenshot:
          "choices": {"<name>": "...", ...}}   screen.ask.answer is the choice's name, screen.ask.why its reason
                                          "shot" optionally names a saved picture to judge and "reference" a comparison picture.
                                          "warn_on" lists answers to flag as warnings in the report
  "note": "..."                           shown in the report
  "capture": false                        the step expects no screenshot (the window gone on purpose): without it a
                                          screenshot that could not be taken fails the step, as does a step that
                                          ends with no game state ("state": false where none is expected)
A scenario may also have "capture": false (every step's), and "clean_exit": true, a test about the game closing:
the game killed because it did not close by itself within 8 s, or an exit code other than 0, fails it (elsewhere a
warning in the report's end row). Clicks played again (a step with "click") are counted in the report.
Expressions are Python over the game state (src/common/telemetry.cpp) after the step: frame, map, room,
player.active, player.pos (x, y, z), player.yaw, player.hp, camera.heading, menu, modal, ...; prev is the state
before the step, screen has mean, std and flat (one colour) and, with a judge, judge.scene, judge.defect,
judge.hector and judge.by (the model; judge.first has Jev's answers a review replaced), step has fps, seconds and
saved (the game wrote a save during it), settings the run's settings (--set changes them), shots["<shot>"] the
screen of an earlier step with that shot (shots["a"].edges.floor < screen.edges.floor; its step's fps and seconds as
shots["a"].step.fps, the game state after it as shots["a"].state.frame), log the game's log lines
of the step (any("Rumble" in l for l in log)) and runlog those of the run so far, found(lines, pattern) the
lines a regular expression matches and total(lines, pattern) the sum of its first group's numbers over them
(total(runlog, r"(\d+) shaders compiled")), timed the step's lines with the game's seconds ([[seconds, text]]) and
when(timed, pattern) the seconds of the first that matches (None for none), return_state and armed_state (with
CV_TEST_TITLE_STATE=1, keyboard.cpp) the game state as Back + Start's return was accepted and as its hold reached a
second, saved the settings file as the game left it (saved.display_mode),
window the game window's size (window.w, window.h), settings_text the settings file's text as it is, menu_controls the names of the settings menu's controls as it
last drew them (a drop-down's choices while it is open: "aniso.4x" in menu_controls), menu_texts the words it drew
then (rows, sections, choices, notes, help, in the language it speaks: "Fog" in menu_texts), menu_places each
control's rectangle in the window's pixels and the menu's own as "menu" (x0, y0, x1, y1), and release "usa" or "eu". With
"shader_cache", cache.before is its folder's compiled shaders' files (their keys' names) as the game found them and
cache.now as they are at the check. With background preparation off, the difference is the number of shader files
compiled on demand. cache.platform is "windows" or "linux". cache.unchanged checks that every original shader
still has the same SHA-256. A field the game did not report is None.

Each step also fails when the game exits, a command does not finish in time, or the log has a new error or guest
trap. On Linux CV_WAYLAND=1 plays on a headless Weston of the run's own instead of its X display (SDL's Wayland
video): the steps go by the game state and log, as there are no screenshots there. The report (report.md, results.json, a screenshot per step) goes to out/test/<scenario>-<time>/.

--session plays scenarios that come after the same one (a new game) in one game, that one once and each of the
others after it in turn, each from the courtyard where a new game starts Hector, with its own report (run_session;
suite.py makes the session files): {"name": "...", "release": "eu" or null, "parts": [{"name": "<test>",
"scenario": "<scenario.json>", "set": {"<setting>": <value>}}, ...]}.

--record starts the game as for play (the play folder's settings, keyboard and controllers; a fresh new game, or
the saves of --save) with its state recorded (CV_TELEMETRY, src/common/telemetry.cpp). Once the game is closed the
recording becomes a route, a leg per room as played, and the game's saves become saves/<route>.
"""
import ctypes
import hashlib
import itertools
import json
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import time
import zlib
from pathlib import Path

# Linux runs the Linux build (from WSL too): on a virtual X display of its own (Xvfb), its windows found with xdotool
# and read with ImageMagick's import, so nothing shows on the desktop
LINUX = sys.platform.startswith("linux")
EXE = "" if LINUX else ".exe"     # an executable's file name ending
CODE = ".so" if LINUX else ".dll"  # the game code library's
if not LINUX:
    from ctypes import wintypes

REPO = Path(__file__).resolve().parents[2]
SAVES = REPO / "out" / "test" / "saves"
ROUTES = Path(__file__).resolve().parent / "routes"
ROUTE_BUTTONS = ("a", "b")  # presses a route keeps, outside fights: A jumps, B opens doors and starts save points
# (in a fight X and B attack, for 15 and 25 HP a hit: the bot fights there)
FIGHT_NEAR = 800  # an enemy this close: a fight, whose path and presses a route leaves to the guard
EXIT_BUTTONS = ("a", "b", "x", "y")  # pressed just before a room change: B opens doors
# settings_version: the file this release's, as the scenario sets it (an older release's would be migrated at the start,
# src/common/settings_version.h; "settings_version": null in a scenario's settings tests that)
DEFAULT_SETTINGS = {"display_mode": "windowed", "width": 960, "height": 540, "texture_pack": True,
                    "pause_on_focus_loss": False, "settings_version": 1}
# a frame at 60 fps, for how long a frame-timed command may take; CV_FRAME_MS for a slower renderer (WSL's llvmpipe)
FRAME_MS = int(os.environ.get("CV_FRAME_MS", "17"))

if not LINUX:
    user32 = ctypes.WinDLL("user32", use_last_error=True)
    gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)
    user32.SetProcessDPIAware()


# --- the game window ---------------------------------------------------------------------------------------------

if not LINUX:

    class PROCESSENTRY32W(ctypes.Structure):
        _fields_ = [("dwSize", wintypes.DWORD), ("cntUsage", wintypes.DWORD), ("th32ProcessID", wintypes.DWORD),
                    ("th32DefaultHeapID", ctypes.c_size_t), ("th32ModuleID", wintypes.DWORD), ("cntThreads", wintypes.DWORD),
                    ("th32ParentProcessID", wintypes.DWORD), ("pcPriClassBase", ctypes.c_long), ("dwFlags", wintypes.DWORD),
                    ("szExeFile", ctypes.c_wchar * 260)]


    def family(pid):
        """the process and those it started, and theirs: Castlevania.exe hands another release's game to its executable"""
        kernel32 = ctypes.WinDLL("kernel32")
        kernel32.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
        snap = kernel32.CreateToolhelp32Snapshot(0x2, 0)  # TH32CS_SNAPPROCESS
        parents = {}
        e = PROCESSENTRY32W()
        e.dwSize = ctypes.sizeof(e)
        ok = kernel32.Process32FirstW(snap, ctypes.byref(e))
        while ok:
            parents[e.th32ProcessID] = e.th32ParentProcessID
            ok = kernel32.Process32NextW(snap, ctypes.byref(e))
        kernel32.CloseHandle(snap)
        out, grew = {pid}, True
        while grew:
            grew = False
            for child, parent in parents.items():
                if parent in out and child not in out:
                    out.add(child)
                    grew = True
        return out


    def windows(pid):
        """the visible top level windows of the process and of those it started"""
        found = []
        pids = family(pid)

        @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
        def each(hwnd, _):
            owner = wintypes.DWORD()
            user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
            if owner.value in pids and user32.IsWindowVisible(hwnd):
                found.append(hwnd)
            return True

        user32.EnumWindows(each, 0)
        return found


    def find_window(pid):
        found = windows(pid)
        return found[0] if found else None


    def window_class(hwnd):
        buf = ctypes.create_unicode_buffer(256)
        user32.GetClassNameW(hwnd, buf, 256)
        return buf.value


    def dialog_text(hwnd):
        """a message box's text, from its static controls"""
        texts = []

        @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
        def each(child, _):
            if window_class(child) == "Static":
                buf = ctypes.create_unicode_buffer(2048)
                user32.GetWindowTextW(child, buf, 2048)
                if buf.value:
                    texts.append(buf.value)
            return True

        user32.EnumChildWindows(hwnd, each, 0)
        return " ".join(" ".join(texts).split())


    class BITMAPINFOHEADER(ctypes.Structure):
        _fields_ = [("biSize", wintypes.DWORD), ("biWidth", wintypes.LONG), ("biHeight", wintypes.LONG),
                    ("biPlanes", wintypes.WORD), ("biBitCount", wintypes.WORD), ("biCompression", wintypes.DWORD),
                    ("biSizeImage", wintypes.DWORD), ("biXPelsPerMeter", wintypes.LONG),
                    ("biYPelsPerMeter", wintypes.LONG), ("biClrUsed", wintypes.DWORD), ("biClrImportant", wintypes.DWORD)]


    def capture(hwnd):
        """the client area, drawn by the window itself (works behind other windows): width, height, BGRA rows"""
        r = wintypes.RECT()
        user32.GetClientRect(hwnd, ctypes.byref(r))
        w, h = r.right - r.left, r.bottom - r.top
        if w <= 0 or h <= 0:
            return None
        wdc = user32.GetDC(hwnd)
        dc = gdi32.CreateCompatibleDC(wdc)
        bmp = gdi32.CreateCompatibleBitmap(wdc, w, h)
        old = gdi32.SelectObject(dc, bmp)
        user32.PrintWindow(hwnd, dc, 3)  # PW_CLIENTONLY | PW_RENDERFULLCONTENT: what D3D presented
        info = BITMAPINFOHEADER(ctypes.sizeof(BITMAPINFOHEADER), w, -h, 1, 32, 0, 0, 0, 0, 0, 0)  # top-down
        buf = ctypes.create_string_buffer(w * h * 4)
        gdi32.GetDIBits(dc, bmp, 0, h, buf, ctypes.byref(info), 0)
        gdi32.SelectObject(dc, old)
        gdi32.DeleteObject(bmp)
        gdi32.DeleteDC(dc)
        user32.ReleaseDC(hwnd, wdc)
        return w, h, buf.raw

    def press_enter(hwnd):
        user32.PostMessageW(hwnd, 0x0100, 0x0D, 0)  # WM_KEYDOWN VK_RETURN

    def click_at(hwnd, x, y):
        """a left click in the client area, by window messages (never the real pointer); the three at once, so a
        mouse leave (the real pointer is elsewhere) comes after them"""
        lp = (y << 16) | (x & 0xFFFF)
        for msg, wp in ((0x0200, 0), (0x0201, 1), (0x0202, 0)):  # WM_MOUSEMOVE, WM_LBUTTONDOWN, WM_LBUTTONUP
            user32.PostMessageW(hwnd, msg, wp, lp)

    def keys(hwnd, names, down):
        return "keys need Linux: the game reads the keyboard's state, which on Windows only a real key sets"

    VKS = {"Up": 0x26, "Down": 0x28, "Left": 0x25, "Right": 0x27, "Return": 0x0D, "Escape": 0x1B, "F10": 0x79}

    def tap_keys(hwnd, names, hold_ms=0):
        """keys pressed and let go, by window messages: what ImGui's navigation reads (never the real keyboard)"""
        for name in names:
            if name not in VKS:
                return f"menu_keys: no key {name!r} ({', '.join(VKS)})"
            user32.PostMessageW(hwnd, 0x0100, VKS[name], 1)  # WM_KEYDOWN, a repeat count of 1
            if hold_ms:
                time.sleep(hold_ms / 1000)
            user32.PostMessageW(hwnd, 0x0101, VKS[name], 1 | 0xC0000000)  # WM_KEYUP
        return None

    def close_window(proc, hwnd):
        if hwnd:
            user32.PostMessageW(hwnd, 0x0010, 0, 0)  # WM_CLOSE

    class Started:
        """a process the game started, as Popen's: the game going back to its title starts itself again
        (src/common/keyboard.cpp TitleCombo, the SDK's kernel::Relaunch) and the first one exits"""
        def __init__(self, pid):
            kernel32 = ctypes.WinDLL("kernel32")
            kernel32.OpenProcess.restype = wintypes.HANDLE
            self.k, self.pid, self.returncode = kernel32, pid, None
            self.h = kernel32.OpenProcess(0x00100000 | 0x1000 | 0x0001, False, pid)  # SYNCHRONIZE, QUERY_LIMITED, TERMINATE

        def poll(self):
            if self.returncode is None and self.h:
                code = wintypes.DWORD()
                if self.k.GetExitCodeProcess(wintypes.HANDLE(self.h), ctypes.byref(code)) and code.value != 259:
                    self.returncode = code.value
            return self.returncode if self.h else 1

        def wait(self, timeout=None):
            if self.h and self.k.WaitForSingleObject(wintypes.HANDLE(self.h),
                                                     0xFFFFFFFF if timeout is None else int(timeout * 1000)) == 0x102:
                raise subprocess.TimeoutExpired("game", timeout)
            return self.poll()

        def kill(self):
            if self.h:
                self.k.TerminateProcess(wintypes.HANDLE(self.h), 1)

    def successor(pid):
        """the game the exited process pid started in its place, if it did"""
        kids = family(pid) - {pid}
        return min(kids) if kids else None


else:
    # Linux: a virtual display for the run, its windows by xdotool, their pictures by ImageMagick's import
    XVFB = None

    def display(ultrawide=False):
        """the run's own X display, started once on the first number from 90 no X server has, stopped with this
        process"""
        global XVFB
        if XVFB is None:
            import atexit
            n = next(i for i in range(90, 200) if not Path(f"/tmp/.X11-unix/X{i}").exists()
                     and not Path(f"/tmp/.X{i}-lock").exists())
            # X11 only captures the area on the virtual desktop. Leave room for the 3200-wide test window.
            size = "3840x1440x24" if ultrawide else "1920x1080x24"
            XVFB = subprocess.Popen(["Xvfb", f":{n}", "-screen", "0", size, "-nolisten", "tcp"],
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            atexit.register(XVFB.terminate)
            os.environ["DISPLAY"] = f":{n}"
            for _ in range(100):
                if subprocess.run(["xdotool", "getdisplaygeometry"], capture_output=True).returncode == 0:
                    break
                time.sleep(0.1)
        return os.environ["DISPLAY"]

    def family(pid):
        """the process and those it started, and theirs: Castlevania hands another release's game to its executable"""
        parents = {}
        for d in Path("/proc").iterdir():
            if d.name.isdigit():
                try:
                    parents[int(d.name)] = int((d / "stat").read_text().rsplit(")", 1)[1].split()[1])
                except (OSError, ValueError, IndexError):
                    pass
        out, grew = {pid}, True
        while grew:
            grew = False
            for child, parent in parents.items():
                if parent in out and child not in out:
                    out.add(child)
                    grew = True
        return out

    WESTON = None
    WAYLAND = os.environ.get("CV_WAYLAND", "") not in ("", "0")

    def wayland():
        """CV_WAYLAND: a headless Weston of the run's own, started once (its socket in a runtime folder of its
        own), stopped with this process: the environment the game takes it by"""
        global WESTON
        import atexit
        import tempfile
        if WESTON is None:
            run = tempfile.mkdtemp(prefix="cvtest-wl-")
            os.chmod(run, 0o700)
            WESTON = (subprocess.Popen(["weston", "--backend=headless", "--renderer=pixman", "--width=1280",
                                        "--height=720", "--socket=cvtest", "--idle-time=0"],
                                       env=dict(os.environ, XDG_RUNTIME_DIR=run), stdout=subprocess.DEVNULL,
                                       stderr=subprocess.DEVNULL), run)
            atexit.register(WESTON[0].terminate)
            for _ in range(100):
                if Path(run, "cvtest").exists():
                    break
                time.sleep(0.1)
        return {"XDG_RUNTIME_DIR": WESTON[1], "WAYLAND_DISPLAY": "cvtest", "SDL_VIDEO_DRIVER": "wayland"}

    def windows(pid):
        """the mapped top level windows of the process and of those it started"""
        if WAYLAND:  # none to find: the game is up once its log says so (Game.__init__)
            return []
        found = []
        for p in sorted(family(pid)):
            r = subprocess.run(["xdotool", "search", "--onlyvisible", "--pid", str(p)], capture_output=True, text=True)
            found += [int(w) for w in r.stdout.split()]
        return found

    def find_window(pid):
        found = windows(pid)
        return found[0] if found else None

    def geometry(win):
        r = subprocess.run(["xdotool", "getwindowgeometry", "--shell", str(win)], capture_output=True, text=True)
        g = dict(l.split("=", 1) for l in r.stdout.split() if "=" in l)
        return int(g.get("WIDTH", 0)), int(g.get("HEIGHT", 0))

    def window_class(win):
        """the first start's build window is a small one (runtime/linux/game_code.cpp), as Windows's GameCode class"""
        w, h = geometry(win)
        return "GameCode" if 0 < h < 300 else "game"

    def dialog_text(win):
        return None

    def capture(win):
        """the window as drawn: width, height, BGRA rows"""
        if WAYLAND:
            return None
        w, h = geometry(win)
        if w <= 0 or h <= 0:
            return None
        r = subprocess.run(["import", "-window", str(win), "-depth", "8", "bgra:-"], capture_output=True)
        if r.returncode or len(r.stdout) != w * h * 4:
            return None
        return w, h, r.stdout

    def press_enter(win):
        subprocess.run(["xdotool", "windowfocus", "--sync", str(win), "key", "Return"], capture_output=True)

    def click_at(win, x, y):
        """a left click in the window, with the run's own display's pointer; the window given the focus first (ImGui
        lets clicks by while the app has lost it)"""
        subprocess.run(["xdotool", "windowfocus", "--sync", str(win)], capture_output=True)
        subprocess.run(["xdotool", "mousemove", "--window", str(win), str(x), str(y), "click", "1"], capture_output=True)

    def keys(win, names, down):
        """keys held down (or let go) on the run's own display, the window given the focus first"""
        if down:
            subprocess.run(["xdotool", "windowfocus", "--sync", str(win)], capture_output=True)
        r = subprocess.run(["xdotool", "keydown" if down else "keyup", "--window", str(win)] + names.split("+"),
                           capture_output=True, text=True)
        return r.stderr.strip() or None

    def tap_keys(win, names, hold_ms=0):
        """keys pressed and let go one after another on the run's own display, the window given the focus first"""
        subprocess.run(["xdotool", "windowfocus", "--sync", str(win)], capture_output=True)
        if hold_ms:
            for name in names:
                for action in ("keydown", "keyup"):
                    subprocess.run(["xdotool", action, "--window", str(win), name], check=True)
                    if action == "keydown":
                        time.sleep(hold_ms / 1000)
            return None
        r = subprocess.run(["xdotool", "key", "--delay", "60", "--window", str(win)] + list(names),
                           capture_output=True, text=True)
        return r.stderr.strip() or None

    def successor(pid):
        return None  # execl: the same process starts the game again (runtime kernel::Relaunch)

    def close_window(proc, win):
        # SIGTERM: SDL's quit, the game ends as it does closed (runtime/linux/main.cpp); to another release's
        # executable it handed the game to as well
        import signal
        for pid in sorted(family(proc.pid), reverse=True):
            try:
                os.kill(pid, signal.SIGTERM)
            except OSError:
                pass


def write_png(path, w, h, bgra):
    rgb = bytearray(w * h * 3)
    rgb[0::3], rgb[1::3], rgb[2::3] = bgra[2::4], bgra[1::4], bgra[0::4]
    rows = b"".join(b"\0" + bytes(rgb[y * w * 3:(y + 1) * w * 3]) for y in range(h))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                           + chunk(b"IDAT", zlib.compress(rows, 6)) + chunk(b"IEND", b""))


# Bright-stroke occupancy in a five-column, seven-row grid, sampled from native chart glyphs.
CHART_DIGITS = {
    "/": (0x42231118, 0x42223110), "0": (0x19f9ce56e, 0x3bdbdef6e),
    "1": (0x7ce6318e6, 0x7cc6318e7, 0x7cc6339ee), "2": (0x7e666637e,), "3": (0x3b38e316e,),
    "4": (0x719f7b988,), "5": (0x1939dbc3f,), "6": (0x3353dbc4e,),
    "7": (0x10846237e, 0x18c46313f), "8": (0x3b79f7f6e,), "9": (0x19d8fef6e,),
}


def chart_counts(w, h, bgra):
    from itertools import groupby
    if (w, h) != (960, 540):
        return []
    def ink(x, y):
        i = (y * w + x) * 4
        channels = bgra[i:i+3]
        return min(channels) > 110 and max(channels) - min(channels) < 85

    lines = []
    for top, bottom in ((162, 194), (200, 231)):
        columns = [x for x in range(380, 470) if any(ink(x, y) for y in range(top, bottom))]
        # Spanish and Portuguese names can extend into this area. The counter ends at the fixed right margin.
        if not columns or columns[-1] < 463:
            lines.append("")
            continue
        start = next((i for i in range(len(columns)-1, 0, -1) if columns[i] - columns[i-1] > 5), 0)
        line = ""
        for _, group in groupby(enumerate(columns[start:]), lambda p: p[1] - p[0]):
            xs = [x for _, x in group]
            ys = [y for y in range(top, bottom) if any(ink(x, y) for x in xs)]
            if len(xs) < 2 or len(ys) < 8:
                continue
            mask = 0
            for gy in range(7):
                rows = [y for y in ys if (y - ys[0]) * 7 // (ys[-1] - ys[0] + 1) == gy]
                for gx in range(5):
                    cells = [ink(x, y) for y in rows for x in xs if (x - xs[0]) * 5 // len(xs) == gx]
                    if cells and sum(cells) * 2 >= len(cells):
                        mask |= 1 << (5 * gy + gx)
            distance, char = min(((mask ^ shape).bit_count(), char)
                                 for char, shapes in CHART_DIGITS.items() for shape in shapes)
            line += char if distance <= 7 else "?"
        lines.append(line)
    return lines


def screen_stats(w, h, bgra):
    """mean and spread of the brightness over about 20,000 pixels; flat is one colour (black, white, a fade)"""
    step = max(1, (w * h) // 20000)
    lum = [(bgra[i + 2] * 299 + bgra[i + 1] * 587 + bgra[i] * 114) / 1000 for i in range(0, w * h * 4, step * 4)]
    mean = sum(lum) / len(lum)
    std = (sum((v - mean) ** 2 for v in lum) / len(lum)) ** 0.5
    return {"mean": round(mean, 1), "std": round(std, 1), "flat": std < 3}


def edges(w, h, bgra, box):
    """the mean brightness step between neighbouring pixels in box (fractions of the window), right and down; rows
    skipped over a large box, to keep under about 100,000 pixels"""
    x0, y0, x1, y1 = (round(f * n) for f, n in zip(box, (w, h, w, h)))
    x0, y0, x1, y1 = max(0, x0), max(0, y0), min(w - 1, x1), min(h - 1, y1)
    if x1 <= x0 or y1 <= y0:
        return None
    every = max(1, (x1 - x0) * (y1 - y0) // 100000)

    def lum(x, y):
        i = (y * w + x) * 4
        return bgra[i + 2] * 299 + bgra[i + 1] * 587 + bgra[i] * 114

    total = count = 0
    for y in range(y0, y1, every):
        row = [lum(x, y) for x in range(x0, x1 + 1)]
        below = [lum(x, y + 1) for x in range(x0, x1)]
        for x in range(x1 - x0):
            total += abs(row[x + 1] - row[x]) + abs(below[x] - row[x])
            count += 2
    return round(total / count / 1000, 2)


def picture_edges(w, h, bgra, box):
    """Outer adjacent-line RGB difference divided by the median of the next 12, in the middle half of each edge."""
    left, top, right, bottom = box  # exclusive right and bottom, after the bars
    if not (0 <= left < right <= w and 0 <= top < bottom <= h and min(right - left, bottom - top) >= 16):
        return {}
    width, height = right - left, bottom - top
    rows = range(top + height // 4, bottom - height // 4)
    cols = range(left + width // 4, right - width // 4)

    def ratio(starts, stride):
        diffs = []
        for i in range(13):
            diff = 0
            for start in starts:
                a = start + i * stride
                diff += sum(abs(bgra[a + c] - bgra[a + stride + c]) for c in range(3))
            diffs.append(diff)
        reference = median(diffs[1:])
        return round(diffs[0] / reference, 3) if reference else None

    return {"left": ratio([(y * w + left) * 4 for y in rows], 4),
            "right": ratio([(y * w + right - 1) * 4 for y in rows], -4),
            "top": ratio([(top * w + x) * 4 for x in cols], 4 * w),
            "bottom": ratio([((bottom - 1) * w + x) * 4 for x in cols], -4 * w)}


def luma(w, h, bgra, box):
    """the mean brightness (0 to 255) in box, fractions of the window"""
    x0, y0, x1, y1 = (round(f * n) for f, n in zip(box, (w, h, w, h)))
    x0, y0, x1, y1 = max(0, x0), max(0, y0), min(w, x1), min(h, y1)
    if x1 <= x0 or y1 <= y0:
        return None
    every = max(1, (x1 - x0) * (y1 - y0) // 100000)
    total = count = 0
    for y in range(y0, y1, every):
        for x in range(x0, x1):
            i = (y * w + x) * 4
            total += bgra[i + 2] * 299 + bgra[i + 1] * 587 + bgra[i] * 114
            count += 1
    return round(total / count / 1000, 1)


def tint(w, h, bgra, box):
    """how green box is (fractions of the window): the mean of each pixel's green less the middle of its red and
    blue, -255 to 255 (a door's arrows' green light on it, src/common/widescreen.cpp kCloth)"""
    x0, y0, x1, y1 = (round(f * n) for f, n in zip(box, (w, h, w, h)))
    x0, y0, x1, y1 = max(0, x0), max(0, y0), min(w, x1), min(h, y1)
    if x1 <= x0 or y1 <= y0:
        return None
    every = max(1, (x1 - x0) * (y1 - y0) // 100000)
    total = count = 0
    for y in range(y0, y1, every):
        for x in range(x0, x1):
            i = (y * w + x) * 4
            total += 2 * bgra[i + 1] - bgra[i + 2] - bgra[i]
            count += 1
    return round(total / count / 2, 1)


def differs(w, h, bgra, other, box):
    """the mean brightness difference (0 to 255) in box, fractions of the window, between two screenshots of a size"""
    if other is None or other[:2] != (w, h):
        return None
    x0, y0, x1, y1 = (round(f * n) for f, n in zip(box, (w, h, w, h)))
    x0, y0, x1, y1 = max(0, x0), max(0, y0), min(w, x1), min(h, y1)
    if x1 <= x0 or y1 <= y0:
        return None
    every = max(1, (x1 - x0) * (y1 - y0) // 100000)
    b = other[2]
    total = count = 0
    for y in range(y0, y1, every):
        for x in range(x0, x1):
            i = (y * w + x) * 4
            total += abs((bgra[i + 2] - b[i + 2]) * 299 + (bgra[i + 1] - b[i + 1]) * 587 + (bgra[i] - b[i]) * 114)
            count += 1
    return round(total / count / 1000, 2)


def seams(w, h, bgra, box):
    """in box (fractions of the window), the brightness step between neighbouring columns: the strongest column's mean
    step over the median column's. A straight vertical seam (a card's edge, a smeared block's border) stands out of a
    continuous picture: a continuous sky some 3, a seam across it 70 and more"""
    x0, y0, x1, y1 = (round(f * n) for f, n in zip(box, (w, h, w, h)))
    x0, y0, x1, y1 = max(0, x0), max(0, y0), min(w, x1), min(h, y1)
    if x1 - x0 < 3 or y1 <= y0:
        return None
    every = max(1, (x1 - x0) * (y1 - y0) // 100000)
    steps = [0] * (x1 - x0 - 1)
    rows = 0
    for y in range(y0, y1, every):
        i = (y * w + x0) * 4
        row = [bgra[i + k + 2] * 299 + bgra[i + k + 1] * 587 + bgra[i + k] * 114 for k in range(0, (x1 - x0) * 4, 4)]
        for x in range(len(steps)):
            steps[x] += abs(row[x + 1] - row[x])
        rows += 1
    ordered = sorted(steps)
    median = max(ordered[len(ordered) // 2], rows * 500)  # half a brightness level a row at least: a flat box is 0
    return round(ordered[-1] / median, 2)


def find(w, h, bgra, spec):
    """the pixels in spec["box"] (fractions of the window) whose colour lies within spec["min"]..spec["max"] (red,
    green, blue) and, with spec["lead"] = [channel, by], whose channel ("r", "g" or "b") is over each of the other two
    by that much: their count, bounds (fractions, the outermost 2% of them on each side left out, so a stray pixel
    moves nothing) and middle; None for none"""
    x0, y0, x1, y1 = (round(f * n) for f, n in zip(spec["box"], (w, h, w, h)))
    x0, y0, x1, y1 = max(0, x0), max(0, y0), min(w, x1), min(h, y1)
    lo, hi = spec.get("min", (0, 0, 0)), spec.get("max", (255, 255, 255))
    lead, by = spec.get("lead", ("r", -255))
    lead = {"r": 2, "g": 1, "b": 0}[lead]
    others = [c for c in (0, 1, 2) if c != lead]
    xs, ys = [], []
    for y in range(y0, y1):
        for x in range(x0, x1):
            i = (y * w + x) * 4
            if (lo[0] <= bgra[i + 2] <= hi[0] and lo[1] <= bgra[i + 1] <= hi[1] and lo[2] <= bgra[i] <= hi[2] and
                    bgra[i + lead] - max(bgra[i + others[0]], bgra[i + others[1]]) >= by):
                xs.append(x)
                ys.append(y)
    if not xs:
        return None
    xs.sort()
    ys.sort()
    k = len(xs) // 50
    xl, xh, yl, yh = xs[k], xs[-1 - k] + 1, ys[k], ys[-1 - k] + 1
    return {"n": len(xs), "x": [round(xl / w, 4), round(xh / w, 4)], "y": [round(yl / h, 4), round(yh / h, 4)],
            "cx": round((xl + xh) / 2 / w, 4), "cy": round((yl + yh) / 2 / h, 4)}


def bar_rows(w, h, bgra, x0, y0, x1, y1):
    """brightness (0 to 255) of the pixels x0..x1-1, y0..y1-1, row by row"""
    rows = []
    for y in range(y0, y1):
        row = bgra[(y * w + x0) * 4:(y * w + x1) * 4]
        rows.append([(row[k + 2] * 299 + row[k + 1] * 587 + row[k] * 114) / 1000 for k in range(0, len(row), 4)])
    return rows


def bar_edges(rows):
    """the mean step to the right of each column over the rows, and the mean step down of each row"""
    cols = [0.0] * (len(rows[0]) - 1)
    down = []
    for j, r in enumerate(rows):
        for x in range(len(r) - 1):
            cols[x] += abs(r[x + 1] - r[x])
        if j + 1 < len(rows):
            down.append(sum(abs(a - b) for a, b in zip(rows[j + 1], r)) / len(r))
    return [c / len(rows) for c in cols], down


def bar_shift(ref, cur, search):
    """the shift of cur against ref (profiles) within +-search correlating them best (Pearson), and the correlation"""
    best = (-2.0, 0)
    for s in range(-search, search + 1):
        a, b = ref[max(0, -s):len(ref) - max(0, s)], cur[max(0, s):len(cur) - max(0, -s)]
        n = min(len(a), len(b))
        a, b = a[:n], b[:n]
        ma, mb = sum(a) / n, sum(b) / n
        va, vb = sum((x - ma) ** 2 for x in a) ** 0.5, sum((x - mb) ** 2 for x in b) ** 0.5
        c = sum((x - ma) * (y - mb) for x, y in zip(a, b)) / (va * vb) if va and vb else -1.0
        if c > best[0]:
            best = (c, s)
    return best


def bars(pictures, spec):
    """a step's "bars" (the scenario format above): thin upright shapes over shots of a still scene, each shot
    registered against spec["ref"] first; None without that picture"""
    ref = pictures.get(spec["ref"])
    if ref is None:
        return None
    w, h, _ = ref
    px = lambda f, n: int(round(f * n))
    rx0, ry0, rx1, ry1 = (px(f, n) for f, n in zip(spec["register"], (w, h, w, h)))
    search = max(1, px(spec.get("search", 0.008), w))
    rc, rr = bar_edges(bar_rows(*ref, rx0, ry0, rx1, ry1))
    b0, b1 = px(spec["band"][0], h), px(spec["band"][1], h)
    half, seek = px(spec.get("half", 0.003), w), px(spec.get("seek", 0.0024), w)
    sky = [(px(a, w), px(b, w)) for a, b in spec["sky"]]
    at = [px(x, w) for x in spec["at"]]
    ax = 0
    if spec.get("anchor"):  # the shift putting the landmarks on ref's strongest edges, over the mean between them
        marks, reach = [px(x, w) for x in spec["anchor"]["at"]], px(spec["anchor"].get("search", 0.04), w)
        lo = max(0, min(marks) - reach)
        g, _ = bar_edges(bar_rows(*ref, lo, b0, min(w, max(marks) + reach + 2), b1))
        col = lambda x: g[x - lo] if 0 <= x - lo < len(g) else 0.0

        def score(d):
            span = [col(c) for c in range(min(marks) + d, max(marks) + d + 1)]
            return sum(col(x + d) for x in marks) / len(marks) - sum(span) / len(span)
        ax = max(range(-reach, reach + 1), key=lambda d: (score(d), -abs(d)))
    at, sky = [x + ax for x in at], [(a + ax, b + ax) for a, b in sky]
    frames, per_bar, offsets = [], [[] for _ in at], [[] for _ in at]
    for name in spec["shots"]:
        pic = pictures.get(name)
        if pic is None or pic[:2] != (w, h):
            frames.append({"shot": name, "registered": False})
            continue
        cc, cr = bar_edges(bar_rows(*pic, rx0, ry0, rx1, ry1))
        (cx, dx), (cy, dy) = bar_shift(rc, cc, search), bar_shift(rr, cr, search)
        ok = min(cx, cy) >= spec.get("min_corr", 0.5)
        frames.append({"shot": name, "registered": ok, "dx": dx, "dy": dy, "corr": round(min(cx, cy), 3)})
        if not ok:
            continue
        lo = min([min(at) - half - seek] + [a for a, _ in sky]) + dx
        hi = max([max(at) + half + seek] + [b for _, b in sky]) + dx + 2
        g, _ = bar_edges(bar_rows(*pic, max(0, lo), max(0, b0 + dy), min(w, hi), min(h, b1 + dy)))
        step = lambda x: g[x - max(0, lo)] if 0 <= x - max(0, lo) < len(g) else 0.0
        between = [step(c + dx) for a, b in sky for c in range(a, b + 1)]
        floor = sum(between) / len(between)
        for i, x in enumerate(at):
            x += dx
            offsets[i].append(max(range(x - seek, x + seek + 1), key=step) - x)
            on = sum(step(c) for c in range(x - half, x + half + 1)) / (2 * half + 1)
            per_bar[i].append((on + 0.25) / (floor + 0.25))
    median = lambda v: sorted(v)[len(v) // 2] if len(v) % 2 else sum(sorted(v)[len(v) // 2 - 1:len(v) // 2 + 1]) / 2
    med = [round(median(v), 3) if v else None for v in per_bar]
    good = [m for m in med if m is not None]
    return {"frames": len(frames), "registered": sum(f["registered"] for f in frames), "anchor": ax, "frame": frames,
            "bars": med,
            "offsets": [median(v) if v else None for v in offsets],
            "contrast": round(median(good), 3) if good else None, "low": min(good) if good else None}


def haze_pixels(path):
    """Read an SDK render-target capture at guest pixel centres, in luma."""
    data = path.read_bytes()
    offset = struct.unpack_from("<I", data, 10)[0]
    w, h, planes, bits, compression = struct.unpack_from("<iiHHI", data, 18)
    if w <= 0 or h >= 0 or (planes, bits, compression) != (1, 32, 0):
        raise ValueError(f"unexpected target capture format in {path}")
    xs = [4 * ((2 * x + 1) * w // 1280) for x in range(640)]
    rows = []
    for y in range(480):
        start = offset + ((2 * y + 1) * -h // 960) * w * 4
        row = data[start:start + 4 * w]
        rows.append(bytes((row[x] + 6 * row[x + 1] + 3 * row[x + 2]) // 10 for x in xs))
    return rows


def haze_edges(folder):
    """Across a single batch of Big Bang quads, measure straight runs of foreign colour.
    The native refraction samples within eight guest pixels including the blur's taps."""
    peak = batches = changed = 0
    for trace in folder.glob("*/frame.txt"):
        draws = {int(line[:4]): line for line in trace.read_text().splitlines() if re.match(r"^\d{4} draw ", line)}
        pics = sorted(trace.parent.glob("[0-9]*.bmp"))
        for before, scene, after in zip(pics, pics[1:], pics[2:]):
            # Compare successive half-size copies. The full-size target captured before the
            # first copy can still hold the unresolved scene at the upscaler's input size.
            n = int(before.name[:4])
            if (before.name[5:] != after.name[5:] or int(scene.name[:4]) != n + 1 or int(after.name[:4]) != n + 3 or
                    not re.search(r"blend 1 302 303 .*t0 \w+ fmt 12 320x240 target", draws.get(n, "")) or
                    "640x480 target" not in draws.get(n + 2, "")):
                continue
            src, dst = haze_pixels(before), haze_pixels(after)
            batches += 1
            # Sample every fourth guest pixel. Six adjoining samples measure a 24-pixel
            # segment in either direction. Ignore ordinary detail already in the source.
            errors = []
            for y in range(8, 472, 4):
                row = []
                for x in range(8, 632, 4):
                    value = dst[y][x]
                    delta = abs(value - src[y][x])
                    excess = 0
                    if delta > 2:
                        changed += 1
                        neighborhood = [s[x-8:x+9] for s in src[y-8:y+9]]
                        excess = max(0, value - max(map(max, neighborhood)), min(map(min, neighborhood)) - value)
                    row.append(excess)
                errors.append(row)
            for line in itertools.chain(errors, zip(*errors)):
                rolling = sum(line[:6])
                peak = max(peak, rolling)
                for i in range(6, len(line)):
                    rolling += line[i] - line[i-6]
                    peak = max(peak, rolling)
    return {"batches": batches, "changed": changed, "edge": round(peak / 6, 2)}


def column(w, h, bgra, spec):
    """a step's "column": the screen's last physical column (x = w - 1, the capture's own width: nothing trimmed) against
    a column inside it, over the rows spec["band"] (fractions of the height). The inside column is spec["inner"]
    console pixels in (one w / 640 wide; 4: beyond a frame pass a console pixel short of the edge, inside a status bar
    that reaches it). The rows' transitions (steps of spec["step"] brightness levels or more, a run of them counted
    once, at its strongest) are found in the inside column, each looked for at the same row in the last column: the
    same sign, half its size or more. edges: the inside column's transitions; matched: those the last column has at
    the same row; own: the last column's own transitions; shift: the rows the last column's profile lies best moved by
    (a console pixel and a half each way, Pearson; None for a flat column); contrast: the last column's spread of
    brightness over the inside one's (0 for a black or flat column); diff: their mean difference. None for a picture
    under 64 pixels"""
    if w < 64 or h < 64:
        return None
    b0, b1 = max(0, int(round(spec["band"][0] * h))), min(h, int(round(spec["band"][1] * h)))
    x, xi = w - 1, w - 1 - max(2, -(-spec.get("inner", 4) * w // 640))
    lum = lambda x, y: (bgra[(y * w + x) * 4 + 2] * 299 + bgra[(y * w + x) * 4 + 1] * 587
                        + bgra[(y * w + x) * 4] * 114) / 1000
    p, q = [lum(xi, y) for y in range(b0, b1)], [lum(x, y) for y in range(b0, b1)]
    t = spec.get("step", 25)

    def transitions(v):
        steps = [v[k + 1] - v[k] for k in range(len(v) - 1)]
        found, k = [], 0
        while k < len(steps):
            if abs(steps[k]) < t:
                k += 1
                continue
            j = k
            while j + 1 < len(steps) and abs(steps[j + 1]) >= t and (steps[j + 1] > 0) == (steps[k] > 0):
                j += 1
            found.append(max(range(k, j + 1), key=lambda m: abs(steps[m])))
            k = j + 1
        return steps, found

    (ps, pt), (qs, qt) = transitions(p), transitions(q)
    mean = lambda v: sum(v) / len(v)
    sd = lambda v: (sum((a - mean(v)) ** 2 for a in v) / len(v)) ** 0.5
    shift = bar_shift(p, q, max(1, -(-3 * h // 960)))[1] if sd(p) > 0.5 and sd(q) > 0.5 else None
    return {"w": w, "h": h, "x": x, "inner": xi, "rows": [b0, b1], "edges": len(pt),
            "matched": sum(1 for k in pt if qs[k] * ps[k] > 0 and abs(qs[k]) >= abs(ps[k]) / 2), "own": len(qt),
            "shift": shift, "contrast": round(sd(q) / sd(p), 3) if sd(p) > 0.5 else None,
            "diff": round(mean([abs(a - b) for a, b in zip(p, q)]), 1)}


def median(values):
    """the middle of the values that are not None (the mean of the two middle ones of an even count); None for none"""
    v = sorted(x for x in values if x is not None)
    if not v:
        return None
    return v[len(v) // 2] if len(v) % 2 else (v[len(v) // 2 - 1] + v[len(v) // 2]) / 2


BOX_MEASURES = (("measure", "edges", edges), ("luma", "luma", luma), ("tint", "tint", tint))


def sample_shots(game, step, img, state, pictures, r):
    """a step's "samples" (opt-in): {"n": frames, "every": frames between them, "register": box, "ref": shot,
    "search": fraction, "play": entries}: the step's own picture and n - 1 more, each after "0f:wait:<every>f" (or
    the entries of "play") played, each a frame
    presented after the one before it (the state's frame, the swaps counted), else an error. Each sample's box
    measures (measure, luma, tint, differs, column) are kept by its index with its frame and its boxes in pixels; the
    step's own values (screen.edges, screen.luma, ...) become their medians over the samples (column: the first's).
    With "register", each sample's shift against ref's picture (the step's own first sample without it) over the box,
    as the bars step registers its shots (bar_edges, bar_shift): dx, dy, corr. The samples are kept as pictures
    "<shot>#<index>" for later steps (shot#0 the step's own)"""
    spec = step["samples"]
    taken = [(0, state.get("frame") if state else None, img)]
    for k in range(1, spec.get("n", 5)):
        st, _, err = game.play(spec.get("play") or f"0f:wait:{spec.get('every', 2)}f")
        if err:
            r["errors"].append(f"sample {k}: {err}")
            break
        taken.append((k, st.get("frame") if st else None, game.screen()))
    for line in game.new_log_lines():
        if "error: " in line or "guest trap" in line:
            r["errors"].append("log: " + line.strip())
    w, h, _ = img
    out = {"n": 0, "frames": []}
    values = {}
    ref = pictures.get(spec["ref"]) if spec.get("ref") else img
    reg = None
    if spec.get("register") and ref is not None and ref[:2] == (w, h):
        px = lambda f, n: int(round(f * n))
        box = [px(f, n) for f, n in zip(spec["register"], (w, h, w, h))]
        reg = (box, max(1, px(spec.get("search", 0.008), w)), bar_edges(bar_rows(*ref, *box)))
    elif spec.get("register"):
        r["errors"].append(f"samples: no picture {spec.get('ref')!r} of {w}x{h} to register against")
    last = None
    for k, frame, pic in taken:
        if pic is None or pic[:2] != (w, h):
            r["errors"].append(f"sample {k}: " + ("no screenshot" if pic is None else f"{pic[0]}x{pic[1]}, not {w}x{h}"))
            continue
        if frame is None or (last is not None and frame <= last):
            r["errors"].append(f"sample {k}: not a new presented frame (frame {frame} after {last})")
        last = frame if frame is not None else last
        row = {"i": k, "frame": frame}
        if reg:
            cc, cr = bar_edges(bar_rows(*pic, *reg[0]))
            (cx, dx), (cy, dy) = bar_shift(reg[2][0], cc, reg[1]), bar_shift(reg[2][1], cr, reg[1])
            row.update(dx=dx, dy=dy, corr=round(min(cx, cy), 3))
        out["frames"].append(row)
        if step.get("shot"):
            pictures[f"{step['shot']}#{k}"] = pic
        for key, name, fn in BOX_MEASURES:
            for b, box in (step.get(key) or {}).items():
                values.setdefault(name, {}).setdefault(b, []).append(fn(*pic, box))
        for b, v in (step.get("differs") or {}).items():
            values.setdefault("differs", {}).setdefault(b, []).append(differs(*pic, pictures.get(v[0]), v[1:]))
        for b, cs in (step.get("column") or {}).items():
            values.setdefault("column", {}).setdefault(b, []).append(column(*pic, cs))
    out["n"] = len(out["frames"])
    if out["n"] < spec.get("n", 5):
        r["errors"].append(f"samples: {out['n']} of {spec.get('n', 5)} frames measured")
    boxes = {}
    for key, _, _ in BOX_MEASURES + (("differs", None, None),):
        for b, box in (step.get(key) or {}).items():
            box = box[1:] if key == "differs" else box
            x0, y0, x1, y1 = (max(0, min(m, round(f * m))) for f, m in zip(box, (w, h, w, h)))
            boxes[b] = [x0, y0, x1, y1]
            if x1 <= x0 or y1 <= y0:
                r["errors"].append(f"samples: box {b} {box} is empty at {w}x{h}")
    out["boxes"] = boxes
    out.update(values)
    return out


# --- expressions over the state ---------------------------------------------------------------------------------

class View:
    """a JSON object as attributes; a missing one is None"""

    def __init__(self, d):
        self._d = d or {}

    def __getattr__(self, k):
        return view(self._d.get(k))

    def __contains__(self, k):  # a key's presence and its value by name too: 'menu' in menu_places, menu_places['menu']
        return k in self._d

    def __getitem__(self, k):
        return view(self._d[k])

    def __repr__(self):
        return json.dumps(self._d)


def view(v):
    """objects as Views, also inside lists, so `enemies[0].dist` reads"""
    if isinstance(v, dict):
        return View(v)
    if isinstance(v, list):
        return [view(x) for x in v]
    return v


def original_pictures(timed):
    pictures = [(int(m[1]), t) for t, line in timed
                if (m := re.match(r"cadence sample (\d+) 1 ", line))]
    if len(pictures) < 2:
        raise ValueError("missing original picture trace")
    return pictures


def cadence_gaps(timed):
    pictures = original_pictures(timed)
    return [b[0] - a[0] for a, b in zip(pictures, pictures[1:])]


def cadence_gpu_p95(timed):
    """95th percentile in ms between GPU completions of original pictures, before interpolation."""
    ends = [float(m[1]) for _, line in timed if (m := re.match(r"cadence gpu \d+ ([\d.]+)", line))]
    # GPU timestamps are read back several steps later. Allow for the ends of the test window.
    if len(ends) < max(20, len(original_pictures(timed)) - 8):
        raise ValueError("incomplete GPU picture trace")
    gaps = sorted(y - x for x, y in zip(ends, ends[1:]))
    if gaps[0] <= 0:
        raise ValueError("GPU timestamps out of order")
    return gaps[(95 * len(gaps) - 1) // 100]


def cadence_switches(timed):
    """Entries to and exits from stretches of half-rate originals lasting at least 250 ms."""
    pictures = original_pictures(timed)
    start = None
    switches = 0
    for (first, t0), (second, t1) in zip(pictures, pictures[1:]):
        if second - first >= 2:
            if start is None:
                start = t0
        elif start is not None:
            if t0 - start >= 0.25:
                switches += 1 + int(start != pictures[0][1])
            start = None
    if start is not None and pictures[-1][1] - start >= 0.25 and start != pictures[0][1]:
        switches += 1
    return switches


def holds(expr, state, prev, screen, step, settings=None, shots=None, extra=None):
    try:
        return bool(value(expr, state, prev, screen, step, settings, shots, extra)), None
    except Exception as e:  # a field the game did not report, usually
        return False, f"{type(e).__name__}: {e}"


# the scenario's shader cache ("shader_cache"): its folder, and its compiled shaders' files before the game started
SHADER_CACHE = {"dir": None, "before": [], "digests": {}}


def cache_files(folder):
    """a shader cache's compiled shaders: their files' names (each its key), sorted; [] for a folder not made yet (a
    cold cache), None for one that could not be listed (never taken for an empty cache: an expect on it fails)"""
    if not Path(folder).exists():
        return []
    try:
        return sorted(f.name for f in Path(folder).iterdir() if f.suffix == ".cso")
    except OSError:
        return None


def cache_digest(folder, name):
    return hashlib.sha256((Path(folder) / name).read_bytes()).digest()


def value(expr, state, prev, screen, step, settings=None, shots=None, extra=None):
    """the expression's value over the state and the rest as holds sees them (its exceptions raised)"""
    names = {k: view(v) for k, v in (state or {}).items()}
    if (folder := SHADER_CACHE["dir"]) and "cache" in expr:
        cache = {"before": SHADER_CACHE["before"], "now": cache_files(folder),
                 "platform": "linux" if LINUX else "windows"}
        if "cache.unchanged" in expr:
            cache["unchanged"] = all(name in cache["now"] and cache_digest(folder, name) == digest
                                     for name, digest in SHADER_CACHE["digests"].items())
        names["cache"] = View(cache)
    names.update(prev=View(prev), screen=View(screen), step=View(step), settings=View(settings),
                 shots={k: View(v) for k, v in (shots or {}).items()}, abs=abs, min=min, max=max, round=round, len=len,
                 any=any, all=all, int=int, float=float, str=str, zip=zip, sorted=sorted, median=median)
    names.update({k: view(v) for k, v in (extra or {}).items()})
    names.update(cadence_switches=cadence_switches, cadence_gaps=cadence_gaps, cadence_gpu_p95=cadence_gpu_p95,
                 when=lambda timed, pattern: next((t for t, l in timed if re.search(pattern, l)), None),
                 found=lambda lines, pattern: [l for l in lines if re.search(pattern, l)],
                 total=lambda lines, pattern: sum(float(m.group(1)) for m in (re.search(pattern, l) for l in lines) if m))
    # the names as globals: a generator's own scope sees those, not the locals
    return eval(expr, dict(names, __builtins__={}))


# --- the run ------------------------------------------------------------------------------------------------------

def command_ms(entries):
    """how long a command plays, in ms, frames counted at 60 fps"""
    end = 0
    for e in entries.replace("\n", ",").split(","):
        f = e.strip().split(":")
        if len(f) < 2 or not f[0]:
            continue
        k = FRAME_MS if f[0].endswith("f") else 1
        hold = int(f[2].rstrip("f")) * k if len(f) > 2 and f[2] else (9 * FRAME_MS if k > 1 else 150)
        end = max(end, int(f[0].rstrip("f")) * k + hold)
    return end


def saved_settings(folder):
    """the settings file as the game left it, its keys and values (strings, numbers, flags)"""
    out = {}
    try:
        text = (folder / "castlevania.toml").read_text(encoding="utf-8")
    except OSError:
        return out
    for line in text.splitlines():
        k, sep, v = line.partition("=")
        if not sep or line.lstrip().startswith("#"):
            continue
        v = v.strip()
        try:
            out[k.strip()] = json.loads(v.replace("'", '"')) if v[:1] in "'\"" else json.loads(v)
        except ValueError:
            out[k.strip()] = v
    return out


def settings_text(folder):
    """the settings file's text as it is (None when there is none)"""
    try:
        return (folder / "castlevania.toml").read_bytes().decode("utf-8", "replace")
    except OSError:
        return None


def settings_mode(folder, mode):
    """the settings file read-only ("readonly") or writable again ("writable")"""
    path = folder / "castlevania.toml"
    path.chmod(0o444 if mode == "readonly" else 0o644)


class SettingsLock:
    """the settings file's writers' lock (the SDK's runtime/app/settings_file.h Lock), held until release(): a named
    mutex by the file's full path in lower case on Windows, an flock of its folder on Linux"""

    def __init__(self, folder):
        self.fd = self.handle = None
        if LINUX:
            import fcntl
            self.fd = os.open(str(folder.resolve()), os.O_RDONLY)
            fcntl.flock(self.fd, fcntl.LOCK_EX)
            return
        h = 1469598103934665603
        data = str((folder / "castlevania.toml").resolve()).lower().encode("utf-16-le")
        for i in range(0, len(data), 2):
            h = ((h ^ (data[i] | data[i + 1] << 8)) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
        k32 = ctypes.WinDLL("kernel32", use_last_error=True)
        k32.CreateMutexW.restype = ctypes.c_void_p
        k32.CreateMutexW.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_wchar_p]
        k32.WaitForSingleObject.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
        k32.ReleaseMutex.argtypes = [ctypes.c_void_p]
        k32.CloseHandle.argtypes = [ctypes.c_void_p]
        self.k32 = k32
        self.handle = k32.CreateMutexW(None, 0, f"Local\\XbeSettings-{h:016x}")
        if not self.handle or k32.WaitForSingleObject(self.handle, 10000) not in (0, 0x80):
            raise RuntimeError("the settings file's lock could not be taken")

    def release(self):
        if self.fd is not None:
            os.close(self.fd)  # the flock goes with it
            self.fd = None
        if self.handle:
            self.k32.ReleaseMutex(self.handle)
            self.k32.CloseHandle(self.handle)
            self.handle = None


def change_settings_file(folder, changes):
    """the settings file with those keys changed (None: taken out), the rest as it is, as the launcher kept open
    beside the game changes it (the game's SettingsWatch, src/common/keyboard.cpp)"""
    path = folder / "castlevania.toml"
    lines = [line for line in path.read_text(encoding="utf-8").splitlines()
             if line.partition("=")[0].strip() not in changes]
    for k, v in changes.items():
        if v is not None:
            lines.append(f"{k} = {json.dumps(v) if isinstance(v, (str, list)) else str(v).lower()}")
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def exe_name(scenario):
    """the executable a scenario plays: "release": "eu" the European release's"""
    return "CastlevaniaEU" if scenario.get("release") == "eu" else "Castlevania"


def test_audio(env):
    """Keep automated runs quiet while the game still mixes and measures audio."""
    if "XBE_MUTE" in os.environ:
        env["XBE_MUTE"] = os.environ["XBE_MUTE"]
    elif os.environ.get("CV_TEST_SOUND") != "1":
        env["XBE_MUTE"] = "1"


class Game:
    def __init__(self, build, folder, scenario, installed=False, env=None):
        """installed: folder is a player's install (install.py), played where it is with env as the whole
        environment; its first start builds the game code behind a window of its own (the SDK's
        runtime/app/game_code.cpp), whose Start is pressed once it is ready"""
        self.folder = folder
        self.exe = exe_name(scenario)
        if not installed:
            folder.mkdir(parents=True)
            for f in (self.exe + EXE, self.exe + CODE):
                shutil.copy2(build / f, folder / f)  # dates kept: the exe takes a DLL that is not older than it
        settings = dict(DEFAULT_SETTINGS, **scenario.get("settings", {}))
        lines = [f"{k} = {json.dumps(v) if isinstance(v, str) else str(v).lower()}" for k, v in settings.items()
                 if v is not None]
        (folder / "castlevania.toml").write_text("\n".join(lines) + "\n")
        if scenario.get("save"):
            shutil.copytree(SAVES / scenario["save"], folder / "hdd")
        # "vendor": AMD's and NVIDIA's libraries beside the game, from CV_VENDOR_DIR (CV_FRAMEGEN_DIR too: its DLLs and
        # the streamline folder), as the launcher's Download puts them there; without it the game has none, as the
        # player's install before that download
        vendor = os.environ.get("CV_VENDOR_DIR") or os.environ.get("CV_FRAMEGEN_DIR")
        if scenario.get("vendor") and vendor and not installed:
            vendor = Path(vendor)
            for f in vendor.glob("*.dll"):
                shutil.copy2(f, folder / f.name)
            if (vendor / "streamline").is_dir():
                shutil.copytree(vendor / "streamline", folder / "streamline")
            # Linux: NVIDIA's DLSS SDK files in dlss, which the game builds its bridge to NVIDIA's NGX from, with the
            # compiler folder's ngx (the SDK's runtime/linux/dlss_vk.h)
            if LINUX and (vendor / "dlss").is_dir() and (build / "compiler" / "ngx").is_dir():
                shutil.copytree(vendor / "dlss", folder / "dlss")
                shutil.copytree(build / "compiler" / "ngx", folder / "compiler" / "ngx")
        self.live = folder / "live"
        late = scenario.get("live") == "late"  # made after the game's start (below)
        if not late:
            self.live.mkdir()
        if scenario.get("dump") and not late:  # "<va>:<bytes>,...": guest memory saved after each command
            (self.live / "dump.txt").write_text(scenario["dump"] + "\n")
        self.log = folder / "logs" / "castlevania.log"
        self.log_pos = 0
        env = dict(os.environ if env is None else env, CV_PAD_LIVE=str(self.live))
        env["XBE_NO_PADS"] = "1"  # a controller plugged into the PC left out: the run's presses alone
        env["XBE_BACKGROUND"] = "1"  # its windows behind the others, never taking the focus from whoever uses the PC
        test_audio(env)
        # {repo}: this repository; {fixture}: the run's fixture folder (make_fixture)
        env.update({k: v.replace("{repo}", str(REPO)).replace("{fixture}", str(folder.parent / "fixture"))
                    for k, v in scenario.get("env", {}).items()})
        self.menu_state = folder / "menu-state.json"  # where the settings menu's controls are (src/common/menu.cpp)
        env["CV_MENU_STATE"] = str(self.menu_state)
        if LINUX and WAYLAND:
            # on the run's own headless Weston
            env.pop("DISPLAY", None)
            env.update(wayland())
        elif LINUX:
            # on the run's own X display, never the desktop's (WSLg's Wayland, a session's)
            env["DISPLAY"] = display(scenario.get("ultrawide_display", False))
            env["SDL_VIDEO_DRIVER"] = "x11"
            env.pop("WAYLAND_DISPLAY", None)
        env.pop("CV_PAD_SCRIPT", None)
        if scenario.get("perf"):
            env["XBE_PERF"] = "1"
        if scenario.get("shader_cache"):
            cache = REPO / "out" / "test" / "shader-cache" / scenario["shader_cache"]
            env["XBE_SHADER_CACHE"] = str(cache)
            before = cache_files(cache)
            if before is None:
                raise RuntimeError(f"the shader cache {cache} could not be listed")
            SHADER_CACHE.update(dir=cache, before=before, digests={name: cache_digest(cache, name) for name in before})
        if scenario.get("telemetry"):  # the state every n frames, as a recording would have it
            env.update(CV_TELEMETRY=str(folder / "telemetry.jsonl"), CV_TELEMETRY_EVERY=str(scenario["telemetry"]))
        started = time.time()
        # an install is started as a player starts it, by Castlevania.exe, whatever the release
        self.proc = subprocess.Popen([str(folder / (("Castlevania" if installed else self.exe) + EXE))], cwd=folder,
                                     env=env)
        self.n = 0
        self.kept = None  # a step's "exits": the files kept as they were (kept_files)
        self.hwnd = None
        self.dialog = None  # a message box's text, shown instead of the game
        self.first_start = None  # seconds the game code took to build, when it was built
        deadline = started + (1800 if installed else 30)
        while not self.hwnd and not self.dialog and self.proc.poll() is None and time.time() < deadline:
            if LINUX and WAYLAND:  # up once the log says SDL's video is Wayland
                if self.log.exists() and "Video: wayland" in self.log.read_text(errors="replace"):
                    self.hwnd = "wayland"
                time.sleep(0.2)
                continue
            for h in windows(self.proc.pid):
                kind = window_class(h)
                if kind.endswith("GameCode"):  # building: Enter is Start once it is ready, nothing before
                    self.first_start = time.time() - started
                    press_enter(h)
                elif kind == "#32770":
                    self.dialog = dialog_text(h) or "a message box"
                elif kind in ("game", "Castlevania"):  # the game's own (app::kGame.name; not its Splash)
                    self.hwnd = h
                # another window its processes show (one of the first start's build tools) is not the game's: an
                # EU install once took one for it, 24 s into the build, and Start was never pressed
            time.sleep(0.5 if self.first_start is not None else 0.1)
        if late:  # once the game has said it plays as a player's (or a minute on: its state then says what it is)
            end = time.time() + 60
            while time.time() < end and self.proc.poll() is None and not (
                    self.log.exists() and "tests: no test drives this game" in self.log.read_text(errors="replace")):
                time.sleep(0.1)
            self.live.mkdir()
            if scenario.get("dump"):
                (self.live / "dump.txt").write_text(scenario["dump"] + "\n")

    def alive(self):
        if self.proc.poll() is None:
            return True
        # the game went back to its title: the process it started in its place is the game now
        nxt = successor(self.proc.pid)
        if nxt and self.proc.returncode == 0:
            self.proc, self.hwnd = Started(nxt), None
            return self.proc.poll() is None
        return False

    def screen(self):
        """the game window's picture; its window found again when it has another (the game started again)"""
        img = capture(self.hwnd) if self.hwnd else None
        if img is None and not (LINUX and WAYLAND):
            for h in windows(self.proc.pid):
                if window_class(h) in ("game", "Castlevania"):
                    self.hwnd = h
                    img = capture(h)
                    break
        return img

    def menu_controls(self):
        try:
            return list(json.loads(self.menu_state.read_text(encoding="utf-8"))["controls"])
        except (OSError, ValueError, KeyError):
            return []

    def menu_texts(self):
        try:
            return list(json.loads(self.menu_state.read_text(encoding="utf-8")).get("texts", []))
        except (OSError, ValueError):
            return []

    def menu_places(self):
        try:
            return dict(json.loads(self.menu_state.read_text(encoding="utf-8"))["controls"])
        except (OSError, ValueError, KeyError):
            return {}

    def menu_control(self, name, timeout=3.0):
        end = time.time() + timeout
        while time.time() < end:
            try:
                rect = json.loads(self.menu_state.read_text(encoding="utf-8"))["controls"].get(name)
                if rect:
                    return rect
            except (OSError, ValueError, KeyError):
                pass
            time.sleep(0.05)
        return None

    def click(self, name):
        """a click on the settings menu's control, made by the game (the live entry click=, src/common/menu.cpp) over
        the frames of a short command; an error when the menu does not have it"""
        if not self.menu_control(name):
            return f"the settings menu has no {name!r}"
        _, _, err = self.play(f"0:click={name},0f:wait:4f")
        return err

    def play(self, entries, limit=None):
        """one command; the state after it, its frames per second, or an error. limit (time.monotonic()): an until's
        time, past which (and the command's own length) it is not waited for longer"""
        self.n += 1
        tmp = self.live / "cmd.tmp"
        tmp.write_text("\n".join(e.strip() for e in entries.replace("\n", ",").split(",") if e.strip()) + "\n")
        os.replace(tmp, self.live / f"cmd-{self.n}.txt")
        done = self.live / f"done-{self.n}.txt"
        start = time.time()
        deadline = start + command_ms(entries) / 1000 + 30
        if limit is not None:
            deadline = min(deadline, start + max(0, limit - time.monotonic()) + late_grace(entries))
        while not done.exists():
            if not self.alive():
                return None, None, f"the game exited (code {self.proc.returncode})"
            if time.time() > deadline:
                return None, None, "the command did not finish in time (the game hangs or runs slowly)"
            time.sleep(0.02)
        seconds = time.time() - start
        state = json.loads((self.live / f"state-{self.n}.json").read_text())
        return state, seconds, None

    def new_log_lines(self):
        if not self.log.exists():
            return []
        with open(self.log, "rb") as f:
            f.seek(self.log_pos)
            data = f.read()
            self.log_pos = f.tell()
        return data.decode("utf-8", "replace").splitlines()

    def close(self):
        """closed as a player closes it; killed (self.killed) when it has not ended 8 s on. self.exit_code: its code,
        that of its end when it had ended before, None when it was killed"""
        self.killed, self.exit_code = False, None
        if not self.alive():
            self.exit_code = self.proc.poll()
            return
        while True:
            if not self.hwnd and not (LINUX and WAYLAND):
                self.hwnd = next((h for h in windows(self.proc.pid) if window_class(h) in ("game", "Castlevania")), None)
            close_window(self.proc, self.hwnd)
            try:
                self.exit_code = self.proc.wait(8)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.killed = True
                try:
                    self.proc.wait(5)
                except subprocess.TimeoutExpired:
                    return
            # A failing assertion can close the old window during handover.
            # Follow and close the successor before the suite releases the game slot.
            if not self.alive():
                return


# Jev's defect answers run high (tools/cvtest/bakeoff.py: 20 of 26 clean pictures over 0.5). Alone, a shot is called
# defective from JEV_DEFECT (41 of 44 right there, the colour swaps missed); screening for a review, from JEV_SCREEN,
# where it lets no defect by and sends 15 of 26 clean pictures on.
JEV_DEFECT = 0.93
JEV_SCREEN = 0.6


def judge_warnings(j, state, screen, cut=None):
    """what the judge saw that the step should hear of: a likely rendering defect (from cut, by default the
    judge's own), or a scene other than the one the game state says (when the state is sure: in play, the pause
    menu, a one-colour screen)"""
    if not j:
        return []
    out = []
    if j["defect"] >= (cut or (JEV_DEFECT if j["by"].startswith("jev") else 0.5)):
        out.append(f"{j['by']} sees a rendering defect ({j['defect']:.2f}" + (f": {j['what']})" if j.get("what") else ")"))
    p = state.get("player") or {}
    said = ("blank" if screen.get("flat") else "pause_menu" if state.get("menu") else
            None if state.get("modal") or state.get("cutscene") or state.get("loading")
            or (state.get("camera") or {}).get("special") else "gameplay" if p.get("active") and p.get("pos") else None)
    if said and j["scene"] != said and j.get("scene_p", {}).get(j["scene"], 1) >= 0.8:
        out.append(f"{j['by']} sees {j['scene']} where the game state says {said}")
    return out


def late_grace(entries):
    """how long past an until's time a poll sent before it may still come back: its command's own length and a second"""
    return command_ms(entries) / 1000 + 1


def poll_until(game, expr, timeout, poll, poll_by, state, settings=None, shots=None, extra=None, why=None,
               deadline=None, stable=1, keys=None):
    """plays poll (or the poll_by entries whose expression holds) until expr holds; the state, seconds, an error.
    The expressions see the state after each poll, prev (the state before the first), and as a step's expects do,
    settings, shots (the run's shots so far) and extra (release). A timeout's error says why's value in the last
    state (where the game was instead: its screen, say); deadline (time.monotonic()) is the scenario's watchdog,
    which ends the wait first when it comes before the timeout. stable: the polls in a row expr must hold after
    (a page settled, not one passed through). The time is looked at before each poll is sent and when its state
    comes: a state that holds but came back past the time (and its command's own length) is late, and fails. keys:
    tapped for the settings menu before each poll (tap_keys, a step's "poll_keys")"""
    limit = time.monotonic() + timeout
    watchdog = deadline is not None and deadline < limit
    limit = min(limit, deadline) if deadline is not None else limit
    seconds, prev, run = 0, state, 0

    def held(e, st):
        more = extra
        if "menu_" in e:  # the settings menu as it last drew, read again at each poll (quit-pad)
            more = dict(extra or {}, menu_controls=game.menu_controls(), menu_texts=game.menu_texts(),
                        menu_places=game.menu_places())
        return holds(e, st, prev, {}, {}, settings, shots, more)[0]
    while True:
        entries = poll or "30f:wait"
        for when, then in poll_by:
            if state and held(when, state):
                entries = then
                break
        err = tap_keys(game.hwnd, keys) if keys else None
        if err:
            return state, seconds, err
        state, s, err = game.play(entries, limit=limit)
        seconds += s or 0
        late = time.monotonic() > limit + late_grace(entries)
        run = run + 1 if not err and held(expr, state) else 0
        if err or (run >= stable and not late):
            return state, seconds, err
        if late or time.monotonic() > limit:
            said = " (it held only after the time had run out)" if run >= stable else ""
            if why:
                try:
                    said = f" ({why}: {value(why, state, prev, {}, {}, settings, shots, extra)!r})"
                except Exception as e:
                    said = f" ({why}: {type(e).__name__}: {e})"
            if watchdog:
                return state, seconds, f"watchdog: the scenario's time ran out waiting until {expr!r}{said}"
            return state, seconds, f"until {expr!r} did not hold within {timeout} s{said}"


SKIP_SCENES = [["cutscene", "0:start,45f:wait"], ["menu", "0:b,30f:wait"]]


def sweep_steps(game, spec):
    """a warp, a wait and a screenshot for each room in the game's room table (or those spec picks), and a stand
    in each when it asks for one"""
    table = json.loads((game.live / "rooms.json").read_text()) if (game.live / "rooms.json").exists() else []
    maps = set(spec.get("maps") or [g["map"] for g in table])
    rooms = [tuple(int(v) for v in r.split(".")) for r in spec.get("rooms", [])]
    out = []
    for m, room in rooms or [(g["map"], room) for g in table if g["map"] in maps for room in g["rooms"]]:
        out.append({"press": f"0:warp={m}.{room},10f:wait:20f", "note": f"warp {m}.{room}", "stop_on_fail": False})
        # a story scene the room starts is skipped with Start, a menu that opens instead is closed
        # "skip_inactive": a movie the warp landed in (no cutscene flag, Hector not in play) is skipped with Start too
        skip = SKIP_SCENES + ([["not player.active and not loading and not menu", "0:start,45f:wait"]]
                              if spec.get("skip_inactive") else [])
        out.append({"until": f"map == {m} and room == {room} and player.active and not cutscene and not loading "
                             f"and not menu", "timeout": spec.get("timeout", 30), "poll_by": skip,
                    "shot": f"room-{m}-{room}", "expect": ["not screen.flat"], "stop_on_fail": False,
                    "sweep_room": f"{m}.{room}"})
        if spec.get("hold"):
            out.append({"press": f"0f:wait:{spec['hold']}f", "shot": f"hold-{m}-{room}", "judge": False,
                        "expect": [f"map == {m} and room == {room}"], "stop_on_fail": False, "perf_room": f"{m}.{room}"})
    return out


PERF = [  # the SDK's perf lines (runtime/gpu/d3d12.cpp LogPerf), the figures kept of each
    (r"perf: ([\d.]+) fps ([\d.]+) ms/frame \| host ([\d.]+) \(draw ([\d.]+): .*compile ([\d.]+) pso ([\d.]+);"
     r".*present ([\d.]+) \[swap ([\d.]+) wait ([\d.]+)\]\) other ([\d.]+)",
     ("fps", "ms", "host", "draw", "compile", "pso", "present", "swap", "present_wait", "other")),
    (r"recording ([\d.]+) ms, waiting ([\d.]+) ms \(([\d.]+) waits: read-back ([\d.]+) resource ([\d.]+) fence "
     r"([\d.]+) flush ([\d.]+) copy ([\d.]+), next frame ([\d.]+)\)",
     ("recording", "waiting", "waits", "wait_readback", "wait_resource", "wait_fence", "wait_flush", "wait_copy",
      "wait_next_frame")),
    (r"per frame ([\d.]+) draws \(([\d.]+) raw\) ([\d.]+)k verts ([\d.]+) MB upload .*\| ([\d.]+) tex uploads "
     r"([\d.]+) MB, ([\d.]+) new tex, ([\d.]+) new targets, ([\d.]+) target uploads, ([\d.]+) shrinks, ([\d.]+) "
     r"read-backs ([\d.]+) late", ("draws", "raw_draws", "kverts", "upload_mb", "tex_uploads", "tex_mb", "new_tex",
                                   "new_targets", "target_uploads", "shrinks", "readbacks", "late")),
    # Older builds labelled the whole lighting interval "ambient occlusion" too. The later, narrow
    # interval is AO alone. The AA interval includes the copy or draw back into the game target.
    (r"perf: GPU per frame ([\d.]+) ms: 3D ([\d.]+), motion and depth ([\d.]+), "
     r"(?:ambient occlusion|lighting and occlusion) ([\d.]+), anti-aliasing ([\d.]+), after it \(UI, output\) ([\d.]+) "
     r"\| the ray tracing's parts: scene and guides [\d.]+ \(the scene built ([\d.]+), the guides ([\d.]+)\), "
     r"ambient occlusion ([\d.]+), bounce lighting ([\d.]+), reflections and water ([\d.]+), light shafts ([\d.]+)",
     ("gpu_ms", "gpu_3d", "gpu_motion_depth", "gpu_lighting", "gpu_aa", "gpu_output", "gpu_scene", "gpu_guides",
      "gpu_ao", "gpu_bounce", "gpu_reflections", "gpu_shafts")),
    (r"of those: AO filter ([\d.]+), AA writeback ([\d.]+)", ("gpu_ao_filter", "gpu_aa_writeback")),
]


def perf_of(lines):
    """the mean of each figure over a step's perf seconds, the first left out: the game stood still before the step
    and that second has the wait in it"""
    seconds = {}
    for pattern, names in PERF:
        found = [m for m in (re.search(pattern, line) for line in lines) if m][1:]
        for i, name in enumerate(names):
            if found:
                seconds[name] = round(sum(float(m.group(i + 1)) for m in found) / len(found), 2)
        seconds.setdefault("seconds", len(found))
    return seconds if seconds.get("seconds") else None


# --- routes -------------------------------------------------------------------------------------------------------

def in_menu(s):
    """a menu, a message box or the map screen (its own camera) is up"""
    return bool(s.get("menu") or s.get("modal") or (s.get("camera") or {}).get("special"))


def playing(s):
    p = s.get("player") or {}
    return bool(p.get("active") and p.get("pos") and not s.get("cutscene") and not s.get("loading") and not in_menu(s))


def simplify(pts, eps):
    """Ramer-Douglas-Peucker: the indices of the points that keep the path within eps of it (of each segment, so
    walking back the same way is kept too)"""
    keep, stack = {0, len(pts) - 1}, [(0, len(pts) - 1)]
    while stack:
        a, b = stack.pop()
        (ax, az), (bx, bz) = pts[a], pts[b]
        sx, sz = bx - ax, bz - az
        length2 = sx * sx + sz * sz or 1e-9
        far, at = 0, None
        for i in range(a + 1, b):
            x, z = pts[i]
            t = max(0.0, min(1.0, ((x - ax) * sx + (z - az) * sz) / length2))
            d = math.hypot(x - ax - t * sx, z - az - t * sz)
            if d > far:
                far, at = d, i
        if at is not None and far > eps:
            keep.add(at)
            stack += [(a, at), (at, b)]
    return sorted(keep)


def menu_macros(lines, presses):
    """the menus played through: {line index of the last play before one: (kind, entries)}, and the lines they took.
    A "menu" was opened by a press (Start, Back for the map), its entries timed from that press; a "box" came up by
    itself where Hector stood (a save point, an item, a hint), its entries timed from when it came up. A press still
    held when play goes on is cut there: it walks on rather than answers"""
    macros, taken, last_play, i = {}, set(), None, 0
    while i < len(lines):
        s = lines[i]
        if playing(s):
            last_play = i
        elif last_play is not None and in_menu(s):
            # the press that opened it came in the half second before (the pause menu is up ~16 frames after Start)
            near = itertools.takewhile(lambda j: lines[i]["frame"] - lines[j]["frame"] <= 30, range(i, -1, -1))
            opener = next((j for j in near if j in presses and j not in taken), None)
            start = i if opener is None else opener
            end = next((j for j in range(i, len(lines)) if playing(lines[j])), len(lines) - 1)
            f0, f1 = lines[start]["frame"], lines[end]["frame"]
            entries = [f"{lines[j]['frame'] - f0}f:{b}:{max(1, min(held, f1 - lines[j]['frame']))}f"
                       for j in range(start, end) for b, held in presses.get(j, [])]
            if entries:
                macros[last_play] = ("box" if opener is None else "menu", ",".join(entries))
                taken.update(range(start, end))
            i = end + 1
            continue
        i += 1
    return macros, taken


def make_route(lines):
    """recorded play (CV_TELEMETRY lines with "pad") as a route: a leg per room in the order played, each a list of
    points to walk through and where it walked out. A point is [x, z], [x, z, "a" or "b", frames] for a jump or B
    (doors, save points) there, [x, z, "menu" or "box", "<entries>"] for a menu played through there (menu_macros),
    [x, z, "fight", radius] where a fight that was won began; "exit_press" the buttons pressed as it walked out (B
    opens doors). Where an enemy was within FIGHT_NEAR the path keeps only where the fight began and ended, and no
    presses: the bot fights there (and its guard on the way)"""
    held_from, presses = {}, {}  # button: frame pressed; line index: [(button, frames held)]
    for i, s in enumerate(lines):
        for b in filter(None, s.get("pressed", "").split("+")):
            held_from[b] = (i, s["frame"])
        for b in filter(None, s.get("released", "").split("+")):
            if b in held_from:
                at, frame = held_from.pop(b)
                presses.setdefault(at, []).append((b, max(1, s["frame"] - frame)))
    macros, taken = menu_macros(lines, presses)
    legs = []
    for i, s in enumerate(lines):
        if not playing(s):
            continue
        if not legs or (legs[-1]["map"], legs[-1]["room"]) != (s["map"], s["room"]):
            legs.append({"map": s["map"], "room": s["room"], "samples": [], "enemies": 0, "frames": [s["frame"]] * 2})
        leg = legs[-1]
        leg["last"] = i
        x, _, z = s["player"]["pos"]
        fight = any(e.get("dist", 1e9) < FIGHT_NEAR for e in s.get("enemies") or [])
        press = None
        if i in macros:
            press = macros[i]
        elif not fight and i not in taken:
            press = next((p for p in presses.get(i, []) if p[0] in ROUTE_BUTTONS), None)
        leg["samples"].append([x, z, press, fight, i])
        leg["enemies"] = max(leg["enemies"], len(s.get("enemies") or []))
        leg["frames"][1] = s["frame"]
    exp = lambda i: (lines[min(i, len(lines) - 1)].get("player") or {}).get("exp") or 0
    route = {"legs": []}
    for n, leg in enumerate(legs):
        samples = leg.pop("samples")
        # a fight won (EXP up by its end, or a second after): fought there again, from where it began
        for k, smp in enumerate(samples):
            if smp[3] and (k == 0 or not samples[k - 1][3]) and not smp[2]:
                end = next((j for j in range(k, len(samples)) if not samples[j][3]), len(samples) - 1)
                if exp(samples[end][4] + 10) > exp(smp[4]):
                    smp[2] = ("fight", 1500)
        # a fight: its first and last sample, and any menu in it
        samples = [smp for k, smp in enumerate(samples) if not smp[3] or smp[2] or k in (0, len(samples) - 1)
                   or not samples[k - 1][3] or not samples[k + 1][3]]
        pts = [(x, z) for x, z, _, _, _ in samples]
        forced = [i for i, smp in enumerate(samples) if smp[2]]
        cuts = sorted({0, len(pts) - 1, *forced})
        idx = sorted({i for a, b in zip(cuts, cuts[1:]) for i in (a + j for j in simplify(pts[a:b + 1], 40))} | set(cuts))
        points, last = [], None
        for i in idx:
            x, z, press, _, _ = samples[i]
            if not press and last and math.hypot(x - last[0], z - last[1]) < 150 and i != len(pts) - 1:
                continue
            points.append([round(x), round(z)] + (list(press) if press else []))
            last = (x, z)
        leg["points"] = points
        last_line = leg.pop("last")
        if n + 1 < len(legs) and len(pts) > 1:  # walked out: on past the last point, the way the stick pushed
            ex, ez = pts[-1]
            dx, dz = stick_way(lines, last_line)
            if not dx and not dz:  # no stick: the way it was going
                back = next(((x, z) for x, z in reversed(pts) if math.hypot(ex - x, ez - z) >= 100), pts[0])
                dx, dz = ex - back[0], ez - back[1]
            d = math.hypot(dx, dz) or 1
            leg["exit"] = [round(ex + dx / d * 600), round(ez + dz / d * 600)]
            # a door opens with B: what was pressed in the half second before the room changed
            near = itertools.takewhile(lambda j: lines[last_line]["frame"] - lines[j]["frame"] <= 30,
                                       range(last_line, -1, -1))
            buttons = sorted({b for j in near for b, _ in presses.get(j, []) if b in EXIT_BUTTONS})
            if buttons:
                leg["exit_press"] = buttons
        route["legs"].append(leg)
    return route


def stick_way(lines, last):
    """where the left stick pushed Hector, across the floor, in the half second up to that line: (dx, dz), or (0, 0).
    A door in a wall is walked into, not along: the stick says so, the path (sliding along the wall) does not"""
    for s in itertools.takewhile(lambda t: lines[last]["frame"] - t["frame"] <= 30, reversed(lines[:last + 1])):
        pad, h = s.get("pad") or {}, (s.get("camera") or {}).get("heading")
        lx, ly = (pad.get("lx") or 0) / 32767, (pad.get("ly") or 0) / 32767
        if h is not None and math.hypot(lx, ly) > 0.5:  # forward (sin h, cos h), right (cos h, -sin h)
            return ly * math.sin(h) + lx * math.cos(h), ly * math.cos(h) - lx * math.sin(h)
    return 0.0, 0.0


def play_route(game, route, step, prev, box_shots=None, kept=None):
    """walks a route leg by leg: each point a command of its own (the game waits between commands, so Hector walks
    on), a jump where the recording jumped, its menus and boxes answered as it answered them, story scenes skipped,
    enemies within "guard" fought on the way"""
    guard = step.get("guard", 600)
    state, seconds, notes = prev, 0.0, []
    boxes = 0

    def play(entries):
        nonlocal state, seconds
        st, s, err = game.play(entries)
        seconds += s or 0
        if st:
            state = st
            if (st.get("player") or {}).get("hp") == 0:
                return "Hector died"
        return err

    def keep_box(where):
        """box_shots: the box once it is drawn (it opens over some frames)"""
        nonlocal boxes
        if not box_shots or play(os.environ.get("CV_BOX_WAIT", "45f") + ":wait") or not game.alive():
            return
        img = game.screen()
        if img:
            boxes += 1
            write_png(Path(f"{box_shots}-{boxes}.png"), *img)
            notes.append(f"{where}: box shot {boxes}")
            if kept is not None:  # box_find and box_ask: each box shot scored, in step.boxes
                box = {"n": boxes, "where": where, "frame": state.get("frame"), "ui": state.get("ui")}
                if step.get("box_find"):
                    box["find"] = {k: find(*img, spec) for k, spec in step["box_find"].items()}
                if step.get("box_ask"):
                    import judge  # beside this (play_steps put its folder on the path)
                    try:
                        box["ask"], _ = judge.ask(f"{box_shots}-{boxes}.png", step["box_ask"]["question"],
                                                  step["box_ask"]["choices"])
                    except Exception as e:  # an expect on the answer fails then, and says why
                        notes.append(f"{where}: box ask: {e}")
                kept.append(box)

    def answer(p, where):
        """a menu or box point: the box waited for (up to 2 s), then the presses as recorded"""
        kind, entries = p[2], p[3]
        if kind == "box" and not state.get("modal"):
            for _ in range(10):
                if play("12f:wait") or state.get("modal"):
                    break
            else:
                notes.append(f"{where}: the box did not come up (an item that did not drop?)")
                return None
        if kind == "box":
            keep_box(where)
        err = play(f"{entries},{command_ms(entries) // FRAME_MS + 30}f:wait")
        if not err and in_menu(state):
            notes.append(f"{where}: still in a menu after {entries!r}")
        return err

    def close_box(where):
        """a box the recording did not have: a level up's goes by itself in ~2 s, an item's closes with A"""
        notes.append(f"{where}: a box the recording did not have")
        if state.get("modal"):
            keep_box(where)
        for t in range(6):
            if not state.get("modal") or play(("60f:wait", "0:a,30f:wait", "0:b,30f:wait")[t % 3]):
                return

    legs = route["legs"]
    n = 0
    while n < len(legs):
        leg = legs[n]
        here = f"map == {leg['map']} and room == {leg['room']}"
        st, s, err = poll_until(game, f"{here} and player.active and not cutscene and not loading and not menu", 30,
                                None, SKIP_SCENES, state)
        seconds += s
        state = st or state
        if err:
            return state, seconds, f"leg {n + 1}: not playing in room {leg['map']}.{leg['room']} ({err})", notes
        targets = [(p, 60 if len(p) > 2 else 120) for p in leg["points"]]
        if leg.get("exit"):  # right to where the recording left from, then on the way it pushed
            targets[-1] = (targets[-1][0], 40)
            targets.append((leg["exit"], 30))
        press, left, k = None, False, 0
        while k < len(targets):
            p, radius = targets[k]
            where = f"leg {n + 1} point {k + 1} {p[:2]}"
            exit_ = bool(leg.get("exit")) and k == len(targets) - 1
            for attempt in range(6):
                pos = (state.get("player") or {}).get("pos") or [p[0], 0, p[1]]
                ms = 5000 + 3 * int(math.hypot(p[0] - pos[0], p[1] - pos[2])) + (20000 if guard else 0)
                entries = [f"0:walk={p[0]}/{p[1]}/{radius}:{ms}"] + ([f"0:guard={guard}"] if guard else [])
                if press and attempt == 0:
                    entries.append(f"0f:{press[0]}:{press[1]}f")
                if exit_:  # what opened the door, pressed every 20 frames while pushing into it
                    entries += [f"{t}f:{b}:8f" for b in leg.get("exit_press", []) for t in range(0, 200, 20)]
                err = play(",".join(entries))
                if err:
                    return state, seconds, f"{where}: {err}", notes
                result = ((state.get("bot") or {}).get("results") or ["?"])[0]
                if result == "room":
                    left = True
                    break
                if result == "modal":  # a box on the way: the recording's, when it came up about there
                    at = (state.get("player") or {}).get("pos") or pos
                    j = next((j for j in range(k, min(k + 4, len(targets))) if len(targets[j][0]) > 2
                              and targets[j][0][2] == "box"
                              and math.hypot(targets[j][0][0] - at[0], targets[j][0][1] - at[2]) < 400), None)
                    if j is not None:
                        k = j
                        p, where = targets[j][0], f"leg {n + 1} point {j + 1} {targets[j][0][:2]}"
                        break
                    close_box(where)
                    continue
                if result == "reached" and not exit_:
                    break
                if result == "stuck":
                    return state, seconds, f"{where}: stuck", notes
                if state.get("cutscene") or state.get("menu"):
                    play("0:start,45f:wait" if state.get("cutscene") else "0:b,30f:wait")
                    notes.append(f"{where}: a {'story scene' if state.get('cutscene') else 'menu'} on the way")
                    continue
                if exit_:  # reached the point past the exit, or timed out, in the same room
                    return state, seconds, f"leg {n + 1}: the exit at {p} did not lead out of the room", notes
            else:
                return state, seconds, f"{where}: not reached in 6 tries", notes
            if left:
                break
            kind = p[2] if len(p) > 2 else None
            press = p[2:4] if kind == "a" else None  # a jump: running, on the way to the next point
            if kind in ROUTE_BUTTONS and kind != "a":  # B and the like: standing, then a second for what it starts
                err = play(f"0f:{p[2]}:{p[3]}f,0f:wait:60f")
                if err:
                    return state, seconds, f"{where}: {p[2]}: {err}", notes
            if kind in ("menu", "box"):
                err = answer(p, where)
                if err:
                    return state, seconds, f"{where}: {kind} {p[3]!r}: {err}", notes
            if kind == "fight":  # the recording won a fight here: the enemies around fought until gone
                err = play(f"0:fight={p[3]}:60000")
                if err:
                    return state, seconds, f"{where}: fight: {err}", notes
                result = ((state.get("bot") or {}).get("results") or ["?"])[0]
                if result == "modal":  # the last hit's level up, say
                    close_box(where)
                elif result != "cleared":
                    notes.append(f"{where}: the fight ended {result}")
            if state.get("room") is not None and (state.get("map"), state.get("room")) != (leg["map"], leg["room"]):
                left = True  # a press there opened a door
                break
            k += 1
        if press and not left:  # a jump on the route's last point
            play(f"0f:{press[0]}:{press[1]}f,0f:wait:30f")
        if left:  # where did it go: the next leg's room, or the route lost
            st, s, err = poll_until(game, "player.active and not loading", 30, None, SKIP_SCENES, state)
            seconds += s
            state = st or state
            got = (state.get("map"), state.get("room"))
            nxt = next((j for j in range(n + 1, len(legs)) if (legs[j]["map"], legs[j]["room"]) == got), None)
            if nxt is None:
                return state, seconds, f"leg {n + 1}: walked into room {got[0]}.{got[1]}, not on the route", notes
            if nxt != n + 1:
                notes.append(f"leg {n + 1}: walked into room {got[0]}.{got[1]}, the route's leg {nxt + 1}")
            n = nxt
        else:
            n += 1
    return state, seconds, None, notes


def record(name, build, save):
    """the game as usual (the play folder's settings, the keyboard and controllers), its state recorded; once it is
    closed the recording becomes routes/<name>.json, and its saves saves/<name>"""
    out = REPO / "out" / "test" / f"record-{name}-{time.strftime('%Y%m%d-%H%M%S')}"
    folder = out / "game"
    folder.mkdir(parents=True)
    for f in ("Castlevania" + EXE, "Castlevania" + CODE):
        shutil.copy2(build / f, folder / f)
    if (build / "castlevania.toml").exists():
        shutil.copy2(build / "castlevania.toml", folder / "castlevania.toml")
    if save:
        shutil.copytree(SAVES / save, folder / "hdd")
    tel = out / "telemetry.jsonl"
    env = dict(os.environ, CV_TELEMETRY=str(tel), CV_TELEMETRY_EVERY="6")
    for k in ("CV_PAD_LIVE", "CV_PAD_SCRIPT", "XBE_BACKGROUND"):  # played by a person: in front, with the focus
        env.pop(k, None)
    print(f"recording {name}: play, then close the game ({out})")
    subprocess.run([str(folder / ("Castlevania" + EXE))], cwd=folder, env=env)
    if (folder / "hdd").exists():
        shutil.rmtree(SAVES / name, ignore_errors=True)
        shutil.copytree(folder / "hdd", SAVES / name)
    return save_route(tel, name)


def save_route(telemetry, name):
    lines = [json.loads(l) for l in Path(telemetry).read_text().splitlines() if l.strip()]
    route = make_route(lines)
    if not route["legs"]:
        print("nothing recorded in play")
        return False
    ROUTES.mkdir(exist_ok=True)
    legs = ",\n  ".join(json.dumps(l) for l in route["legs"])  # a leg a line
    (ROUTES / f"{name}.json").write_text(f'{{"recorded": "{time.strftime("%Y-%m-%d %H:%M")}",\n "legs": [\n  {legs}\n ]}}\n')
    rooms = " -> ".join(f"{l['map']}.{l['room']}" for l in route["legs"])
    points = sum(len(l["points"]) for l in route["legs"])
    print(f"routes/{name}.json: {len(route['legs'])} legs, {points} points, {rooms}")
    return True


def load(path):
    """a scenario with the steps of the ones it comes after"""
    scenario = json.loads(Path(path).read_text(encoding="utf-8"))
    expanded = []
    for step in scenario["steps"]:
        if "include" in step:
            expanded.extend(load(Path(path).parent / step["include"])["steps"])
        else:
            expanded.append(step)
    scenario["steps"] = expanded
    if scenario.get("after"):
        first = load(Path(path).parent / scenario["after"])
        scenario["steps"] = first["steps"] + scenario["steps"]
        scenario.setdefault("save", first.get("save"))
    return scenario


def skipped(scenario, install=None):
    """why this PC does not play the scenario (another platform's, or no HD texture pack for one that needs it), or
    None"""
    here = "linux" if LINUX else "windows"
    if scenario.get("platforms") and here not in scenario["platforms"]:
        return f"it runs on {', '.join(scenario['platforms'])}"
    textures = REPO / "textures"
    if "textures" in scenario.get("needs", []) and not (install or any(textures.rglob("*.dds"))
                                                      or any(textures.rglob("*.png"))):
        return f"no HD texture pack in {textures}"
    # env:<VARIABLE>: a folder the environment names (a movie pack, a texture pack, the vendors' libraries); save:<name>:
    # a player's save in out/test/saves, which stays out of the repository
    for need in scenario.get("needs", []):
        if need.startswith("save:") and not (SAVES / need[5:]).is_dir():
            return f"no save {need[5:]} in {SAVES}"
        if need.startswith("env:"):
            v = os.environ.get(need[4:], "")
            if not v or not all(Path(p).exists() for p in v.split(";")):
                return f"no {need[4:]} (a folder) in the environment"
    return None


def make_fixture(scenario, folder):
    """"fixture": {"<path in the run's fixture folder>": "<a file of tools/cvtest>", ...}: a folder made for the run
    from the repository's own files, under names a repository holds badly (a folder named outside the Windows code
    page, made here by pathlib alike on Windows and Linux); {fixture} in an env value is that folder"""
    for dest, src in scenario.get("fixture", {}).items():
        to = folder / dest
        to.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(Path(__file__).resolve().parent / src, to)


def kept_files(folder):
    """the settings file's and the saves' (hdd) bytes' SHA-256 by their paths: what a game that ends must leave so"""
    out = {}
    for p in [folder / "castlevania.toml"] + sorted((folder / "hdd").rglob("*")):
        if p.is_file():
            out[p.relative_to(folder).as_posix()] = hashlib.sha256(p.read_bytes()).hexdigest()
    return out


def ended_by_itself(game, seconds):
    """a step's "exits": the game ended by itself within seconds, with code 0, its files as kept (game.kept); the
    errors"""
    end = time.time() + seconds
    while game.alive() and time.time() < end:
        time.sleep(0.1)
    if game.alive():
        return [f"the game did not end by itself within {seconds} s"]
    code = game.proc.poll()
    errors = [] if code == 0 else [f"the game ended with exit code {code}"]
    now = kept_files(game.folder)
    changed = sorted(n for n in set(now) | set(game.kept or {}) if now.get(n) != (game.kept or {}).get(n))
    if changed:
        errors.append("changed as the game ended: " + ", ".join(changed))
    print(f"        the game ended by itself (code {code}), {len(now)} files kept")
    return errors


def end_game(game, results, clean_exit=False):
    """the game closed; an end row in results (and True) when it left crash dumps (failed), was killed for not
    closing or ended with another code than 0 (failed where clean_exit, the test being about the game closing, a
    warning elsewhere)"""
    game.close()
    crash = game.folder / "CrashDumps"
    dumps = [p.name for p in crash.glob("*")] if crash.exists() else []
    errors = ["crash dumps: " + ", ".join(dumps)] if dumps else []
    closing = []
    if getattr(game, "killed", False):
        closing.append("the game did not close in 8 s: killed")
    elif getattr(game, "exit_code", None) not in (None, 0):
        closing.append(f"the game closed with exit code {game.exit_code}")
    if not errors and not closing:
        return False
    results.append({"step": "end", "label": "the game closed", "ok": not errors and not (clean_exit and closing),
                    "errors": errors + (closing if clean_exit else []), "warnings": [] if clean_exit else closing})
    return True


def run(scenario_path, build, keep, judge_model=None, review=None, overrides=None, install=None, env=None, checks=(),
        release=None, game_type=Game):
    """install: a player's install to play in (install.py), env its environment, checks its results to report first;
    release "eu": the European release's executable, which finds its own game files in assets (a disc image there)"""
    scenario = load(scenario_path)
    if release:
        scenario["release"] = release
    scenario["settings"] = dict(scenario.get("settings", {}), **(overrides or {}))
    settings = dict(DEFAULT_SETTINGS, **scenario["settings"])
    if judge_model:
        scenario["judge"] = judge_model
    if review:
        scenario["review"] = False if review == "none" else review
    name = scenario.get("name", Path(scenario_path).stem)
    why = skipped(scenario, install)
    if why:
        print(f"{name}: skipped, {why}")
        return True
    out = REPO / "out" / "test" / f"{'install-' if install else ''}{name}-{time.strftime('%Y%m%d-%H%M%S')}"
    make_fixture(scenario, out / "fixture")
    game = game_type(build, install or out / scenario.get("folder", "game"), scenario, installed=bool(install), env=env)
    shots = out / "shots"
    shots.mkdir(parents=True)
    results = list(checks)
    failed = not all(c["ok"] for c in results)
    started = []  # the log's lines before the steps, theirs too (runlog)
    if install:  # the first start: the game code built, Start pressed, the game window up
        r = {"step": "start", "label": "first start", "ok": bool(game.hwnd), "errors": [], "warnings": []}
        if game.first_start is not None:
            r["warnings"].append(f"the game code was built in {game.first_start:.0f} s")
        started = [l.split("] ", 1)[-1] for l in game.new_log_lines()]
        found = [l for l in started if l.startswith("Game: ")]
        r["warnings"] += found[:1]  # the copy the game found, and how it matched
        if not game.hwnd:
            r["errors"].append(f"message box: {game.dialog}" if game.dialog else "no game window")
        results.append(r)
        failed |= not r["ok"]
    print(f"{name}: {out}")
    try:
        if not game.hwnd:
            if install:
                return False  # the report, from finally, says why
            raise RuntimeError("no game window" + (f": {game.dialog}" if game.dialog else ""))
        failed |= not play_steps(game, scenario, settings, shots, {"prev": None, "runlog": started}, results)
    finally:
        end_game(game, results, scenario.get("clean_exit", False))
        failed |= not all(r["ok"] for r in results)  # a failed row fails the run, whatever set it
        report(out, name, results, failed)
        if not keep and not install:
            for f in (game.exe + EXE, game.exe + CODE):
                (game.folder / f).unlink(missing_ok=True)
    print(f"{name}: {'FAILED' if failed else 'passed'} ({tally(results)})")
    return not failed


def check_camera_wall(lines):
    """Room 5.12's north wall and recessed doorway, in room coordinates.
    Reconstruct the near rectangle from the recorded eye/look and projection."""
    views = 0
    for line in lines:
        view, room, owned, *values = line.split()
        if int(room) != 5*256 + 12 or not int(owned):
            return f"view {view}: corner orbit lost its play camera or room"
        ex, ey, ez, lx, ly, lz = map(float.fromhex, values[:6])
        dx, dy, dz = lx-ex, ly-ey, lz-ez
        length, flat = math.hypot(dx, dy, dz), math.hypot(dx, dz)
        if not length or not flat:
            return f"view {view}: degenerate view"
        near = int(values[6])
        height = near * math.tan(math.radians(float.fromhex(values[7])) / 2)
        width = height * float.fromhex(values[8])
        if len(values) != 13:
            return f"view {view}: missing native lens axes"
        right_x, right_z, up_x, up_z = map(float.fromhex, values[9:])
        if not all(map(math.isfinite, (ex, ey, ez, length, width, height, right_x, right_z, up_x, up_z))):
            return f"view {view}: non-finite lens"
        views += 1
        points = [(ex, ez)]
        for side in (-width, width):
            for up in (-height, height):
                points.append((ex + near*dx/length + side*right_x + up*up_x,
                               ez + near*dz/length + side*right_z + up*up_z))
        for x, z in points:
            if z > (0 if -23440 < x < -22550 else -500):
                return f"view {view}: eye or lens beyond north wall at {x:.2f}, {z:.2f}"
    return None if views else "no owned view in the wall probe"


def check_camera_body(line, state):
    """Project a standing Hector (feet to crown, 400 world units) in the completed view."""
    if not line or not state or not state.get("player", {}).get("active"):
        return "missing camera view or player"
    view_id, room, owned, *values = line.split()
    if (not int(owned) or int(view_id) != state["boom"]["view"] or
            int(room) != state["map"] * 256 + state["room"]):
        return "camera body sample does not match the owned view"
    ex, ey, ez, lx, ly, lz = map(float.fromhex, values[:6])
    dx, dy, dz = lx-ex, ly-ey, lz-ez
    length, flat = math.hypot(dx, dy, dz), math.hypot(dx, dz)
    if not flat:
        return "degenerate camera direction"
    dx, dy, dz = dx/length, dy/length, dz/length
    tangent = math.tan(math.radians(float.fromhex(values[7])) / 2)
    aspect = float.fromhex(values[8])
    x, y, z = state["player"]["pos"]
    for label, py in (("feet", y), ("head", y - 400)):
        xoff, yoff, zoff = x-ex, py-ey, z-ez
        depth = xoff*dx + yoff*dy + zoff*dz
        side = (xoff*dz - zoff*dx) * length/flat
        down = (yoff - depth*dy) * length/flat
        if depth <= 0:
            return f"{label} behind the camera at view {view_id}"
        u, v = side/(depth*tangent*aspect), down/(depth*tangent)
        if not (abs(u) <= 0.92 and abs(v) <= 0.92):
            return f"{label} at ({u:.3f}, {v:.3f}) outside the framing margin at view {view_id}"
    return None


def check_eye_steps(lines, limit, first, last):
    """Bound displacement between successive rendered play views during a run."""
    if last <= first or len(lines) != last - first + 1:
        return f"incomplete camera movement trace for views {first} to {last}"
    previous = None
    for expected, line in enumerate(lines, first):
        view, _, owned, *values = line.split()
        if int(view) != expected:
            return f"expected camera view {expected}, got {view}"
        eye = tuple(map(float.fromhex, values[:3]))
        if not int(owned) or not all(map(math.isfinite, eye)):
            return f"view {view}: missing a finite play-camera eye"
        if previous is not None:
            delta = math.dist(eye, previous)
            if delta > limit:
                return f"view {view}: eye moved {delta:.1f} units (limit {limit})"
        previous = eye
    return None


def play_steps(game, scenario, settings, shots, run, results):
    """plays the scenario's steps in the game, a row for each in results and their screenshots in shots; whether none
    failed. run carries what a step sees of those before it, from one scenario to the next in a session: "prev" the
    state after the last, "runlog" the game's log lines so far (without their times)"""
    trace_offset = 0
    last_trace_view = None
    original_window = (game.proc.pid, game.hwnd) if hasattr(game, "proc") else None
    places = {}  # sweep: where each room put Hector and the camera
    screens = {}  # each shot's screen, for later steps' shots["<shot>"]
    pictures = {}  # each shot's screenshot, for later steps' differs
    shot_paths = {}  # saved PNGs that another step can ask about
    prev, runlog = run["prev"], run["runlog"]
    judge_model, judge_key, review = scenario.get("judge"), None, None
    if judge_model or any("ask" in st or "box_ask" in st for st in scenario["steps"]):
        sys.path.insert(0, str(Path(__file__).resolve().parent))  # judge.py beside this (python -I leaves it off)
        import judge
    if judge_model:
        judge_model = judge.LUNA if judge_model is True else judge_model
        judge_key = judge.key() if judge_model.startswith("jev") else None
        # Jev screens every shot, a Codex model looks again at what it flags
        review = scenario.get("review", judge.LUNA) if judge_model.startswith("jev") else None
    failed = False
    steps = list(scenario["steps"])  # a sweep's rooms go in after it
    # "watchdog": the scenario's seconds in all, on a monotonic clock: an until ends at it, a step past it fails
    deadline = time.monotonic() + scenario["watchdog"] if scenario.get("watchdog") else None
    for i, step in enumerate(steps, 1):
        if deadline is not None and time.monotonic() > deadline:
            results.append({"step": i, "label": "watchdog", "ok": False, "warnings": [],
                            "errors": [f"watchdog: the scenario ran past its {scenario['watchdog']} s before this step"]})
            print(f"  {i:3d} FAIL watchdog: past {scenario['watchdog']} s")
            failed = True
            break
        if "sweep" in step:
            rooms = sweep_steps(game, step["sweep"])
            steps[i:i] = rooms  # played next
            n = sum("sweep_room" in s for s in rooms)
            results.append({"step": i, "label": f"sweep: {n} rooms", "ok": bool(rooms),
                            "errors": [] if rooms else ["no rooms.json from the game"], "warnings": []})
            print(f"  {i:3d} {'sweep' if rooms else 'FAIL sweep'} of {n} rooms")
            if not rooms:  # a sweep of nothing is a failed step, as any other
                failed = True
                if step.get("stop_on_fail", True):
                    break
            continue
        label = step.get("shot") or step.get("note") or step.get("press") or step.get("until") or step.get("route")
        route_boxes = None
        r = {"step": i, "label": label, "errors": [], "warnings": []}
        frame0 = prev.get("frame") if prev else None
        started = time.time()
        if "until" in step:
            state, seconds, err = poll_until(game, step["until"], step.get("timeout", 60), step.get("poll"),
                                             step.get("poll_by", []), prev, settings, screens,
                                             {"release": scenario.get("release") or "usa"},
                                             step.get("why", scenario.get("why")), deadline, step.get("stable", 1),
                                             step.get("poll_keys"))
        elif "route" in step:
            route = json.loads((ROUTES / f"{step['route']}.json").read_text())
            route_boxes = []
            state, seconds, err, notes = play_route(game, route, step, prev,
                                                    shots / f"{i:03d}_box" if step.get("box_shots") else None,
                                                    route_boxes)
            r["warnings"] += notes
        else:
            if step.get("settings_file"):
                change_settings_file(game.folder, step["settings_file"])
            if "settings_text" in step:
                (game.folder / "castlevania.toml").write_bytes(step["settings_text"].encode("utf-8"))
            if "settings_mode" in step:
                settings_mode(game.folder, step["settings_mode"])
            lock = SettingsLock(game.folder) if step.get("settings_lock") else None
            clicks = step.get("click", [])
            clicks = [clicks] if isinstance(clicks, str) else clicks
            # the checks a click step is played again for: those on the game state, the settings and the menu; not
            # those on what the replay's check cannot see (the screen, the step's own log lines and their times, its
            # figures, guest memory, Back + Start's snapshots): its "log" is empty, so one reading it never held there
            # and the click was played three times (a toggle turned on, off and on again)
            state_checks = [e for e in step.get("expect", []) if not re.search(
                r"\b(screen|shots|window|log|timed|step|guest_bytes|return_state|armed_state)\b", e)]
            for attempt in range(3 if clicks else 1):
                click_errors = []
                for n, control in enumerate(clicks):
                    if n:  # frames between clicks: a list opened by the click before draws its choices after
                        game.play("0f:wait:4f")
                    err = game.click(control)
                    if err:
                        click_errors.append(err)
                if not clicks:
                    break
                state, seconds, err = game.play(step["press"])
                now = {"log": [], "runlog": runlog, "saved": saved_settings(game.folder), "window": None,
                       "settings_text": settings_text(game.folder),
                       "release": scenario.get("release") or "usa", "menu_controls": game.menu_controls(),
                       "menu_texts": game.menu_texts(), "menu_places": game.menu_places()}
                if err or all(holds(e, state, prev, {}, {}, settings, screens, now)[0] for e in state_checks):
                    break
                r["warnings"].append(f"clicked again: {', '.join(clicks)}")
                r["retries"] = r.get("retries", 0) + 1
            r["errors"] += click_errors
            held = step.get("keys")
            if held:
                err = keys(game.hwnd, held, True)
                if err:
                    r["errors"].append(err)
            if step.get("files_kept") or ("exits" in step and game.kept is None):
                game.kept = kept_files(game.folder)
            if step.get("menu_keys"):
                err = tap_keys(game.hwnd, step["menu_keys"], step.get("key_hold_ms", 0))
                if err:
                    r["errors"].append(err)
            if "exits" in step:
                state, seconds, err = game.play(step["press"])
                if err and err.startswith("the game exited"):
                    err = None
                r["errors"] += ended_by_itself(game, step["exits"])
            elif not clicks:
                state, seconds, err = game.play(step["press"])
            if held:  # let go, and a few frames for the game to see it before the next step's keys
                keys(game.hwnd, held, False)
                game.play("0f:wait:3f")
            if lock:
                lock.release()
        if err:
            r["errors"].append(err)
        if deadline is not None and time.monotonic() > deadline and not err:
            r["errors"].append(f"watchdog: the scenario ran past its {scenario['watchdog']} s in this step")
        log = game.new_log_lines()
        for line in log:
            if "error: " in line or "guest trap" in line:
                r["errors"].append("log: " + line.strip())
        if scenario.get("perf"):
            r["perf"] = perf_of(log)
            if step.get("perf_room"):
                r["perf_room"] = step["perf_room"]
        screen, img = {}, None
        # a screenshot is expected unless the step (or its scenario) says none, or there can be none (Wayland)
        capture = step.get("capture", scenario.get("capture", True)) and not (LINUX and WAYLAND)
        if game.alive():
            img = game.screen()
            if img:
                screen = screen_stats(*img)
                if step.get("chart_counts"):
                    screen["chart_counts"] = chart_counts(*img)
                if step.get("measure"):
                    screen["edges"] = {k: edges(*img, box) for k, box in step["measure"].items()}
                if step.get("luma"):
                    screen["luma"] = {k: luma(*img, box) for k, box in step["luma"].items()}
                if step.get("tint"):
                    screen["tint"] = {k: tint(*img, box) for k, box in step["tint"].items()}
                if step.get("seams"):
                    screen["seams"] = {k: seams(*img, box) for k, box in step["seams"].items()}
                if step.get("differs"):
                    screen["differs"] = {k: differs(*img, pictures.get(v[0]), v[1:]) for k, v in step["differs"].items()}
                if step.get("find"):
                    screen["find"] = {k: find(*img, spec) for k, spec in step["find"].items()}
                if step.get("shot"):
                    pictures[step["shot"]] = img
                if step.get("bars"):
                    screen["bars"] = {k: bars(pictures, spec) for k, spec in step["bars"].items()}
                if step.get("picture_edges"):
                    screen["picture_edges"] = picture_edges(*img, step["picture_edges"])
                if step.get("column"):
                    screen["column"] = {k: column(*img, spec) for k, spec in step["column"].items()}
                if step.get("samples"):  # more frames, each measured, the step's own values their medians
                    screen["samples"] = sample_shots(game, step, img, state, pictures, r)
                    for key in ("edges", "luma", "tint", "differs"):
                        if key in screen["samples"]:
                            screen[key] = {b: median(v) for b, v in screen["samples"][key].items()}
                    for k in (row["i"] for row in screen["samples"]["frames"][1:]):
                        pic = pictures.get(f"{step.get('shot')}#{k}")
                        if step.get("shot") and pic:
                            write_png(shots / f"{i:03d}_{step['shot']}#{k}.png", *pic)
                shot = shots / f"{i:03d}_{(step.get('shot') or 'step')}.png"
                write_png(shot, *img)
                if step.get("shot"):
                    shot_paths[step["shot"]] = shot
                if judge_model and step.get("judge", True):
                    try:
                        screen["judge"], _ = judge.judged(shot, judge_model, judge_key)
                    except Exception as e:  # the judge is advice: the step goes on without it
                        r["warnings"].append(f"judge: {e}")
                if step.get("ask"):
                    try:
                        question = step["ask"]
                        source = shot_paths[question["shot"]] if "shot" in question else shot
                        reference = shot_paths[question["reference"]] if "reference" in question else None
                        screen["ask"], _ = judge.ask(source, question["question"], question["choices"], reference=reference)
                        if screen["ask"]["answer"] in question.get("warn_on", ()):
                            r["warnings"].append(f"secondary picture check: {screen['ask']['answer']} ({screen['ask']['why']})")
                    except Exception as e:  # an expect on the answer fails then, and says why
                        r["warnings"].append(f"ask: {e}")
        if capture and not img and not err:
            r["errors"].append("no screenshot: the game window could not be captured" if game.alive()
                               else "no screenshot: the game is not running")
        if step.get("haze_edges"):
            screen["haze"] = haze_edges(game.folder / "haze")
        trace = game.folder / "boom-views.txt"
        if trace.is_file():
            with trace.open() as stream:
                stream.seek(trace_offset)
                lines = stream.readlines()
                trace_offset = stream.tell()
                prior_view = last_trace_view
                if lines:
                    last_trace_view = lines[-1]
                elif (state and prev and state["frame"] == prev["frame"] and last_trace_view and
                      int(last_trace_view.split()[0]) == state.get("boom", {}).get("view")):
                    # A walk to the current position can finish between two reads of the same pad tick.
                    # Check the actual eye and corners of that view again.
                    lines = [last_trace_view]
                if step.get("camera_body"):
                    error = check_camera_body(last_trace_view, state)
                    if error:
                        r["errors"].append(error)
                if step.get("camera_wall"):
                    error = check_camera_wall(lines)
                    if error:
                        r["errors"].append(error)
                if "camera_eye_step" in step:
                    error = check_eye_steps(([prior_view] if prior_view else []) + lines, step["camera_eye_step"],
                                            (prev or {}).get("boom", {}).get("view", 0),
                                            (state or {}).get("boom", {}).get("view", 0))
                    if error:
                        r["errors"].append(error)
        elif step.get("camera_body") or step.get("camera_wall") or "camera_eye_step" in step:
            r["errors"].append("missing per-view camera trace")
        if not state and not err and step.get("state", True):  # its expects would go unchecked
            r["errors"].append("no game state after the step" + (f": {len(step['expect'])} expects not checked"
                                                                if step.get("expect") else ""))
        if state:
            frames = state.get("frame", 0) - (frame0 if frame0 is not None else state.get("frame", 0))
            hdd = game.folder / "hdd"
            info = {"seconds": round(seconds or 0, 2),
                    "fps": round(frames / seconds, 1) if seconds and frame0 is not None else None,
                    # the game wrote a save during the step
                    "saved": any(f.is_file() and f.stat().st_mtime >= started for f in hdd.rglob("*"))
                    if hdd.exists() else False}
            if route_boxes is not None:  # a route's box shots as scored (box_find, box_ask)
                info["boxes"] = route_boxes
            seen = judge_warnings(screen.get("judge"), state, screen, JEV_SCREEN if review else None)
            if seen and review:
                try:  # the second opinion is the step's: a warning it does not share goes
                    second, _ = judge.judged(shot, review)
                    screen["judge"] = dict(second, first=screen["judge"])
                    seen = judge_warnings(screen["judge"], state, screen)
                except Exception as e:  # Jev's word alone, then
                    r["warnings"].append(f"review: {e}")
                    seen = judge_warnings(screen["judge"], state, screen)
            lines = [line.split("] ", 1)[-1] for line in log]
            # The exact range declared in "dump", as recorded after this command.
            def guest_bytes(address):
                return (game.live / f"mem-{game.n}-{address:08X}.bin").read_bytes()

            extra = {"log": lines, "runlog": runlog + lines, "guest_bytes": guest_bytes, "saved": saved_settings(game.folder),
                     "settings_text": settings_text(game.folder),
                     "window": {"w": img[0], "h": img[1]} if game.alive() and img else None,
                     "release": scenario.get("release") or "usa", "menu_controls": game.menu_controls(),
                       "menu_texts": game.menu_texts(), "menu_places": game.menu_places()}
            # Back + Start's snapshots (CV_TEST_TITLE_STATE=1, keyboard.cpp): the state as the guest accepted the
            # return (or the restart began) and as the hold reached its one second
            for name, file in (("return_state", "title-return.json"), ("armed_state", "title-armed.json")):
                if any(name in expr for expr in step.get("expect", [])):
                    snapshot = game.live / file
                    extra[name] = json.loads(snapshot.read_text(encoding="utf-8")) if snapshot.exists() else None
            # the step's log lines with the game's seconds: [[seconds, text], ...] (when(timed, pattern))
            extra["timed"] = [[float(m.group(1)), m.group(2)] for m in (re.match(r"^\[\s*([\d.]+)\]\s(.*)$", l)
                                                                        for l in log) if m]
            if any("same_window" in expr for expr in step.get("expect", [])):
                extra["same_window"] = (original_window == (game.proc.pid, game.hwnd) and
                                        ((LINUX and WAYLAND) or game.hwnd in windows(game.proc.pid)))
            if step.get("shot"):  # its screen, its step's own figures as .step (shots["a"].step.fps), the state after it;
                # in shots before its own expects, so a check over every shot so far sees this one too
                screens[step["shot"]] = dict(screen, step=info, state=state)
            for expr in step.get("expect", []):
                ok, why = holds(expr, state, prev, screen, info, settings, screens, extra)
                if not ok:
                    r["errors"].append(f"expect {expr!r} failed" + (f" ({why})" if why else ""))
            if scenario.get("dump"):
                r["command"] = game.n
            r.update(state=state, screen=screen, **info)
            if screen.get("flat"):
                r["warnings"].append(f"screen is one colour (mean {screen['mean']})")
            r["warnings"] += seen
            # a room ID that lands where another one did: the same room, or an ID the warp falls back from
            p, c = (state.get("player") or {}).get("pos"), (state.get("camera") or {}).get("pos")
            if step.get("sweep_room") and p and c:
                place = tuple(round(v) for v in p + c)
                if place in places:
                    r["warnings"].append(f"same place and camera as room {places[place]}")
                places.setdefault(place, step["sweep_room"])
        runlog += [line.split("] ", 1)[-1] for line in log]
        if step.get("save_as") and not r["errors"]:
            dest = SAVES / step["save_as"]
            shutil.rmtree(dest, ignore_errors=True)
            shutil.copytree(game.folder / "hdd", dest)
            r["saved"] = step["save_as"]
        r["ok"] = not r["errors"]
        results.append(r)
        asked = (r.get("screen") or {}).get("ask")
        print(f"  {i:3d} {'ok  ' if r['ok'] else 'FAIL'} {label}"
              + (f"\n        asked: {asked['answer']} ({asked['why']})" if asked else "")
              + "".join(f"\n        {e}" for e in r["errors"] + r["warnings"]))
        if state:
            prev = state
        if not r["ok"]:
            failed = True
            if not game.alive() or step.get("stop_on_fail", True):
                break
    run["prev"] = prev
    return not failed


# --- sessions -----------------------------------------------------------------------------------------------------

# where a new game starts Hector, in the first courtyard (entry 2 of room 5.1, the warp's): a session's parts start
# there, walked up as newgame.json walks him, which is where each played alone began
HOME = "5.1.2"
HOME_POS = (-5000, -4900)
# what a session puts back after a part changed it, where cvtest's DEFAULT_SETTINGS leaves it to the game: the game's
# own values (the SDK's app::Settings, src/common/menu.cpp's Defaults)
GAME_DEFAULTS = {"frame_skip": False, "render_percent": 100, "anisotropic_filtering": 0, "vsync": True, "fps_cap": 60, "widescreen": True,
                 "fps_counter": False, "discord_presence": True, "lament_save": False, "ps2_stick": True, "invert_camera_x": False,
                 "invert_camera_y": False, "fov": 100, "draw_distance": 100, "fog_distance": 100, "hud_edges": True,
                 "minimap": False, "widescreen_aspect": 169, "menu_spread": True, "hd_movies": True, "movie_view": 1, "surface_depth": 0,
                 "antialiasing": 0, "upscaling": 0, "sharpening": 30, "ambient_occlusion": 0, "sprint": 0,
                 "speed_up": 2, "button_layout": 0, "sprint_stays": False, "title_combo": False, "mouse_camera": False,
                 "mouse_sensitivity": 100, "new_camera": False, "mouse_smoothing": 0, "volume": 100,
                 "camera_framing": 0, "lock_tilt": False,
                 "music_volume": 100, "movie_volume": 100, "effects_volume": 100, "ray_tracing": 0, "evo_crystals": 1, "devil_chart_progress": False,
                 "skeleton_no_exp": False,
                 "boom_fade": True, "boom_weapon_fade": True}
# settings a session's parts have the same, from the game's start: those it reads only then (keyboard.cpp's live set=
# refuses texture_pack_size; the translation and its dub, whose files the game takes at its start), and texture_pack,
# live in the game, whose off tests are of a game started without the pack (no index made). A part that does not set
# one has its value as the game starts without it (START_DEFAULTS: the European release's language English, the
# pack on as cvtest's DEFAULT_SETTINGS, no translation, its dub on)
START_ONLY = ("texture_pack", "texture_pack_size", "game_language", "gpu", "launcher_language", "translation",
              "translation_dub")
START_DEFAULTS = {"game_language": 1, "translation": "", "translation_dub": True}
# scenario keys about the whole run (its saves, its timings, its shader cache, its vendor libraries, its live folder
# made late): such a scenario is played alone
WHOLE_RUN = ("save", "perf", "shader_cache", "dump", "vendor", "live")
# what closes whatever a part left open: the settings menu, a story scene, a box, the pause menu and its pages
CLOSE_ALL = [["settings_menu", "0f:l3+r3:5f,10f:wait:20f"], ["cutscene", "0:start,45f:wait"],
             ["modal", "0:a,30f:wait"], ["menu", "0:b,30f:wait"]]


def live(v):
    """a setting's value as a live set= entry has it"""
    return "true" if v is True else "false" if v is False else str(v)


def reset(game, run, values, part):
    """before a session's part: what the part before left open closed, the settings it changed put back (values) and
    this part's own made, Hector healed and, unless the part starts with a warp of its own, sent to the courtyard where
    the new game starts him and walked up as the new game walks him; a row for the part's report"""
    r = {"step": "reset", "label": "reset: menus closed, settings put back, healed", "errors": [], "warnings": []}
    state, _, err = poll_until(game, "player.active and not menu and not modal and not settings_menu and not cutscene"
                               " and not loading", 30, None, CLOSE_ALL, run["prev"])
    back = sorted(k for k in run["changed"] if k not in part["set"])
    r["errors"] += [f"no value to put {k} back to (GAME_DEFAULTS)" for k in back if k not in values]
    entries = [f"0:set={k}={live(values[k])}" for k in back if k in values]
    entries += [f"0:set={k}={live(v)}" for k, v in part["set"].items()]
    if not err:
        state, _, err = game.play(",".join(entries + ["0:heal", "0f:wait:2f"]))
    first = part["steps"][0].get("press", "") if part["steps"] else ""
    if not err and "warp=" not in first:
        r["label"] += f", warped to {HOME}"
        state, _, err = game.play(f"0:warp={HOME},10f:wait:20f")
        if not err:  # there by where he stands too: a warp from the courtyard itself is the same room
            state, _, err = poll_until(game, "map == 5 and room == 1 and player.active and not loading and not cutscene"
                                       f" and abs(player.pos[0] - {HOME_POS[0]}) < 60"
                                       f" and abs(player.pos[2] - {HOME_POS[1]}) < 60", 30, None, SKIP_SCENES, state)
        if err:
            pos = ((state or {}).get("player") or {}).get("pos")
            err = f"warped to {HOME}, Hector is at {pos}, not where a new game starts him ({err})"
        for press in ("0f:wait:60f", "0f:lsu:60f"):  # newgame.json's stand and walk up
            if not err:
                state, _, err = game.play(press)
    if err:
        r["errors"].append(err)
    lines = game.new_log_lines()
    for line in lines:
        if "error: " in line or "guest trap" in line or "live: no setting" in line:
            r["errors"].append("log: " + line.strip())
    run["runlog"] += [line.split("] ", 1)[-1] for line in lines]
    run["changed"] = set(part["set"]) | part["steps_set"]  # put back before the next part
    if state:
        r["state"] = state
        run["prev"] = state
    r["ok"] = not r["errors"]
    return r


def run_session(path, build, keep, results_file=None):
    """a session (suite.py makes them): scenarios that come after the same one, played in one game, that one once
    and then each in turn (reset() before each), each with a report of its own as if played alone. A part's "set"
    settings are made live for it and put back after it; those the game reads only at its start (START_ONLY) must be
    the same for all the parts, and are the game's from its start, as are the parts' scenario settings and
    environments, all of them. After a part fails, or the game exits, the next part plays a fresh game. The parts'
    results, by name, go to results_file as they come: result (passed, failed, skipped), why, report, seconds"""
    session = json.loads(Path(path).read_text(encoding="utf-8"))
    sname = session["name"]
    base_path, parts = None, []
    for p in session["parts"]:
        sp = Path(p["scenario"]).resolve()
        raw = json.loads(sp.read_text(encoding="utf-8"))
        after = (sp.parent / raw["after"]).resolve() if raw.get("after") else sp
        base_path = base_path or after
        whole = [k for k in WHOLE_RUN if k in raw]
        if after != base_path or whole:
            raise SystemExit(f"session {sname}: {p['name']} " + (f"has {', '.join(whole)}, for a run of its own" if whole
                             else f"comes after {after.name}, not {base_path.name}"))
        sets = set(re.findall(r"set=(\w+)=", " ".join(st.get("press", "") for st in raw["steps"])))
        parts.append(dict(raw, name=p["name"], set=dict(p.get("set", {})), own=sp != base_path, steps_set=sets,
                          release=session.get("release")))
    if any(not p["own"] for p in parts[1:]):
        raise SystemExit(f"session {sname}: {base_path.name}, which the others come after, goes first")
    base = load(base_path)
    base["release"] = session.get("release")
    start, env = dict(base.get("settings", {})), dict(base.get("env", {}))
    for p in parts:
        for k, v in p.get("settings", {}).items():
            if start.get(k, v) != v:
                raise SystemExit(f"session {sname}: {p['name']} plays with {k} = {v!r}, another part with {start[k]!r}")
            start[k] = v
        for k, v in p.get("env", {}).items():  # one environment for the game: a variable two parts want apart cannot
            if env.get(k, v) != v:
                raise SystemExit(f"session {sname}: {p['name']} plays with {k}={v!r}, another part with {env[k]!r}")
            env[k] = v
    defaults = {**DEFAULT_SETTINGS, **START_DEFAULTS, **start}
    for k in START_ONLY:
        given = {json.dumps(p["set"].get(k, defaults.get(k))) for p in parts}
        if len(given) > 1:
            raise SystemExit(f"session {sname}: its parts differ on {k}, which the game reads only at its start")
        named = [p["set"][k] for p in parts if k in p["set"]]
        if named and named[0] != defaults.get(k) or k in start:
            start[k] = named[0] if named else start[k]
    for p in parts:
        p["set"] = {k: v for k, v in p["set"].items() if k not in START_ONLY}
    if parts and not parts[0]["own"] and parts[0]["set"]:
        raise SystemExit(f"session {sname}: {parts[0]['name']} plays from the game's start: its settings with --set alone")
    base["settings"], base["env"] = start, env
    if any(p.get("ultrawide_display") for p in parts):
        base["ultrawide_display"] = True
    # a part's telemetry (the state every n frames, kept as a record: no expect reads it) is the session game's, at the
    # smallest interval a part asks for
    every = [p["telemetry"] for p in parts if p.get("telemetry")] + ([base["telemetry"]] if base.get("telemetry") else [])
    if every:
        base["telemetry"] = min(every)
    values = {**GAME_DEFAULTS, **DEFAULT_SETTINGS, **start}  # what a part's live changes are put back to
    stamp = time.strftime("%Y%m%d-%H%M%S")
    folder = REPO / "out" / "test" / f"session-{sname}-{stamp}"
    print(f"session {sname}: {len(parts)} parts, {folder}")
    summary, games, game, run, last = {}, [], None, None, None

    def finish(out, name, results, started):
        failed = not all(r["ok"] for r in results)
        report(out, name, results, failed)
        why = next((" / ".join(r["errors"]) for r in results if not r["ok"]), "")
        summary[name] = {"result": "failed" if failed else "passed", "why": why[:300], "report": str(out / "report.md"),
                         "seconds": round(time.time() - started), "retries": retries(results)}
        if results_file:
            Path(results_file).write_text(json.dumps({"name": sname, "parts": summary}, indent=1), encoding="utf-8")
        print(f"{name}: {'FAILED' if failed else 'passed'} ({tally(results)})", flush=True)

    try:
        for p in parts:
            name = p["name"]
            why = skipped(p)
            if why:
                summary[name] = {"result": "skipped", "why": why, "seconds": 0}
                print(f"{name}: skipped, {why}")
                continue
            out = REPO / "out" / "test" / f"{name}-{stamp}"
            shots = out / "shots"
            shots.mkdir(parents=True)
            print(f"{name}: {out}", flush=True)
            started, results, ok = time.time(), [], True
            if game is None:
                game = Game(build, folder / f"game-{len(games) + 1}", base)
                games.append(game)
                run = {"prev": None, "runlog": [], "changed": set()}
                if not game.hwnd:
                    results.append({"step": "start", "label": "the game", "ok": False, "warnings": [],
                                    "errors": ["no game window" + (f": {game.dialog}" if game.dialog else "")]})
                    ok = False
                elif p["own"]:  # the new game the part comes after, its rows one, its shots apart
                    rows = []
                    (shots / "new-game").mkdir()
                    ok = play_steps(game, base, dict(DEFAULT_SETTINGS, **start), shots / "new-game", run, rows)
                    results.append({"step": "new game", "label": f"{base_path.stem}, a fresh game", "ok": ok,
                                    "errors": [e for row in rows for e in row["errors"]][:5], "warnings": [],
                                    "state": run["prev"]})
                else:
                    ok = play_steps(game, base, dict(DEFAULT_SETTINGS, **start), shots, run, results)
                run["base_log"] = list(run["runlog"])  # the new game's log lines, which each part's own follow
            if ok and p["own"]:
                # the log a part's expects read (runlog) is the new game's and its own, as when it plays alone: never
                # the parts' before it
                run["runlog"] = list(run.get("base_log", []))
                r = reset(game, run, values, p)
                results.append(r)
                print(f"  reset {'ok  ' if r['ok'] else 'FAIL'}" + "".join(f"\n        {e}" for e in r["errors"]))
                ok = r["ok"] and play_steps(game, p, {**DEFAULT_SETTINGS, **start, **p["set"]}, shots, run, results)
            if not ok or not game.alive():  # the next part on a fresh game
                end_game(game, results, p.get("clean_exit", False))
                game = None
            finish(out, name, results, started)
            last = (out, name, results, started, p.get("clean_exit", False))
    finally:
        if game is not None and end_game(game, last[2] if last else [], last[4] if last else False) and last:
            finish(*last[:4])  # its crash dumps or a close that had to be forced, found as the game closed
        if not keep:
            for g in games:
                for f in (g.exe + EXE, g.exe + CODE):
                    (g.folder / f).unlink(missing_ok=True)
    counts = {k: sum(v["result"] == k for v in summary.values()) for k in ("passed", "failed", "skipped")}
    print(f"session {sname}: {counts['passed']} passed, {counts['failed']} failed, {counts['skipped']} skipped, "
          f"{len(games)} game{'s' if len(games) != 1 else ''}")
    return not counts["failed"]


def retries(results):
    """the clicks played again in a run's steps, which a step only warns of (a dropped click may be a defect)"""
    return sum(r.get("retries", 0) for r in results)


def tally(results):
    """the run's last line's figures: its steps that passed of all, and the clicks played again"""
    n = retries(results)
    return f"{sum(r['ok'] for r in results)}/{len(results)} steps" + (f", {n} click retr{'y' if n == 1 else 'ies'}"
                                                                         if n else "")


def report(out, name, results, failed):
    (out / "results.json").write_text(json.dumps(results, indent=1))
    lines = [f"# {name}: {'FAILED' if failed else 'passed'}", ""]
    if retries(results):  # a reliability figure of its own: a click the game dropped passed on a second try
        lines += [f"Click retries: {retries(results)} (" + ", ".join(f"step {r['step']}: {r['retries']}" for r in results
                                                                  if r.get("retries")) + ")", ""]
    lines += ["| step | result | frame | map/room | Hector (x, y, z) | HP | fps | judge | notes |",
             "|---|---|---|---|---|---|---|---|---|"]
    for r in results:
        s = r.get("state") or {}
        p = s.get("player") or {}
        pos = ", ".join(f"{v:.0f}" for v in p["pos"]) if p.get("pos") else ""
        notes = "; ".join(r.get("errors", []) + r.get("warnings", []))
        j = (r.get("screen") or {}).get("judge")
        seen = f"{j['scene']}, defect {j['defect']:.2f}" if j else ""
        if j and j.get("first"):
            seen += f" ({j['by']}; {j['first']['by']} saw {j['first']['scene']}, defect {j['first']['defect']:.2f})"
        if (r.get("screen") or {}).get("ask"):
            a = r["screen"]["ask"]
            seen += ("; " if seen else "") + f"asked: **{a['answer']}**, {a['why']}"
        lines.append(f"| {r['step']} {r.get('label', '')} | {'ok' if r['ok'] else '**FAIL**'} | {s.get('frame', '')} | "
                     f"{s.get('map', '')}/{s.get('room', '')} | {pos} | {p.get('hp', '')} | {r.get('fps') or ''} | "
                     f"{seen} | {notes.replace('|', '/')} |")
    timed = [r for r in results if r.get("perf") and r.get("perf_room")]
    if timed:  # the rooms stood in, slowest first: where a frame's time goes
        lines += ["", "## Timings", "", "Milliseconds a frame (the SDK's XBE_PERF), the slowest room first. host: the "
                  "renderer's work, on its own thread; recording: the game thread's time in its D3D calls (the game's "
                  "own code is not timed); waiting: the game thread's on the renderer, of which next frame is for the "
                  "frame before to finish drawing.", "",
                  "| room | fps | ms | host | draw | present | recording | waiting | next frame | draws | k verts | "
                  "tex uploads |", "|---|---|---|---|---|---|---|---|---|---|---|---|"]
        for r in sorted(timed, key=lambda r: r["perf"].get("fps", 0)):
            f = r["perf"]
            lines.append("| " + " | ".join([r["perf_room"]] + [str(f.get(k, "")) for k in (
                "fps", "ms", "host", "draw", "present", "recording", "waiting", "wait_next_frame", "draws", "kverts",
                "tex_uploads")]) + " |")
    (out / "report.md").write_text("\n".join(lines) + "\n", encoding="utf-8")


def main():
    # the words a test prints (a step's expects in Russian, say) on any console: a Windows one's code page has no
    # Cyrillic, and python -I ignores PYTHONIOENCODING
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="replace")
    args = sys.argv[1:]
    if not args or (args[0].startswith("-") and args[0] not in ("--record", "--make-route", "--session")):
        print(__doc__)
        return 2
    # Linux: CV_BUILD, else the build folder beside the repository (README.md, Building on Linux)
    build = (Path(os.environ.get("CV_BUILD", REPO.parent / "build")) if LINUX
             else REPO / "out" / "build" / "release")
    if "--build" in args:
        build = Path(args[args.index("--build") + 1]).resolve()
    if args[0] == "--record":
        save = args[args.index("--save") + 1] if "--save" in args else None
        return 0 if record(args[1], build, save) else 1
    if args[0] == "--make-route":
        return 0 if save_route(args[1], args[2]) else 1
    if args[0] == "--session":
        results = args[args.index("--results") + 1] if "--results" in args else None
        return 0 if run_session(args[1], build, "--keep" in args, results) else 1
    flag = next((a for a in args if a.startswith("--judge")), None)  # --judge=jev-*: the TypeSafe key from the env
    judge_model = (flag.split("=", 1)[1] if "=" in flag else True) if flag else None
    review = next((a.split("=", 1)[1] for a in args if a.startswith("--review=")), None)
    overrides = {}  # --set button_layout=1: a setting for this run, JSON (a number, true) or else a string
    for i, a in enumerate(args[:-1]):
        if a == "--set":
            k, v = args[i + 1].split("=", 1)
            try:
                overrides[k] = json.loads(v)
            except ValueError:
                overrides[k] = v
    release = args[args.index("--release") + 1] if "--release" in args else None  # --release eu
    return 0 if run(args[0], build, "--keep" in args, judge_model, review, overrides, release=release) else 1


if __name__ == "__main__":
    sys.exit(main())
