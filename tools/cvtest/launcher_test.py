"""The launcher and the game executables with the game files of more than one release, as a player has them.

usage: python -I tools/cvtest/launcher_test.py <release .zip or .tar.xz, or a build folder> <USA disc> <European disc>
       [--other <another release's disc>] [--keep]
A build folder's programs (and its DLLs, fonts and lib folders) are copied into the test's install, without the rest.

The release is installed as install.py installs it (outside this repository, in TEMP or /tmp; on Linux the launcher
and the game on a virtual X display of their own), with each disc linked into its assets, then
  - fonts: every letter of the launcher's phrases, in all its languages, in the fonts it writes them with
  - one disc: the home page has Play and no list of releases
  - an older release's settings file (no settings_version, ray_tracing_quality 2): the launcher's start sets the
    quality to 3, path traced, and saves the version with it; a quality set by hand after that is kept
  - both discs: the list is beside Play; choosing the European release saves release = "CastlevaniaEU", and Play
    starts CastlevaniaEU, which finds the European disc
  - Russian: the home page in Russian, a picture of it for the report
  - every page in every language: each opens (--page) with its controls, a picture of each for the report
  - settings: the display mode, widescreen, render scale, filtering, the FPS counter, Evo Crystal Multiplier, the button
    layout and Sprint stays on clicked and saved as the game reads them; Reset to defaults puts them back, the language
    and the release kept
  - the keyboard's keys (Controls): a key clicked takes the next key pressed, saved as the game reads it; a key
    another action had leaves it; Escape stops the wait; the settings menu's key is not taken; Shift by its side; a
    right-click clears a key; another page ends the wait; Default keys, and Reset to defaults, put them all back
  - the volumes (Game): a click along each slider sets it, saved as the game reads it; Reset to defaults, 100 each
  - the camera and mouse (View, none left on Controls): New camera, Mouse camera, sensitivity and smoothing saved; a
    middle click on the key that waits (Controls) takes that button from the action that had it; Reset to defaults
  - a fan translation in mods (a catalog of no texts, as PTBR-PS2): listed on the Game page, chosen, its dub off
  - the HD texture pack's row: none in the textures folder, then three pictures found and in use, switched off
  - the update row in every language (CV_UPDATE_SHOW: a release on offer, and its update failed): the words end
    before the Release notes and Update buttons and wrap under themselves, the note under both
  - the Desktop shortcut row (Game; CV_SHORTCUT_DIR stands for the desktop): Create makes a shortcut to the
    launcher in its folder, its icon the crest made from the game's files (castlevania.ico, four sizes; on Linux
    castlevania.png and a desktop entry in the applications folder and on the desktop)
  - the Game files page: each copy's verdict (the USA release's patched xiso, the European one, another release's
    with --other, a file that is no Xbox disc)
  - no graphics that run the game (CV_NO_D3D12=1): the home page says so
  - the game executables follow the setting (the SDK's Settings::release): Castlevania with the European release
    chosen hands the game to CastlevaniaEU, CastlevaniaEU with the USA one chosen to Castlevania, and with none chosen
    Castlevania plays the USA disc itself
The launcher is driven with window messages (Windows) or the virtual display's pointer and keys (Linux), never the
real mouse or keyboard;
it says where its controls are through CV_LAUNCHER_STATE. A game started is ended once its log says which disc it
plays, at its first start, before it builds anything. The report is in out/test/launcher-<time>; the install is deleted after a run that passed,
unless --keep.
"""
import json
import os
import shutil
import signal
import subprocess
import sys
import tarfile
import tempfile
import time
import tomllib
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # cvtest.py beside this (python -I leaves it off)
import cvtest  # noqa: E402
import install  # noqa: E402

LINUX = cvtest.LINUX
EXE = cvtest.EXE
USA, EU = "Castlevania", "CastlevaniaEU"


def processes():
    """every process: pid -> (parent pid, executable's file name)"""
    out = {}
    if LINUX:
        for d in Path("/proc").iterdir():
            if d.name.isdigit():
                try:
                    ppid = int((d / "stat").read_text().rsplit(")", 1)[1].split()[1])
                    out[int(d.name)] = (ppid, Path(os.readlink(d / "exe")).name)
                except (OSError, ValueError, IndexError):
                    pass
        return out
    import ctypes
    kernel32 = ctypes.WinDLL("kernel32")
    kernel32.CreateToolhelp32Snapshot.restype = ctypes.c_void_p
    snap = kernel32.CreateToolhelp32Snapshot(0x2, 0)  # TH32CS_SNAPPROCESS
    e = cvtest.PROCESSENTRY32W()
    e.dwSize = ctypes.sizeof(e)
    ok = kernel32.Process32FirstW(ctypes.c_void_p(snap), ctypes.byref(e))
    while ok:
        out[e.th32ProcessID] = (e.th32ParentProcessID, e.szExeFile)
        ok = kernel32.Process32NextW(ctypes.c_void_p(snap), ctypes.byref(e))
    kernel32.CloseHandle(ctypes.c_void_p(snap))
    return out


def family_names(pid):
    """the executables' names of the process and those it started (only this test's: none of the player's games)"""
    procs = processes()
    out, grew = {pid}, True
    while grew:
        grew = False
        for child, (parent, _) in procs.items():
            if parent in out and child not in out:
                out.add(child)
                grew = True
    return {p: procs[p][1] for p in out if p in procs}


def end_family(pid):
    for p in sorted(family_names(pid), reverse=True):
        try:
            if LINUX:
                os.kill(p, signal.SIGKILL)
            else:
                subprocess.run(["taskkill", "/PID", str(p), "/F"], capture_output=True)
        except OSError:
            pass


def wait(what, timeout, poll=0.25):
    end = time.time() + timeout
    while time.time() < end:
        got = what()
        if got:
            return got
        time.sleep(poll)
    return None


class Launcher:
    def __init__(self, pkg, env, out, args=(), more_env=None):
        self.pkg, self.out = pkg, out
        self.state = pkg / "launcher-state.json"
        self.state.unlink(missing_ok=True)
        # behind the other windows, never taking the focus (cvtest's XBE_BACKGROUND): clicks are the launcher's own
        # CV_NO_UPDATE_CHECK: the launcher opened again and again would use up GitHub's 60 requests an hour (the
        # update test asks it for real)
        env = dict(env, CV_LAUNCHER_STATE=str(self.state), XBE_BACKGROUND="1", CV_NO_UPDATE_CHECK="1",
                   **(more_env or {}))
        if LINUX:
            env["DISPLAY"] = cvtest.display()
        self.proc = subprocess.Popen([str(pkg / ("CastlevaniaLauncher" + EXE)), *args], cwd=pkg, env=env,
                                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            self.win = wait(lambda: cvtest.find_window(self.proc.pid), 30)
            # up once it says where its controls are: the page asked for (home has Play), drawn with them
            pages = ["home", "display", "graphics", "view", "textures", "game", "controls", "files"]
            page = pages.index(args[list(args).index("--page") + 1]) if "--page" in args else 0
            self.controls = wait(lambda: self.read().get("page") == page and len(self.read().get("controls", {})) > 3
                                 and (page or self.read()["controls"].get("play")) and self.read()["controls"], 30) or {}
        except BaseException:
            self.close()
            raise

    def read(self):
        """the launcher's state file; {} while there is none. The launcher writes it anew as it draws, so a read can
        land in the middle of one: a file there but not whole (or held for that moment) is read again a few times,
        instead of a test taking the empty answer for "nothing drawn" (the sidebar note's words, KeyError 'controls')"""
        for _ in range(10):
            try:
                return json.loads(self.state.read_text(encoding="utf-8"))
            except FileNotFoundError:
                return {}
            except (OSError, ValueError):
                time.sleep(0.02)
        return {}

    def control(self, name, timeout=5):
        return wait(lambda: self.read().get("controls", {}).get(name), timeout)

    def statuses(self):
        return [k[len("status:"):] for k in self.read().get("controls", {}) if k.startswith("status:")]

    def set_by_click(self, name, done, tries=3):
        """a control clicked until done() (a setting saved), the page it is on first"""
        return self.click_until(name, done, tries)

    def click(self, name):
        """the control clicked by the launcher itself (<state>.click, its TestClick: an ImGui activation), whatever
        window has the focus; once the launcher took it"""
        if not self.control(name):
            return False
        req = Path(str(self.state) + ".click")
        tmp = Path(str(req) + ".tmp")
        tmp.write_text(name + "\n", encoding="utf-8")
        os.replace(tmp, req)
        return bool(wait(lambda: not req.exists(), 5))

    def focus_slider(self, name):
        """Activate a slider to scroll it into view, then take its visible position for click_at."""
        if not self.click(name):
            return None
        time.sleep(0.25)
        return self.control(name)

    def click_until(self, name, done, tries=3):
        """a click until done(), up to tries times (a list the click opened may close by itself first: on Windows
        ImGui closes one when its window loses the focus)"""
        for _ in range(tries):
            if self.click(name) and wait(done, 4):
                return True
        return False

    def shot(self, name):
        time.sleep(0.8)  # a few frames for the change to draw
        img = cvtest.capture(self.win) if self.win else None
        if img:
            cvtest.write_png(self.out / f"{name}.png", *img)
        return bool(img)

    def close(self):
        end_family(self.proc.pid)
        self.proc.wait(timeout=10)


def press_key(win, vk, scan, xname):
    """a key pressed and let go in the launcher's window: its messages posted (Windows: the virtual key and scan code
    a keyboard sends), the virtual display's key (Linux: its X11 name)"""
    if LINUX:
        subprocess.run(["xdotool", "windowfocus", "--sync", str(win)], capture_output=True)
        subprocess.run(["xdotool", "key", "--window", str(win), xname], capture_output=True)
        return
    import ctypes
    user32 = ctypes.WinDLL("user32")
    user32.PostMessageW(win, 0x0100, vk, (scan << 16) | 1)  # WM_KEYDOWN
    user32.PostMessageW(win, 0x0101, vk, (scan << 16) | 0xC0000001)  # WM_KEYUP


def right_click(win, rect):
    """a right click in the middle of a control's rectangle: window messages (Windows), the virtual display's
    pointer (Linux)"""
    x, y = (rect[0] + rect[2]) // 2, (rect[1] + rect[3]) // 2
    if LINUX:
        subprocess.run(["xdotool", "windowfocus", "--sync", str(win)], capture_output=True)
        subprocess.run(["xdotool", "mousemove", "--window", str(win), str(x), str(y), "click", "3"], capture_output=True)
        return
    import ctypes
    user32 = ctypes.WinDLL("user32")
    lp = (y << 16) | (x & 0xFFFF)
    for msg, wp in ((0x0200, 0), (0x0204, 2), (0x0205, 0)):  # WM_MOUSEMOVE, WM_RBUTTONDOWN, WM_RBUTTONUP: at once
        user32.PostMessageW(win, msg, wp, lp)


def middle_click(win, rect):
    """a middle click in the middle of a control's rectangle, as right_click"""
    x, y = (rect[0] + rect[2]) // 2, (rect[1] + rect[3]) // 2
    if LINUX:
        subprocess.run(["xdotool", "windowfocus", "--sync", str(win)], capture_output=True)
        subprocess.run(["xdotool", "mousemove", "--window", str(win), str(x), str(y), "click", "2"], capture_output=True)
        return
    import ctypes
    user32 = ctypes.WinDLL("user32")
    lp = (y << 16) | (x & 0xFFFF)
    for msg, wp in ((0x0200, 0), (0x0207, 0x10), (0x0208, 0)):  # WM_MOUSEMOVE, WM_MBUTTONDOWN, WM_MBUTTONUP: at once
        user32.PostMessageW(win, msg, wp, lp)


def click_at(win, rect, across):
    """a left click on a control's rectangle, that part of the way across it, half way down: window messages
    (Windows), the virtual display's pointer (Linux)"""
    x, y = round(rect[0] + (rect[2] - rect[0]) * across), (rect[1] + rect[3]) // 2
    if LINUX:
        subprocess.run(["xdotool", "windowfocus", "--sync", str(win)], capture_output=True)
        subprocess.run(["xdotool", "mousemove", "--window", str(win), str(x), str(y), "click", "1"], capture_output=True)
        return
    import ctypes
    user32 = ctypes.WinDLL("user32")
    lp = (y << 16) | (x & 0xFFFF)
    for msg, wp in ((0x0200, 0), (0x0201, 1), (0x0202, 0)):  # WM_MOUSEMOVE, WM_LBUTTONDOWN, WM_LBUTTONUP: at once
        user32.PostMessageW(win, msg, wp, lp)


# keys as press_key takes them: virtual key, scan code, X11 name
KEY_J, KEY_K, KEY_P = (0x4A, 0x24, "j"), (0x4B, 0x25, "k"), (0x50, 0x19, "p")
KEY_ESCAPE, KEY_F10, KEY_RSHIFT = (0x1B, 0x01, "Escape"), (0x79, 0x44, "F10"), (0x10, 0x36, "Shift_R")


def settings(pkg):
    try:
        return tomllib.loads((pkg / "castlevania.toml").read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return {}


def set_settings(pkg, **keys):
    """the settings file with these keys, the rest kept (toml strings, numbers and flags only)"""
    s = settings(pkg)
    s.update(keys)
    lines = []
    for k, v in s.items():
        lines.append(f"{k} = {json.dumps(v) if isinstance(v, str) else str(v).lower() if isinstance(v, bool) else v}")
    (pkg / "castlevania.toml").write_text("\n".join(lines) + "\n", encoding="utf-8")


def log_text(pkg):
    return "\n".join(p.read_text(encoding="utf-8", errors="replace") for p in (pkg / "logs").glob("*.log"))


DISCS = {}  # each release's disc's file name, as given


def plays_disc(log, exe):
    """the log has exe's release found and played: its disc's line without "another" (the copies of the other release
    are logged too, as another executable's)"""
    return any("Game: default.xbe in" in line and DISCS[exe] in line and "another" not in line
               for line in log.splitlines())


def result(label, errors, warnings=()):
    return {"step": "launcher", "label": label, "ok": not errors, "errors": list(errors), "warnings": list(warnings)}


def game_follows(pkg, env, start, chosen, expect):
    """start (an executable) with the release chosen: the game is handed to expect (or kept, start being expect), whose
    log says it plays its release's disc; ended there, at the first start's building of the game code"""
    set_settings(pkg, release=chosen)
    shutil.rmtree(pkg / "logs", ignore_errors=True)
    env = dict(env, XBE_BACKGROUND="1", CV_NO_UPDATE_CHECK="1")  # behind the other windows, never taking the focus
    if LINUX:
        env = dict(env, DISPLAY=cvtest.display())
    proc = subprocess.Popen([str(pkg / (start + EXE))], cwd=pkg, env=env, stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL)
    errors = []
    played = wait(lambda: plays_disc(log_text(pkg), expect), 60)
    time.sleep(0.5)  # a handover to the other release would be logged by now
    log = log_text(pkg)
    end_family(proc.pid)
    handed = [line for line in log.splitlines() if "handed to" in line]
    if start == expect and handed:
        errors.append(f"{start} handed the game over: {handed[0].strip()}")
    if start != expect and not any(line.rstrip().endswith((f"handed to {expect}", f"handed to {expect}.exe"))
                                   for line in handed):
        errors.append(f"{start} did not hand the game to {expect}")
    if not played:
        errors.append(f"the log has no disc of {expect} played: {log.strip().splitlines()[-3:] if log.strip() else 'empty'}")
    label = f"{start} with release = \"{chosen}\" plays {expect}"
    return result(label, errors)


def setup(release, kind, *, built_code=False):
    """the release installed as a player installs it, in TEMP or /tmp (cvtest-<kind>-<time>): its folder there, the
    package's folder in it, the environment of a desktop session alone, and how a copy of the game goes into its
    assets (a hard link or copy on Windows, a symbolic link on Linux); None where the game would find this PC's.
    A build folder stages its prebuilt game code only when built_code is true."""
    # TEMP's on Windows, /tmp (or TMPDIR) on Linux
    root = Path(tempfile.gettempdir()).resolve() / f"cvtest-{kind}-{time.strftime('%Y%m%d-%H%M%S')}"
    if not LINUX:  # the game looks for assets up to six folders above it: none of this PC's on the way
        for up in list(root.parents)[:6]:
            if (up / "assets").is_dir():
                print(f"{up / 'assets'} would be found by the installed game; set TEMP to another folder")
                return None
    if release.is_dir() and built_code:
        install.from_build(release, root)
    elif release.is_dir():  # a build's programs, and what they load on first start
        dest = root / "CastlevaniaCOD-PC"
        (dest / "assets").mkdir(parents=True)
        for f in release.iterdir():
            code = f.name.lower() in ("castlevania.dll", "castlevaniaeu.dll")  # built at the first start, as a player's
            if f.is_file() and not code and (f.suffix.lower() in (".exe", ".dll") or f.name in (USA, EU, "CastlevaniaLauncher")):
                shutil.copy2(f, dest / f.name)
            elif f.is_dir() and f.name in ("fonts", "lib"):
                shutil.copytree(f, dest / f.name)
    elif release.suffix == ".zip":
        with zipfile.ZipFile(release) as z:
            z.extractall(root)
    else:
        with tarfile.open(release) as tf:
            tf.extractall(root, filter="tar")
    pkg = next(p.parent for p in root.rglob("CastlevaniaLauncher" + EXE) if p.is_file())
    print(f"installed into {pkg}")
    (pkg / "assets").mkdir(exist_ok=True)
    if LINUX:
        env = {k: os.environ[k] for k in ("HOME", "USER", "LANG", "XDG_RUNTIME_DIR", "PULSE_SERVER",
                                          "VK_DRIVER_FILES", "VK_ICD_FILENAMES", "GALLIUM_DRIVER",
                                          "SDL_AUDIODRIVER") if k in os.environ}
        env["PATH"] = "/usr/local/bin:/usr/bin:/bin"

        def link(disc):
            (pkg / "assets" / disc.name).symlink_to(disc)
    else:
        env = {k: os.environ[k] for k in install.WINDOWS_VARS if k in os.environ}
        windows = os.environ.get("SystemRoot", r"C:\Windows")
        env["PATH"] = ";".join([str(install.SYSTEM32), windows, str(install.SYSTEM32 / "Wbem")])

        def link(disc):
            install.put_game(disc, pkg / "assets")

    cvtest.test_audio(env)
    return root, pkg, env, link


def navigation(build):
    """The test launcher receives controller events through ImGui, without using the desktop's input."""
    installed = setup(build, "launcher-nav")
    if not installed:
        return 2
    root, pkg, env, _ = installed
    shutil.copy2(build / ("CastlevaniaLauncherTest" + EXE), pkg / ("CastlevaniaLauncher" + EXE))
    set_settings(pkg, launcher_language="en", display_mode="windowed", volume=100,
                 discord_application_id="12345678901234567")
    la = Launcher(pkg, env, root, ["--page", "files"], {"CV_TEST_PAD": "1"})
    req = Path(str(la.state) + ".pad")
    tmp = Path(str(req) + ".tmp")

    def check(label, condition):
        if not wait(condition, 4, 0.05):
            state = la.read()
            focus = [s for s in state.get("texts", []) if s.startswith("focus:")]
            raise AssertionError(f"{label}, page {state.get('page')}, focus {focus}")
        print("ok  ", label)

    def press(key, focus=None):
        tmp.write_text(key + "\n", encoding="utf-8")
        os.replace(tmp, req)
        check(key + (" -> " + focus if focus else ""),
              lambda: not req.exists() and (not focus or "focus:" + focus in la.read().get("texts", [])))

    try:
        press("GamepadR1", "page.0")
        press("GamepadL1", "page.7")
        press("GamepadR1", "page.0")
        press("GamepadR1", "page.1")
        press("GamepadDpadRight" if LINUX else "GamepadLStickRight", "mode.0")
        press("GamepadDpadRight", "mode.1")
        press("GamepadFaceDown")
        check("display mode saved", lambda: settings(pkg).get("display_mode") == "borderless")
        press("GamepadFaceRight", "page.1")
        for n in range(2, 6):
            press("GamepadR1", f"page.{n}")
        press("GamepadDpadRight", "gamelanguage")
        press("GamepadFaceDown")
        check("language list open", lambda: la.control("gamelanguage.0"))
        press("GamepadL1")
        check("page stays put inside list", lambda: la.read().get("page") == 5 and la.control("gamelanguage.0"))
        press("GamepadFaceRight", "gamelanguage")
        press("GamepadDpadDown", "translation")
        press("GamepadDpadDown", "volume")
        press("GamepadFaceDown", "volume")
        press("GamepadDpadRight", "volume")
        check("volume steps from 100 to 104", lambda: settings(pkg).get("volume") == 104)
        press("GamepadDpadLeft", "volume")
        check("volume back to 100", lambda: settings(pkg).get("volume") == 100)
        press("RightArrow", "volume")
        check("fine adjustment", lambda: settings(pkg).get("volume") == 101)
        press("GamepadDpadDown", "music")
        press("GamepadDpadDown", "movievolume")
        press("GamepadDpadLeft", "movievolume")
        check("movie volume alone changes", lambda: settings(pkg).get("movie_volume") == 96 and
              settings(pkg).get("music_volume") == 100 and settings(pkg).get("volume") == 101)
        for control in ("effects", "fps", "pause", "discord"):
            press("GamepadDpadDown", control)
        press("GamepadFaceDown", "discord")
        check("Discord off, custom ID kept", lambda: settings(pkg).get("discord_presence") is False and
              settings(pkg).get("discord_application_id") == "12345678901234567")
        for control in ("lament", "devil_chart_progress"):
            press("GamepadDpadDown", control)
        press("Escape", "page.5")
        press("GamepadL1", "page.4")
        press("GamepadDpadRight", "texpack")
        press("GamepadFaceRight", "page.4")
        for n in range(3, -1, -1):
            press("GamepadL1", f"page.{n}")
        press("GamepadDpadRight", "Set up game files")
        press("GamepadFaceDown", "Add disc image")
        press("GamepadL1", "page.6")
        if not la.click("key.a.0"):
            raise AssertionError("could not begin key assignment")
        press("GamepadR1")
        check("page stays put while assigning a key", lambda: la.read().get("page") == 6)
        press("GamepadFaceRight", "page.6")
        press("GamepadR1", "page.7")
    finally:
        la.close()
    shutil.rmtree(root)
    return 0


def main():
    if len(sys.argv) == 3 and sys.argv[1] == "--navigation":
        return navigation(Path(sys.argv[2]).resolve())
    args = [a for i, a in enumerate(sys.argv[1:], 1) if not a.startswith("--") and sys.argv[i - 1] != "--other"]
    if len(args) != 3:
        print(__doc__)
        return 2
    release, usa, eu = (Path(a).resolve() for a in args)
    DISCS.update({USA: usa.name, EU: eu.name})
    out = cvtest.REPO / "out" / "test" / f"launcher-{time.strftime('%Y%m%d-%H%M%S')}"
    out.mkdir(parents=True)
    installed = setup(release, "launcher")
    if not installed:
        return 2
    root, pkg, env, link = installed
    results = [install.check_fonts(pkg / ("CastlevaniaLauncher" + EXE), env)]

    # one disc: Play, no list
    link(usa)
    # the launcher kept open by Play, so the game it starts stays its child; the file as 1.9.2 or older left it, with
    # the quality its menus offered (2, High, their default) and no settings_version (src/common/settings_version.h)
    set_settings(pkg, display_mode="windowed", width=960, height=540, launcher_keep_open=True, ray_tracing_quality=2)
    la = Launcher(pkg, env, out)
    controls = la.controls
    la.shot("one-disc")
    la.close()
    errors = [] if controls.get("play") else ["the launcher said nothing of its controls (CV_LAUNCHER_STATE)"]
    if "release" in controls:
        errors.append("a list of releases with one disc")
    results.append(result("one disc: Play, no list of releases", errors))
    s = settings(pkg)
    errors = [f"{key} is {s.get(key)!r}, not {value!r}" for key, value in (("ray_tracing_quality", 3),
              ("dlss_ray_reconstruction", True), ("settings_version", 1), ("width", 960), ("launcher_keep_open", True))
              if s.get(key) != value]
    set_settings(pkg, ray_tracing_quality=0)  # a handheld's, by hand, once the file is this release's
    la = Launcher(pkg, env, out)
    la.close()
    if settings(pkg).get("ray_tracing_quality") != 0:
        errors.append(f"ray_tracing_quality set by hand to 0 is {settings(pkg).get('ray_tracing_quality')!r} after a start")
    set_settings(pkg, ray_tracing_quality=3)
    results.append(result("an older release's settings: ray tracing quality to path traced once, by hand kept", errors))

    # a page opens at its top: Graphics scrolled to its end, then View (1.9.1; it opened as far down as Graphics was)
    la = Launcher(pkg, env, out, args=("--page", "view"))
    fresh = {k: v for k, v in la.controls.items() if not k.startswith(("page.", "status:"))}
    la.close()
    la = Launcher(pkg, env, out, args=("--page", "graphics"))
    errors = []
    own = {k: v for k, v in la.controls.items() if not k.startswith(("page.", "status:"))}
    top = min(own, key=lambda k: own[k][1]) if own else None
    first = min(fresh, key=lambda k: fresh[k][1]) if fresh else None
    if not top or not first:
        errors.append("the pages said nothing of their controls")
    else:
        # The first frame can publish controls before the cards have their final heights.
        # Keep requesting the end until the top control actually moves, as for click_until.
        request = Path(str(la.state) + ".scroll")

        def scrolled():
            if (la.read().get("controls", {}).get(top) or own[top])[1] < own[top][1] - 40:
                return True
            if not request.exists():
                request.write_text("end", encoding="utf-8")
            return False

        moved = wait(scrolled, 5)
        request.unlink(missing_ok=True)
        la.shot("graphics-scrolled")
        if not LINUX:
            # Direct navigation can name an inactive control. It must keep the saved choice with tracing off.
            if not la.click("dlssrr"):
                errors.append("no Ray Reconstruction control on Graphics")
            elif wait(lambda: settings(pkg).get("dlss_ray_reconstruction") is False, 0.5):
                errors.append("Ray Reconstruction changed while ray tracing was off")
        if not moved:
            errors.append("the Graphics page did not scroll")
        elif not la.click_until("page.3", lambda: la.read().get("page") == 3):
            errors.append("View did not open from the sidebar")
        else:
            time.sleep(0.5)  # its frames drawn
            now = la.read().get("controls", {}).get(first)
            if not now or abs(now[1] - fresh[first][1]) > 2:
                errors.append(f"View opened scrolled: its {first} at y {now[1] if now else None}, "
                              f"{fresh[first][1]} when opened alone")
        la.shot("view-after-graphics")
    la.close()
    results.append(result("a page opens at its top (View after Graphics scrolled to its end)", errors))

    # both discs: the list, the European release chosen, Play starts it
    link(eu)
    la = Launcher(pkg, env, out)
    errors = []
    if not la.control("release"):
        errors.append("no list of releases beside Play")
    la.shot("both-discs")
    if not errors:
        if not la.click_until("release", lambda: la.control("release." + EU, timeout=0.5)):
            errors.append("the list did not open, or has no European release")
        la.shot("list-open")
    if not errors:
        # the European release clicked in the list, opened again if it closed meanwhile
        chosen = False
        for _ in range(3):
            if not la.control("release." + EU, timeout=0.5):
                la.click_until("release", lambda: la.control("release." + EU, timeout=0.5), tries=1)
            if la.click("release." + EU) and wait(lambda: settings(pkg).get("release") == EU, 4):
                chosen = True
                break
        if not chosen:
            errors.append(f"release is {settings(pkg).get('release')!r} after choosing the European one")
        if la.control("release." + EU, timeout=1):
            errors.append("the list stayed open")
        la.shot("chosen")
    results.append(result("both discs: a list beside Play, the European release chosen and saved", errors))
    errors = []
    shutil.rmtree(pkg / "logs", ignore_errors=True)
    la.click("play")
    names = wait(lambda: (set(family_names(la.proc.pid).values()) & {USA + EXE, EU + EXE}) or None, 20) or set()
    found = wait(lambda: plays_disc(log_text(pkg), EU), 30)
    la.close()
    if names != {EU + EXE}:
        errors.append(f"Play started {sorted(names) or 'nothing'}")
    if not found:
        errors.append("the game's log has no European disc found")
    results.append(result("Play starts CastlevaniaEU, which finds the European disc", errors))

    # Russian
    set_settings(pkg, launcher_language="ru")
    la = Launcher(pkg, env, out)
    ok = la.shot("russian")
    la.close()
    set_settings(pkg, launcher_language="en")
    results.append(result("Russian: the home page (russian.png)", [] if ok else ["no picture of the launcher"]))

    # every page in every language
    pages = ["home", "display", "graphics", "view", "textures", "game", "controls", "files"]
    errors = []
    for code in ("en", "de", "es", "fr", "it", "pt-BR", "ru"):
        set_settings(pkg, launcher_language=code)
        for i, page in enumerate(pages):
            la = Launcher(pkg, env, out, ["--page", page])
            shown = wait(lambda: la.read().get("page") == i and len(la.read().get("controls", {})) > 3, 10)
            if not shown:
                errors.append(f"{code}: the {page} page did not open with its controls")
            if not la.shot(f"page-{code}-{page}"):
                errors.append(f"{code}: no picture of the {page} page")
            la.close()
    set_settings(pkg, launcher_language="en")
    results.append(result("every page in every language opens with its controls (page-<language>-<page>.png)", errors))

    # An explicit opt-out survives saves on a system without the optional plug-in, until Reset to defaults.
    set_settings(pkg, release=EU, dlss_ray_reconstruction=False, dlss_performance_preset_k=False)
    errors = []
    checks = [("display", "mode.1", "display_mode", "borderless"), ("display", "mode.2", "display_mode", "windowed"),
              ("display", "frameskip", "frame_skip", True),
              ("graphics", "scale.0", "render_percent", 50), ("graphics", "aniso.3", "anisotropic_filtering", 8),
              ("display", "wide.0", "widescreen", False), ("display", "minimap", "minimap", True),
              ("display", "wide.2", "widescreen_aspect", 1610),
              ("display", "wide.3", "widescreen_aspect", 219), ("display", "wide.4", "widescreen_aspect", 329),
              ("display", "wide.5", "widescreen_aspect", 1),
              ("game", "fps", "fps_counter", True), ("game", "evo.3", "evo_crystals", 8),
              ("game", "devil_chart_progress", "devil_chart_progress", True),
              ("game", "skeleton_no_exp", "skeleton_no_exp", True),
              ("controls", "layout.1", "button_layout", 1), ("controls", "sprintstays", "sprint_stays", True)]
    la = None
    for page, control, key, value in checks:
        if not la or la.read().get("page") != pages.index(page):
            if la:
                la.close()
            la = Launcher(pkg, env, out, ["--page", page])
        if not la.set_by_click(control, lambda: settings(pkg).get(key) == value):
            errors.append(f"{control} on {page}: {key} is {settings(pkg).get(key)!r}, not {value!r}")
    if settings(pkg).get("dlss_performance_preset_k") is not False:
        errors.append("the launcher lost the DLSS Performance model preference")
    if settings(pkg).get("dlss_ray_reconstruction") is not False:
        errors.append("changing unrelated settings lost the Ray Reconstruction opt-out")
    if not la.set_by_click("Reset to defaults", lambda: settings(pkg).get("render_percent") == 100):
        errors.append("Reset to defaults did not put render_percent back")
    s = settings(pkg)
    for key, value in (("display_mode", "borderless"), ("widescreen", True), ("widescreen_aspect", 169),
                       ("minimap", False), ("render_percent", 100), ("dlss_ray_reconstruction", True), ("dlss_performance_preset_k", True), ("frame_skip", False),
                       ("anisotropic_filtering", 0), ("fps_counter", False), ("evo_crystals", 1), ("button_layout", 0),
                       ("sprint_stays", False), ("devil_chart_progress", False), ("skeleton_no_exp", False),
                       ("launcher_language", "en"), ("release", EU)):
        if s.get(key) != value:
            errors.append(f"after Reset to defaults {key} is {s.get(key)!r}, not {value!r}")
    la.close()
    set_settings(pkg, display_mode="windowed", width=960, height=540, release="")
    results.append(result("settings clicked are saved as the game reads them; Reset to defaults keeps the language and release",
                          errors))

    # a fan translation in mods: listed, chosen, its dub switched off (src/common/translation_packs.h)
    errors = []
    pack = pkg / "mods" / "PTBR-PS2"
    pack.mkdir(parents=True, exist_ok=True)
    (pack / "ptbr_strings.bin").write_bytes(b"CODPTBR1" + bytes(4))  # a catalog of no texts
    la = Launcher(pkg, env, out, ["--page", "game"])
    # its list opened (a closed list's choices are no controls yet), then the pack chosen
    if not la.click_until("translation", lambda: la.control("translation.1", timeout=1)):
        errors.append("the Translation list did not open with the pack in it")
    elif not la.set_by_click("translation.1", lambda: settings(pkg).get("translation") == "PTBR-PS2"):
        errors.append(f"translation.1: translation is {settings(pkg).get('translation')!r}, not 'PTBR-PS2'")
    elif not la.set_by_click("dub", lambda: settings(pkg).get("translation_dub") is False):
        errors.append(f"dub: translation_dub is {settings(pkg).get('translation_dub')!r}, not False")
    la.shot("translation")
    la.close()
    shutil.rmtree(pkg / "mods", ignore_errors=True)
    set_settings(pkg, translation="", translation_dub=True)
    results.append(result("a translation in mods: listed on the Game page, chosen, its dub switched off (translation.png)",
                          errors))

    # 1.11.0: the keyboard's keys on the Controls page (src/common/keys.h): a key clicked waits for the next key
    # pressed, saved as the game reads it (key_<name> = [first, second], only those not at their defaults)
    errors = []
    la = Launcher(pkg, env, out, ["--page", "controls"])

    def keys_saved():
        return {k: v for k, v in settings(pkg).items() if k.startswith("key_")}

    def take(control, key, want, what):
        """control clicked, then key pressed: the keys saved as want"""
        if not la.click(control):
            errors.append(f"{what}: {control} could not be clicked")
            return
        time.sleep(0.3)
        press_key(la.win, *key)
        if not wait(lambda: keys_saved() == want, 4):
            errors.append(f"{what}: the keys saved are {keys_saved()}, not {want}")

    def kept(want, what):
        time.sleep(1.0)
        if keys_saved() != want:
            errors.append(f"{what}: the keys saved are {keys_saved()}, not {want}")

    # J for jump's first key: attack, which had it, left with its second, the left mouse button (1); jump keeps Space
    take("key.a.0", KEY_J, {"key_a": [74, 32], "key_x": [0, 1]}, "J for jump")
    la.shot("keys-taken")
    # Escape stops the wait: the K after it changes nothing
    if la.click("key.x.0"):
        time.sleep(0.3)
        press_key(la.win, *KEY_ESCAPE)
        time.sleep(0.3)
        press_key(la.win, *KEY_K)
        kept({"key_a": [74, 32], "key_x": [0, 1]}, "Escape, then K")
    # the settings menu's key (F10) is not taken, the wait goes on; the right Shift then is, by its side
    if la.click("key.x.1"):
        time.sleep(0.3)
        press_key(la.win, *KEY_F10)
        kept({"key_a": [74, 32], "key_x": [0, 1]}, "F10 for attack")
        press_key(la.win, *KEY_RSHIFT)
        if not wait(lambda: keys_saved().get("key_x") == [0, 161], 4):
            errors.append(f"right Shift for attack: the keys saved are {keys_saved()}")
    # a right-click clears jump's Space (the keycap in sight first: clicked, its wait stopped)
    if la.click("key.a.1"):
        time.sleep(0.3)
        press_key(la.win, *KEY_ESCAPE)
        time.sleep(0.5)
        rect = la.control("key.a.1")
        if rect:
            right_click(la.win, rect)
        if not rect or not wait(lambda: keys_saved().get("key_a") == [74, 0], 4):
            errors.append(f"a right-click on jump's Space: the keys saved are {keys_saved()}")
    la.shot("keys-changed")
    # another page opened while a key waits: the wait is over, a key pressed there or after is not taken
    if la.click("key.y.0"):
        time.sleep(0.3)
        if la.click("page.5") and wait(lambda: la.read().get("page") == 5, 4):
            press_key(la.win, *KEY_K)
            time.sleep(0.5)
            if not (la.click("page.6") and wait(lambda: la.read().get("page") == 6, 4)):
                errors.append("the Controls page did not open again")
            kept({"key_a": [74, 0], "key_x": [0, 161]}, "a key pressed on the Game page after Y's key was clicked")
        else:
            errors.append("the Game page did not open")
    if not la.set_by_click("Default keys", lambda: keys_saved() == {}):
        errors.append(f"Default keys: the keys saved are {keys_saved()}")
    take("key.b.0", KEY_P, {"key_b": [80, 0]}, "P for B")
    if not la.set_by_click("Reset to defaults", lambda: keys_saved() == {}):
        errors.append(f"Reset to defaults: the keys saved are {keys_saved()}")
    la.close()
    results.append(result("the keyboard's keys: taken from a key pressed, saved as the game reads them, moved from the "
                          "action that had one, Escape and the menu's key not taken, cleared by a right-click, put back "
                          "by Default keys and Reset to defaults (keys-taken.png, keys-changed.png)", errors))

    # Set movies lower than music to catch linked sliders.
    errors = []
    la = Launcher(pkg, env, out, ["--page", "game"])
    volumes = (("volume", "volume"), ("music", "music_volume"), ("movievolume", "movie_volume"),
               ("effects", "effects_volume"))
    for control, key in volumes:
        rect = la.focus_slider(control)
        if not rect:
            errors.append(f"{control}: not on the Game page")
            continue
        target = 50 if key == "movie_volume" else 150
        click_at(la.win, rect, target / 200)
        if not wait(lambda: abs((settings(pkg).get(key) or 0) - target) <= 10, 4):
            errors.append(f"{control} near {target}%: {key} saved as {settings(pkg).get(key)}")
    saved = settings(pkg)
    if not 140 <= saved.get("music_volume", 0) <= 160 or not 40 <= saved.get("movie_volume", 0) <= 60:
        errors.append("Music and Movie volume did not keep independent values")
    la.shot("volumes")
    if not la.set_by_click("Reset to defaults", lambda: all(settings(pkg).get(k) == 100 for _, k in volumes)):
        errors.append(f"Reset to defaults: {[settings(pkg).get(k) for _, k in volumes]}")
    la.close()
    results.append(result("the volumes: set by a click along their sliders, saved as the game reads them, put back by "
                          "Reset to defaults (volumes.png)", errors))

    # the camera and mouse on the View page (1.15: beside the camera and distance, as in the settings menu): settings
    # saved as the game reads them, and on the Controls page a mouse button taken by a click of it on the key that waits
    errors = []
    la = Launcher(pkg, env, out, ["--page", "view"])
    if not la.set_by_click("newcam", lambda: settings(pkg).get("new_camera") is True):
        errors.append(f"New camera clicked: new_camera saved as {settings(pkg).get('new_camera')}")
    if not la.set_by_click("locktilt", lambda: settings(pkg).get("lock_tilt") is True):
        errors.append(f"Lock-on tilt clicked: saved as {settings(pkg).get('lock_tilt')}")
    rect = la.focus_slider("framing")
    if not rect:
        errors.append("framing: not on the View page")
    else:
        click_at(la.win, rect, 0.5)
        if not wait(lambda: 9 <= (settings(pkg).get("camera_framing") or 0) <= 11, 4):
            errors.append(f"framing at midpoint: saved as {settings(pkg).get('camera_framing')}")
    if not la.set_by_click("mousecam", lambda: settings(pkg).get("mouse_camera") is True):
        errors.append(f"Mouse camera clicked: mouse_camera saved as {settings(pkg).get('mouse_camera')}")
    rect = la.focus_slider("mousesens")
    if not rect:
        errors.append("mousesens: not on the View page")
    else:
        click_at(la.win, rect, 0.75)  # 10 + 0.75 * 490: about 377
        if not wait(lambda: 350 <= (settings(pkg).get("mouse_sensitivity") or 0) <= 400, 4):
            errors.append(f"mousesens clicked three quarters along: saved as {settings(pkg).get('mouse_sensitivity')}")
    rect = la.focus_slider("mousesmooth")
    if not rect:
        errors.append("mousesmooth: not on the View page")
    else:
        click_at(la.win, rect, 0.75)
        if not wait(lambda: 70 <= (settings(pkg).get("mouse_smoothing") or 0) <= 80, 4):
            errors.append(f"mousesmooth clicked three quarters along: saved as {settings(pkg).get('mouse_smoothing')}")
    la.shot("view-camera-mouse")
    la.close()
    la = Launcher(pkg, env, out, ["--page", "controls"])
    if settings(pkg).get("lock_tilt") is not True or not 9 <= (settings(pkg).get("camera_framing") or 0) <= 11:
        errors.append("reopening the launcher lost the camera settings")
    for moved in ("newcam", "framing", "locktilt", "invx", "mousecam", "mousesens", "mousesmooth"):
        if la.control(moved, 1):
            errors.append(f"{moved} still on the Controls page")
    # the ability's second key, none at first: clicked, then the middle button clicked on it takes it (4), and the
    # lock-on, which had it, is left with C
    if la.click("key.y.1"):
        time.sleep(0.4)
        rect = la.control("key.y.1")
        if rect:
            middle_click(la.win, rect)
        if not rect or not wait(lambda: settings(pkg).get("key_y") == [73, 4] and settings(pkg).get("key_black") == [67, 0], 4):
            errors.append(f"the middle button on the ability's waiting key: key_y {settings(pkg).get('key_y')}, "
                          f"key_black {settings(pkg).get('key_black')}")
    else:
        errors.append("key.y.1 could not be clicked")
    la.shot("mouse")
    if not la.set_by_click("Reset to defaults", lambda: settings(pkg).get("new_camera") is False and
                           settings(pkg).get("mouse_camera") is False and
                           settings(pkg).get("mouse_sensitivity") == 100 and
                           settings(pkg).get("mouse_smoothing") == 0 and "key_y" not in settings(pkg)):
        errors.append(f"Reset to defaults: new_camera {settings(pkg).get('new_camera')}, "
                      f"mouse_camera {settings(pkg).get('mouse_camera')}, "
                      f"mouse_sensitivity {settings(pkg).get('mouse_sensitivity')}, "
                      f"mouse_smoothing {settings(pkg).get('mouse_smoothing')}, key_y {settings(pkg).get('key_y')}")
    la.close()
    results.append(result("the camera and mouse on the View page, none of them left on Controls: New camera, Mouse "
                          "camera, sensitivity and smoothing saved as the game reads them, a mouse button taken by a click of it on the key that waits, moved from "
                          "the action that had it, all put back by Reset to defaults (mouse.png)", errors))

    # the HD texture pack's row
    errors = []
    textures = pkg / "textures"
    textures.mkdir(exist_ok=True)
    for f in textures.glob("*.png"):
        f.unlink()
    la = Launcher(pkg, env, out)
    if not wait(lambda: "None in the textures folder (optional)" in la.statuses(), 5):
        errors.append(f"without pictures: {la.statuses()}")
    la.close()
    for i in range(3):
        (textures / f"{i:016x}-{i:016x}-00000013.png").write_bytes(b"")
    set_settings(pkg, texture_pack=True)
    la = Launcher(pkg, env, out)
    if not wait(lambda: "3 pictures found, in use" in la.statuses(), 5):
        errors.append(f"three pictures: {la.statuses()}")
    la.shot("pack-in-use")
    if not la.set_by_click("homepack", lambda: settings(pkg).get("texture_pack") is False):
        errors.append("the switch did not turn the pack off")
    elif not wait(lambda: "3 pictures found, off: the game's own textures" in la.statuses(), 5):
        errors.append(f"switched off: {la.statuses()}")
    la.close()
    for f in textures.glob("*.png"):
        f.unlink()
    set_settings(pkg, texture_pack=True)
    results.append(result("the HD texture pack's row: none, three found and in use, switched off", errors))

    # the update row in every language: its words end before its buttons, the note under both
    errors = []

    def cross(a, b):
        return min(a[2], b[2]) > max(a[0], b[0]) and min(a[3], b[3]) > max(a[1], b[1])

    for code in ("en", "de", "es", "fr", "it", "pt-BR", "ru"):
        set_settings(pkg, launcher_language=code)
        for show, mark, name in (("9.99.0", "9.99.0", "available"), ("9.99.0,failed", "12007", "failed")):
            la = Launcher(pkg, env, out, more_env={"CV_UPDATE_SHOW": show})

            def row():
                c = la.read().get("controls", {})
                words = [v for k, v in c.items() if k.startswith("status:") and mark in k]
                parts = [c.get("update.notes"), c.get("update.apply"), c.get("update.note")]
                return (words[0], *parts) if words and all(parts) else None

            got = wait(row, 8)
            if not got:
                errors.append(f"{code}, {name}: the update row is not there ({la.statuses()})")
            else:
                words, notes, apply, note = got
                if cross(words, notes) or cross(words, apply):
                    errors.append(f"{code}, {name}: the words {words} run into the buttons {notes} {apply}")
                if words[3] - words[1] > 44:
                    errors.append(f"{code}, {name}: the words {words} are broken into more than two lines")
                if cross(note, words) or cross(note, notes) or cross(note, apply):
                    errors.append(f"{code}, {name}: the note {note} is over the row ({words}, {notes}, {apply})")
                if notes[2] > apply[0] or apply[1] != notes[1]:
                    errors.append(f"{code}, {name}: the buttons are not side by side ({notes}, {apply})")
            # the pack's row above it: its words before its button
            c = la.read().get("controls", {})
            button = c.get("pack.open")  # no pictures in the textures folder: Open textures folder
            pack = [v for k, v in c.items() if k.startswith("status:") and button and v[1] < button[3] and v[3] > button[1]]
            if not pack:
                errors.append(f"{code}, {name}: the pack's row is not there")
            elif cross(pack[0], button) or pack[0][2] > button[0]:
                errors.append(f"{code}: the pack row's words {pack[0]} run into its button {button}")
            if not la.shot(f"update-{code}" + ("" if name == "available" else "-failed")):
                errors.append(f"{code}: no picture of the update row")
            la.close()
    set_settings(pkg, launcher_language="en")
    results.append(result("the update row in every language: its words end before its buttons, on offer and failed "
                          "(update-<language>.png)", errors))

    # the Desktop shortcut row: a shortcut to this launcher, its icon made from the game's own files
    errors = []
    desk = pkg / "shortcut-test"
    shutil.rmtree(desk, ignore_errors=True)
    desk.mkdir()
    icon = pkg / ("castlevania.png" if LINUX else "castlevania.ico")
    icon.unlink(missing_ok=True)
    made = desk / ("castlevania-cod-pc.desktop" if LINUX else "Castlevania Curse of Darkness.lnk")
    la = Launcher(pkg, env, out, ["--page", "game"], more_env={"CV_SHORTCUT_DIR": str(desk)})
    if not la.click_until("shortcut", made.is_file):
        errors.append(f"Create made no {made.name} in the desktop's folder")
    la.shot("shortcut")
    la.close()
    launcher_exe = pkg / ("CastlevaniaLauncher" + EXE)
    own_icon = release.is_dir() and not LINUX  # a Windows dev build's programs have the crest in them
    if made.is_file() and LINUX:
        entry = dict(l.split("=", 1) for l in made.read_text(encoding="utf-8").splitlines() if "=" in l)
        menu = desk / "applications" / made.name
        if not menu.is_file() or menu.read_text(encoding="utf-8") != made.read_text(encoding="utf-8"):
            errors.append("no desktop entry in the applications folder like the desktop's")
        if entry.get("Exec") != f'"{launcher_exe}"' or entry.get("Path") != str(pkg) or entry.get("Type") != "Application":
            errors.append(f"the desktop entry starts {entry.get('Exec')} in {entry.get('Path')}, not the launcher in its folder")
        if entry.get("Icon") != str(icon):
            errors.append(f"the desktop entry's icon is {entry.get('Icon')}, not {icon}")
        if not os.access(made, os.X_OK):
            errors.append("the desktop entry may not be run")
        if not icon.is_file() or icon.read_bytes()[:8] != b"\x89PNG\r\n\x1a\n":
            errors.append(f"{icon.name} is no PNG")
    elif made.is_file():
        script = ("$s = (New-Object -ComObject WScript.Shell).CreateShortcut($env:CV_SHORTCUT_FILE); "
                  "$s.TargetPath; $s.WorkingDirectory; $s.IconLocation")
        got = subprocess.run(["powershell", "-NoProfile", "-Command", script], capture_output=True, text=True,
                             env=dict(os.environ, CV_SHORTCUT_FILE=str(made))).stdout.splitlines()
        got += [""] * (3 - len(got))
        same = lambda a, b: os.path.normcase(os.path.normpath(a)) == os.path.normcase(os.path.normpath(str(b)))  # noqa: E731
        if not same(got[0], launcher_exe) or not same(got[1], pkg):
            errors.append(f"the shortcut starts {got[0]} in {got[1]}, not the launcher in its folder")
        if not own_icon and not same(got[2].rsplit(",", 1)[0], icon):
            errors.append(f"the shortcut's icon is {got[2]}, not {icon}")
        data = icon.read_bytes() if icon.is_file() else b""
        if not own_icon:
            count = int.from_bytes(data[4:6], "little") if data[:4] == bytes([0, 0, 1, 0]) and len(data) >= 6 else 0
            if len(data) < 6 + 16 * count:  # the list of pictures cut short
                count = 0
            sizes = [data[6 + 16 * i] or 256 for i in range(count)]
            if sizes != [256, 48, 32, 16]:
                errors.append(f"{icon.name} has the sizes {sizes}, not 256, 48, 32 and 16")
            else:
                at = int.from_bytes(data[6 + 12:6 + 16], "little")
                head = data[at:at + 40]
                width, height, bits = (int.from_bytes(head[4:8], "little"), int.from_bytes(head[8:12], "little"),
                                       int.from_bytes(head[14:16], "little"))
                pixels = data[at + 40:at + 40 + 256 * 256 * 4]
                seen = sum(1 for a in pixels[3::4] if a > 128)
                if (width, height, bits) != (256, 512, 32) or len(pixels) != 256 * 256 * 4:
                    errors.append(f"{icon.name}'s first picture is {width} x {height} at {bits} bits")
                elif not 256 * 256 // 5 < seen:
                    errors.append(f"{icon.name}'s picture is all but empty ({seen} pixels that show)")
                elif len(set(pixels[0::64])) < 8:
                    errors.append(f"{icon.name}'s picture is one flat colour")
    results.append(result("the Desktop shortcut row: a shortcut to the launcher, its icon the crest from the game's "
                          "files (shortcut.png)", errors))

    # the Game files page's verdicts
    errors = []
    junk = pkg / "assets" / "not a disc.iso"
    junk.write_bytes(bytes(4096))
    other = Path(sys.argv[sys.argv.index("--other") + 1]).resolve() if "--other" in sys.argv else None
    if other:
        link(other)
    la = Launcher(pkg, env, out, ["--page", "files"])
    want = [f"{usa.name}  -  USA release (patched header), ready", f"{eu.name}  -  European release, ready",
            f"{junk.name}  -  not an Xbox disc image"]
    if other:
        want.append(f"{other.name}  -  another release, only the USA and European ones work")
    wait(lambda: all(w in la.statuses() for w in want), 10)
    for w in want:
        if w not in la.statuses():
            errors.append(f"no \"{w}\" (it says {la.statuses()})")
    la.shot("files")
    la.close()
    junk.unlink()
    if other:
        (pkg / "assets" / other.name).unlink()
    results.append(result("the Game files page: each copy's verdict (files.png)", errors))

    # no graphics that run the game
    la = Launcher(pkg, env, out, more_env={"CV_NO_D3D12": "1"})
    warning = "No Vulkan" if LINUX else "No Direct3D 12"
    seen = wait(lambda: warning in la.statuses(), 5)
    la.shot("no-d3d12")
    la.close()
    results.append(result(f"CV_NO_D3D12=1: the home page says \"{warning}\"", [] if seen else [f"it says {la.statuses()}"]))

    # the game executables follow the setting
    results.append(game_follows(pkg, env, USA, EU, EU))
    results.append(game_follows(pkg, env, EU, USA, USA))
    results.append(game_follows(pkg, env, USA, "", USA))
    results.append(game_follows(pkg, env, EU, "", EU))

    failed = any(not r["ok"] for r in results)
    cvtest.report(out, "launcher", results, failed)
    for r in results:
        print(f"{'ok  ' if r['ok'] else 'FAIL'} {r['label']}" + "".join(f"\n       {e}" for e in r["errors"]))
    print(f"{'FAILED' if failed else 'passed'}: {out / 'report.md'}")
    if not failed and "--keep" not in sys.argv:
        shutil.rmtree(root, ignore_errors=True)  # the links go, the player's discs stay
    else:
        print(f"kept: {pkg}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
