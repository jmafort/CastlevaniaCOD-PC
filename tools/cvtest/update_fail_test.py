"""The launcher's own update (launcher.cpp's Updater) where it fails, against a GitHub of the test's own on 127.0.0.1
(download_server.py: its release list names a "9.9.9" whose package the server sends), without the internet: each
failure says which step failed, leaves the install as it was (its version.txt, its launcher, no package, part or
unpacked folder under update/), and the install can update afterwards. update_test.py is the update that works, from
the real GitHub.

The release list's server is named by CV_UPDATE_FROM, which only the launcher built for the tests knows
(CMakeLists.txt's CastlevaniaLauncherTest, never packed): it replaces the package's launcher in the test's install and
in the package the server sends. The package's own launcher, the one players get, is shown to ask that server nothing.

usage: python -I tools/cvtest/update_fail_test.py <package> --launcher <CastlevaniaLauncherTest> [--keep] [--only <a,b>]
<package> is release.bat's zip or tools/linux/release.sh's .tar.xz: installed outside this repository (TEMP or /tmp),
marked 1.0.0, a player's files in it, then, by --update-apply (check.txt: the state, the failure's name, the sentence)
and, for a close, the window (Home, Update):
  - normal-ignores: the package's own launcher, CV_UPDATE_FROM set to the test's server: the server asked nothing
    (it asks GitHub's API, once, as a player's would: --update-check only, nothing downloaded)
  - cut-once: the package's download cut at 80% once: continued (Range, 206) and put in place
  - cut-always: cut at 80% every time: "cut", the install untouched, and an update after it goes through
  - wrong-size, wrong-sha256: the package not the size or SHA-256 the release list gives: "digest", and nothing of it
    left under update/ (a package never lies there unchecked)
  - unpack: a package that is not an archive (its size and SHA-256 as listed): "unpack" (Windows, round 6: refused
    by tar and then by the launcher's own reader, "unzip", update/download-trace.txt saying both)
  - incomplete: an archive without the launcher and the game: "package" ("nothing was changed")
  - place: a package with a changed nested file and new nested files and folders, a file the update must move held
    (Windows: open; Linux: its folder read-only), so the placement fails halfway: "place", the install afterwards byte
    for byte the one from before, no folder of the update's left
  - version-fail: the same package, version.txt not writable beside (version.txt.new a folder): "place", the install
    byte for byte the one from before (through 1.15.1's first build version.txt was truncated and written unchecked)
  - undo-fails: the same, and the roll-back made to fail (CV_TEST_UNDO_FAILS, the test launcher alone): "rollback",
    the sentence names update/previous, and the file not put back is there, whole; kept-backup: the next update keeps
    that backup (as previous-1) rather than deleting it, and goes through
  - game-running: the game's program running from the install (Windows: its exe held open; Linux: a stand-in process
    run as its Castlevania): "Close the game before updating."
  - two-launchers: a second launcher's update while the first downloads: "busy", nothing asked; the first's update
    whole; two-launchers-killed: the first killed during its download, the second's update then goes through
  - restart: Update in the window: the launcher started after it is the new one, from the game's folder (through
    1.15.1's first build Linux's started the one from before the update, out of update/previous)
  - bypass: CV_UPDATE_FROM in a form that reads as 127.0.0.1 but names another host: refused, nothing asked
  - closed-lookup: the window closed while the release list's server never answers: gone within seconds (through
    1.15.1's first build the close waited for the lookup: WinINet's 30 s, curl's 300)
  - closed-download: the window closed while the package's download stalls: gone within seconds, nothing placed, no
    part; closed-unpack: closed while tar unpacks a large package: tar ended, gone within seconds, nothing placed,
    no unpacked folder (through 1.15.1's first build Linux's close waited for tar and then put the update in place)
  - Linux, with curl and with wget alone (tls-*): the release list on https (the test's certificate trusted by
    CURL_CA_BUNDLE and a WGETRC alone): it redirected to an http address, or naming a package on http: "refused", the
    http address asked NOTHING; on https all the way the update goes through
  - round 4 (the re-check): version-fail now fails the version file's close (CV_TEST_VERSION_FAILS, the test
    launcher's), a version.txt.new of a player's kept; kept-entries: a link that leads nowhere (Linux), an empty folder
    and a version.txt.new folder each as they were after the roll-back; walk-fails: a staged folder that cannot be read
    during the placement (Linux: a folder of mode 000 in the package; Windows: CV_TEST_WALK_FAILS): "place", byte for
    byte as before; undo-fails says the update is not installed, not everything put back, where to look and the
    roll-back's own error; two-launchers-readonly: update/lock read-only, the second still "busy"; lock-shared
    (Linux): the lock file made 0666; place-held: a Play holding update/place-lock, "Close the game"; game-readonly
    (Windows): a read-only Castlevania.exe is "place" with error 5, not "Close the game"; play-placing (with --disc
    <the USA disc>): Play while files are placed refused, no game started; window-open: a window left open across
    another launcher's update says up to date and downloads nothing; staged-link, not-executable (Linux): a link in the
    package, programs without x bits, refused, nothing moved; mods-kept: mods never touched
  - round 5 (the re-check of round 4): place-held now says another launcher window is busy (the lock), not "Close
    the game"; lock-readers: another program reading both lock files (Windows also one sharing nothing): a
    download (--download-framegen) and an update go on; lock-odd (Linux): a FIFO, then a folder, at their names:
    both go on, nothing waits; note-replaced: a note the update copied replaced by a player's file before a later
    failure (CV_TEST_PLACE_WAIT, the test launcher's): the player's file kept, "rollback", everything else as
    before; with --disc, play-readers: Play while another program holds update/place-lock (Linux a FIFO there)
    starts the game; prepare-placing (Windows): Play with shaders to prepare while files are placed starts
    nothing, the preparation included, then or after
The snapshot an install is compared by is every entry but update/: files by SHA-256 and mode, links by their target,
folders (an empty one too). The report is in out/test/update-fail-<time>; the install is deleted after a run that
passed, unless --keep.
usage: ... [--disc <the USA disc image>]
"""
import hashlib
import io
import json
import os
import random
import shutil
import signal
import stat
import subprocess
import sys
import tarfile
import tempfile
import time
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # cvtest.py beside this (python -I leaves it off)
import cvtest  # noqa: E402
import download_server  # noqa: E402
import launcher_test  # noqa: E402

LINUX = cvtest.LINUX
LAUNCHER = "CastlevaniaLauncher" + cvtest.EXE
TAG = "9.9.9"
ASSET = f"CastlevaniaCOD-PC-{TAG}" + ("-linux.tar.xz" if LINUX else ".zip")
STATES = ["idle", "off", "developer", "checking", "unreachable", "busy", "up-to-date", "available", "downloading",
          "installing", "restart", "failed", "no-lookup"]  # launcher.cpp's UpdateState, in its order
BUSY = "Another launcher window is busy with this"
ROLLBACK_WHERE = "update/previous" if LINUX else "update\\previous"


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def file_sha(p):
    return sha256(p.read_bytes()) if p.exists() else ""


def archive(entries, padding_first=0):
    """a package of these files ({path: bytes}), this system's kind, the padding (a large file that unpacks slowly)
    first when asked"""
    out = io.BytesIO()
    pad = bytes(random.Random(5).randbytes(padding_first)).translate(bytes(range(16)) * 16) if padding_first else b""
    if LINUX:
        with tarfile.open(fileobj=out, mode="w:xz", preset=0) as t:
            for name, data in ([("CastlevaniaCOD-PC/zz-padding.bin", pad)] if pad else []) + list(entries.items()):
                info = tarfile.TarInfo(name)
                info.size = len(data)
                info.mode = 0o755
                t.addfile(info, io.BytesIO(data))
    else:
        with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=1) as z:
            for name, data in ([("CastlevaniaCOD-PC/zz-padding.bin", pad)] if pad else []) + list(entries.items()):
                z.writestr(name, data)
    return out.getvalue()


def repack(package, replace, add=(), modes=None, extra=()):
    """the package's archive again, its files at the names in replace ({name's end: bytes}) given those bytes, and the
    files in add ({path: bytes}) put in too; Linux: modes ({name's end: mode}) changes those files' modes, and extra
    ([tarfile.TarInfo, bytes or None]) adds entries of other kinds (a folder of mode 000, a link)"""
    out = io.BytesIO()
    if LINUX:
        with tarfile.open(package) as tin, tarfile.open(fileobj=out, mode="w:xz", preset=0) as tout:
            for m in tin.getmembers():
                f = tin.extractfile(m) if m.isfile() else None
                data = f.read() if f else None
                for end, new in replace.items():
                    if m.isfile() and m.name.endswith("/" + end):
                        data = new
                        m.size = len(new)
                for end, mode in (modes or {}).items():
                    if m.isfile() and m.name.endswith("/" + end):
                        m.mode = mode
                tout.addfile(m, io.BytesIO(data) if data is not None else None)
            for name, data in dict(add).items():
                info = tarfile.TarInfo(name)
                info.size = len(data)
                info.mode = 0o644
                tout.addfile(info, io.BytesIO(data))
            for info, data in extra:
                tout.addfile(info, io.BytesIO(data) if data is not None else None)
    else:
        with zipfile.ZipFile(package) as zin, zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=1) as zout:
            for info in zin.infolist():
                data = zin.read(info)
                for end, new in replace.items():
                    if info.filename.endswith("/" + end):
                        data = new
                zout.writestr(info, data)
            for name, data in dict(add).items():
                zout.writestr(name, data)
    return out.getvalue()


class Install:
    def __init__(self, package, root, test_launcher):
        self.root = root
        if package.name.endswith(".tar.xz"):
            with tarfile.open(package) as tf:
                tf.extractall(root, filter="tar")
        else:
            with zipfile.ZipFile(package) as z:
                z.extractall(root)
        self.game = next(p.parent for p in root.rglob(LAUNCHER) if p.is_file())
        # the package's own launcher (a player's) kept aside; the test launcher in its place
        self.normal = (self.game / LAUNCHER).read_bytes()
        self.test = test_launcher.read_bytes()
        (self.game / LAUNCHER).write_bytes(self.test)
        if LINUX:
            (self.game / LAUNCHER).chmod(0o755)
        self.mark()
        self.mine = {"castlevania.toml": b'update_check = true\nlauncher_language = "en"\n',
                     "hdd/update-test-save.bin": os.urandom(4096)}
        for rel, data in self.mine.items():
            (self.game / rel).parent.mkdir(parents=True, exist_ok=True)
            (self.game / rel).write_bytes(data)
        self.launcher_sha = file_sha(self.game / LAUNCHER)

    def mark(self):
        (self.game / "version.txt").write_text("1.0.0\n", encoding="utf-8")

    def env(self, server_base, more=None):
        env = {k: v for k, v in os.environ.items() if not k.startswith(("XBE_", "CV_"))}
        env["CV_UPDATE_FROM"] = server_base
        env.update(more or {})
        return env

    def start_apply(self, server_base, more=None, arg="--update-apply"):
        return subprocess.Popen([str(self.game / LAUNCHER), arg], cwd=self.game, env=self.env(server_base, more),
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def report(self):
        check = self.game / "update" / "check.txt"
        lines = check.read_text(encoding="utf-8", errors="replace").splitlines() if check.exists() else []
        f = lines[0].split() if lines else []
        state = STATES[int(f[0])] if f and f[0].isdigit() and int(f[0]) < len(STATES) else "?"
        return {"state": state, "kind": f[5] if len(f) > 5 else "?", "error": f[4] if len(f) > 4 else "",
                "sentence": lines[1] if len(lines) > 1 else ""}

    def apply(self, server_base, timeout=600, more=None, arg="--update-apply"):
        """--update-apply: exit code, the state's name, the failure's name, the sentence"""
        (self.game / "update" / "check.txt").unlink(missing_ok=True)
        proc = self.start_apply(server_base, more, arg)
        try:
            code = proc.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            proc.kill()
            code = None
        return dict(self.report(), code=code)

    def snapshot(self):
        """every entry of the install but update/ (the launcher's own folder): a file by its SHA-256 and its mode
        (Linux: its permission bits; Windows: its read-only mark), a link by where it leads (one that leads nowhere
        too), and its folders, an empty one too. Nothing else left out: a version.txt.new of a player's or an earlier
        attempt's is the install's too"""
        files, folders = {}, set()
        for p in self.game.rglob("*"):
            rel = p.relative_to(self.game).as_posix()
            if rel == "update" or rel.startswith("update/"):
                continue
            if p.is_symlink():
                files[rel] = "link " + os.readlink(p)
            elif p.is_dir():
                folders.add(rel)
            elif p.is_file():
                st = p.stat()
                mode = oct(stat.S_IMODE(st.st_mode)) if LINUX else ("ro" if st.st_file_attributes & 1 else "rw")
                files[rel] = f"{file_sha(p)} {mode}"
        return files, folders

    def same_as(self, before, errors):
        """the install byte for byte as in the snapshot before (its files, their modes, its links and folders)"""
        files, folders = self.snapshot()
        changed = sorted(r for r in before[0] if files.get(r) != before[0][r])
        new = sorted(set(files) - set(before[0]))
        new_folders = sorted(folders - before[1])
        gone_folders = sorted(before[1] - folders)
        if changed:
            errors.append(f"not as before (missing, changed or another mode): {changed[:6]}")
        if new:
            errors.append(f"left by the update: {new[:6]}")
        if new_folders:
            errors.append(f"folders left by the update: {new_folders[:6]}")
        if gone_folders:
            errors.append(f"folders that were there are gone: {gone_folders[:6]}")
        return not (changed or new or new_folders or gone_folders)

    def untouched(self, errors, package_may_stay=False, window=False, more_allowed=()):
        """the install as it was: 1.0.0, its launcher, the player's files (but the settings file, which the window
        itself saves), nothing half there under update/ (the package checked whole may stay after a failure later
        than its download: as through 1.15.0)"""
        v = (self.game / "version.txt").read_text(encoding="utf-8").strip() if (self.game / "version.txt").exists() else ""
        if v != "1.0.0":
            errors.append(f"version.txt says {v or 'nothing'}, not 1.0.0: the update was put in place")
        if file_sha(self.game / LAUNCHER) != self.launcher_sha:
            errors.append("the launcher is not the one that was there")
        for rel, data in self.mine.items():
            if window and rel == "castlevania.toml":
                continue
            if not (self.game / rel).exists() or (self.game / rel).read_bytes() != data:
                errors.append(f"{rel} changed")
        upd = self.game / "update"
        left = sorted(p.name for p in upd.iterdir()) if upd.is_dir() else []
        # the install's locks (held only while a launcher works) and the backups stay
        allowed = {"check.txt", "lock", "place-lock"} | set(more_allowed) | ({ASSET} if package_may_stay else set())
        bad = [n for n in left if n not in allowed and not n.startswith("previous")]
        if bad:
            errors.append(f"left under update/: {bad}")


def kernel32():
    import ctypes
    from ctypes import wintypes
    k = ctypes.WinDLL("kernel32", use_last_error=True)
    k.CreateFileW.restype = wintypes.HANDLE
    k.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, wintypes.LPVOID, wintypes.DWORD,
                              wintypes.DWORD, wintypes.HANDLE]
    k.CloseHandle.argtypes = [wintypes.HANDLE]
    k.LockFileEx.argtypes = [wintypes.HANDLE, wintypes.DWORD, wintypes.DWORD, wintypes.DWORD, wintypes.DWORD,
                             ctypes.c_void_p]
    k.LockFileEx.restype = wintypes.BOOL
    return k


def win_open(k, path, access, share):
    """CreateFileW, OPEN_ALWAYS: its handle, or OSError"""
    import ctypes
    h = k.CreateFileW(str(path), access, share, None, 4, 0x80, None)
    if h in (None, ctypes.c_void_p(-1).value):
        raise OSError(f"{path} not opened: error {ctypes.get_last_error()}")
    return h


class HeldLock:
    """one of the install's lock files held by the test as a launcher holds it (round 5: Windows, opened with every
    sharing and its first byte locked by LockFileEx; Linux, flock), until release"""

    def __init__(self, path):
        path.parent.mkdir(parents=True, exist_ok=True)
        if LINUX:
            import fcntl
            self.fd = os.open(path, os.O_RDWR | os.O_CREAT, 0o666)
            fcntl.flock(self.fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        else:
            import ctypes
            self.k = kernel32()
            # GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | WRITE | DELETE
            self.h = win_open(self.k, path, 0xC0000000, 7)
            self.at = ctypes.create_string_buffer(32)  # an OVERLAPPED, offset 0
            # LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, one byte
            if not self.k.LockFileEx(self.h, 3, 0, 1, 0, self.at):
                e = ctypes.get_last_error()
                self.k.CloseHandle(self.h)
                raise OSError(f"{path} not locked: error {e}")

    def release(self):
        if LINUX:
            os.close(self.fd)
        else:
            self.k.CloseHandle(self.h)


class Reader:
    """another program (an antivirus, a backup, a sync program) holding one of the install's lock files open, not a
    launcher: a plain read; share_none (Windows), opened to read with no sharing at all"""

    def __init__(self, path, share_none=False):
        path.parent.mkdir(parents=True, exist_ok=True)
        self.h = self.f = None
        if share_none:
            self.k = kernel32()
            self.h = win_open(self.k, path, 0x80000000, 0)  # GENERIC_READ, no sharing
        else:
            path.touch()
            self.f = open(path, "rb")

    def release(self):
        if self.f:
            self.f.close()
        if self.h:
            self.k.CloseHandle(self.h)


def game_pids(game):
    """the game's programs running from this install (Castlevania, CastlevaniaEU): their pids"""
    names = ("Castlevania", "CastlevaniaEU")
    if LINUX:
        out = []
        for d in Path("/proc").iterdir():
            try:
                exe = os.readlink(d / "exe") if d.name.isdigit() else ""
            except OSError:
                continue
            if exe.startswith(str(game)) and Path(exe).name in names:
                out.append(int(d.name))
        return out
    r = subprocess.run(["powershell", "-NoProfile", "-Command",
                        "Get-Process Castlevania,CastlevaniaEU -ErrorAction SilentlyContinue | "
                        "ForEach-Object { \"$($_.Id)|$($_.Path)\" }"], capture_output=True, text=True)
    return [int(pid) for pid, _, path in (line.strip().partition("|") for line in r.stdout.splitlines())
            if pid.isdigit() and path.lower().startswith(str(game).lower())]


class Window(launcher_test.Launcher):
    """the launcher's window with its update check on (launcher_test's turns it off), asked of the test's server"""

    def __init__(self, inst, server_base, more=None):
        self.pkg, self.out = inst.game, None
        self.state = inst.game / "launcher-state.json"
        self.state.unlink(missing_ok=True)
        env = dict(inst.env(server_base, more), CV_LAUNCHER_STATE=str(self.state), XBE_BACKGROUND="1")
        if LINUX:
            env["DISPLAY"] = cvtest.display()
        self.proc = subprocess.Popen([str(inst.game / LAUNCHER)], cwd=inst.game, env=env, stdout=subprocess.DEVNULL,
                                     stderr=subprocess.DEVNULL)
        try:
            self.win = launcher_test.wait(lambda: cvtest.find_window(self.proc.pid), 30)
        except BaseException:
            self.close()
            raise

    def close_now(self):
        """its window closed as a player closes it: the seconds it took to end, None when it did not within 30"""
        started = time.time()
        if LINUX:
            os.kill(self.proc.pid, signal.SIGTERM)  # SDL's quit, the launcher's own process alone
        else:
            cvtest.close_window(self.proc, self.win)
        try:
            self.proc.wait(timeout=30)
            return round(time.time() - started, 1)
        except subprocess.TimeoutExpired:
            return None


def launcher_paths(game):
    """the launchers running from this install (its folder or below): [(pid, the program's path)]"""
    out = []
    if LINUX:
        for d in Path("/proc").iterdir():
            try:
                exe = os.readlink(d / "exe") if d.name.isdigit() else ""
            except OSError:
                continue
            if exe.startswith(str(game)) and Path(exe).name == LAUNCHER:
                out.append((int(d.name), exe))
        return out
    r = subprocess.run(["powershell", "-NoProfile", "-Command",
                        "Get-Process CastlevaniaLauncher -ErrorAction SilentlyContinue | "
                        "ForEach-Object { \"$($_.Id)|$($_.Path)\" }"], capture_output=True, text=True)
    for line in r.stdout.splitlines():
        pid, _, path = line.strip().partition("|")
        if path.lower().startswith(str(game).lower()):
            out.append((int(pid), path))
    return out


def release_list(base, path, data, size=None, digest=None):
    return json.dumps([{
        "tag_name": "v" + TAG, "draft": False, "prerelease": False, "published_at": "2026-12-01T00:00:00Z",
        "html_url": f"{base}/notes", "assets": [{
            "name": ASSET, "browser_download_url": f"{base}/{path}", "size": len(data) if size is None else size,
            "digest": "sha256:" + (digest or sha256(data))}]}]).encode()


def kill_tools(base):
    """Linux: the tools a killed launcher left running (curl, wget, tar), by the server's address they were given"""
    if LINUX:
        subprocess.run(["pkill", "-f", "--", base], capture_output=True)


def main():
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="replace")
    valued = ("--only", "--launcher", "--disc")
    args = [a for i, a in enumerate(sys.argv[1:], 1) if not a.startswith("--") and sys.argv[i - 1] not in valued]
    if len(args) != 1 or "--launcher" not in sys.argv:
        print(__doc__)
        return 2
    only = set(sys.argv[sys.argv.index("--only") + 1].split(",")) if "--only" in sys.argv else set()
    disc_arg = sys.argv[sys.argv.index("--disc") + 1] if "--disc" in sys.argv else ""
    if disc_arg and not Path(disc_arg).is_file():
        disc_arg = ""
    package = Path(args[0]).resolve()
    test_launcher = Path(sys.argv[sys.argv.index("--launcher") + 1]).resolve()
    if not test_launcher.is_file():
        print(f"no test launcher at {test_launcher} (CMakeLists.txt's CastlevaniaLauncherTest: build it beside the "
              f"launcher)")
        return 2
    out = cvtest.REPO / "out" / "test" / f"update-fail-{time.strftime('%Y%m%d-%H%M%S')}"
    out.mkdir(parents=True)
    root = Path(tempfile.gettempdir()).resolve() / f"cvtest-update-fail-{time.strftime('%Y%m%d-%H%M%S')}"
    root.mkdir(parents=True)
    inst = Install(package, root, test_launcher)
    print(f"installed into {inst.game} (the test launcher {test_launcher.name} in place of the package's)", flush=True)
    inner = "CastlevaniaCOD-PC/"
    # the package as the server sends it: the test launcher in it too (the launcher started after an update asks the
    # test's server, never GitHub)
    good = repack(package, {LAUNCHER: inst.test})
    # a package that changes a nested file and brings new nested files and folders (the placement's roll-back cases)
    nested = next(p for p in sorted(inst.game.rglob("*")) if p.is_file() and len(p.relative_to(inst.game).parts) > 1
                  and p.relative_to(inst.game).parts[0] not in ("update", "hdd", "assets", "textures", "logs")
                  and not (p.relative_to(inst.game).parts[0] == "compiler" and p.relative_to(inst.game).parts[1] == "work"))
    nested_rel = nested.relative_to(inst.game).as_posix()
    changed = repack(package, {LAUNCHER: inst.test, nested_rel: nested.read_bytes() + b"\nchanged by the update\n"},
                     add={inner + "newfolder/deeper/new-file.txt": b"a new nested file\n",
                          inner + f"{Path(nested_rel).parent.as_posix()}/new-beside.txt": b"a new file in a folder there\n"})
    files = {"good-" + ASSET: good,
             "changed-" + ASSET: changed,
             "broken-" + ASSET: random.Random(38).randbytes(200000),
             "incomplete-" + ASSET: archive({inner + "readme.txt": b"no launcher, no game\n"}),
             # round 4: a package bringing a file into mods, the player's translations' folder (never touched)
             "mods-" + ASSET: repack(package, {LAUNCHER: inst.test},
                                     add={inner + "mods/PTBR-PS2/words.txt": b"the package's, never placed\n"})}
    if LINUX:
        def entry(name, kind, mode, target=""):
            info = tarfile.TarInfo(inner + name)
            info.type, info.mode, info.linkname = kind, mode, target
            return info
        locked_data = b"in a locked folder"
        locked_file = entry("zz-locked/inner.txt", tarfile.REGTYPE, 0o644)
        locked_file.size = len(locked_data)
        # a folder of mode 000 (tar sets the mode once the file in it is out): the placement cannot read it
        files["locked-" + ASSET] = repack(package, {LAUNCHER: inst.test}, extra=[
            (entry("zz-locked", tarfile.DIRTYPE, 0o000), None), (locked_file, locked_data)])
        # a link among the package's files (to another of them): not the port's
        files["linked-" + ASSET] = repack(package, {LAUNCHER: inst.test}, add={inner + "readme-38.txt": b"a file\n"},
                                          extra=[(entry("zz-link.txt", tarfile.SYMTYPE, 0o777, "readme-38.txt"), None)])
        # the two programs without their x bits
        files["noexec-" + ASSET] = repack(package, {LAUNCHER: inst.test}, modes={LAUNCHER: 0o644, "Castlevania": 0o644})
    if not only or "closed-unpack" in only:
        # a whole package (the launcher and the game in it) that unpacks slowly: a finished unpack could be placed
        game_exe = "Castlevania" + cvtest.EXE
        files["large-" + ASSET] = archive({inner + "readme.txt": b"a large package\n", inner + LAUNCHER: inst.test,
                                           inner + game_exe: (inst.game / game_exe).read_bytes()},
                                          padding_first=600 << 20)
    tls = None
    tls_env = {}
    if LINUX and (not only or any(o.startswith("tls") for o in only)):
        tls_dir = root / "tls"
        tls_dir.mkdir()
        made = subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "2", "-subj",
                               "/CN=127.0.0.1", "-addext", "subjectAltName=IP:127.0.0.1", "-keyout",
                               str(tls_dir / "key.pem"), "-out", str(tls_dir / "cert.pem")], capture_output=True)
        if made.returncode == 0:
            tls = (str(tls_dir / "cert.pem"), str(tls_dir / "key.pem"))
            (tls_dir / "wgetrc").write_text(f"ca_certificate = {tls_dir / 'cert.pem'}\n", encoding="utf-8")
            tls_env = {"CURL_CA_BUNDLE": tls[0], "WGETRC": str(tls_dir / "wgetrc")}
    server = download_server.Server(files, tls=tls)
    results = []

    def case(name, label, run):
        if only and name not in only:
            return
        server.clear()
        server.releases_mode = ""
        (inst.game / "update" / ASSET).unlink(missing_ok=True)  # a package left by the case before (checked whole)
        errors, notes = [], []
        try:
            run(errors, notes)
        except Exception as e:  # noqa: BLE001 - a case that broke is its failure, the others still run
            errors.append(f"{type(e).__name__}: {e}")
        print(f"  {'ok  ' if not errors else 'FAIL'} {name}: {'; '.join(notes)}" +
              "".join(f"\n       {e}" for e in errors), flush=True)
        results.append({"step": "update-fail", "label": f"{name}: {label}", "ok": not errors, "errors": errors,
                        "warnings": notes})
        inst.mark()

    def serve(path_name, options="-", base=None, asset_base=None, **kw):
        server.releases_json = release_list(asset_base or base or server.base, f"{options}/{path_name}",
                                            files[path_name], **kw)

    def updates_after(errors, notes):
        """the install still able to update: the good package, put in place"""
        serve("good-" + ASSET)
        r = inst.apply(server.base)
        v = (inst.game / "version.txt").read_text(encoding="utf-8").strip()
        if r["code"] != 0 or v != TAG or r["state"] != "restart":
            errors.append(f"the update after it did not go through: {r}, version.txt {v}")
        else:
            notes.append("an update after it went through")

    def failing(kind, sentence_has, package_may_stay=False, after=False, more_allowed=()):
        def check(r, errors, notes):
            notes.append(f"exit {r['code']}, {r['state']}, {r['kind']} {r['error']}: \"{r['sentence']}\"")
            if r["code"] == 0 or r["state"] != "failed" or r["kind"] != kind:
                errors.append(f"{kind} wanted")
            if sentence_has not in r["sentence"]:
                errors.append(f"the sentence does not say \"{sentence_has}\"")
            inst.untouched(errors, package_may_stay, more_allowed=more_allowed)
            if after and not errors:
                updates_after(errors, notes)
        return check

    def normal_ignores(errors, notes):
        # item 1 of the second review: CV_UPDATE_FROM is the test launcher's alone. The player's launcher, given it,
        # asks GitHub as ever (one API request: --update-check, nothing downloaded) and the test's server nothing
        serve("good-" + ASSET)
        (inst.game / LAUNCHER).write_bytes(inst.normal)
        try:
            r = inst.apply(server.base, timeout=180, arg="--update-check")
        finally:
            (inst.game / LAUNCHER).write_bytes(inst.test)
        notes.append(f"the package's launcher: exit {r['code']}, {r['state']}")
        if server.requests():
            errors.append(f"the player's launcher asked the test's server: {[(q['path']) for q in server.requests()]}")
        if r["state"] in ("?", "no-lookup"):
            errors.append(f"no lookup made ({r})")

    case("normal-ignores", "the package's own launcher, CV_UPDATE_FROM set: the test's server asked nothing",
         normal_ignores)

    def cut_once(errors, notes):
        serve("good-" + ASSET, "cutonce80")
        r = inst.apply(server.base)
        reqs = server.requests("good-" + ASSET)
        notes.append(f"exit {r['code']}, {r['state']}; " + "; ".join(f"{q['range'] or 'whole'}->{q['status']}" for q in reqs))
        v = (inst.game / "version.txt").read_text(encoding="utf-8").strip()
        if r["code"] != 0 or v != TAG:
            errors.append(f"not put in place (version.txt {v})")
        if r["state"] != "restart":
            # its report in update/check.txt beside the launcher: through 1.15.1's first build the Linux launcher
            # took its folder from /proc/self/exe, which follows its own file into update/previous
            errors.append(f"update/check.txt does not say restart ({r['state']})")
        if not any(q["status"] == 206 and q["range"] for q in reqs):
            errors.append("not continued by a Range request")

    case("cut-once", "the package's download cut once is continued and put in place", cut_once)

    def run_failing(path_name, options, check, **kw):
        def run(errors, notes):
            serve(path_name, options, **kw)
            check(inst.apply(server.base), errors, notes)
        return run

    case("cut-always", "cut every time: \"cut\", the install untouched, an update after it goes through",
         run_failing("good-" + ASSET, "cut80", failing("cut", "cut off", after=True)))
    case("wrong-size", "not the size the release list gives: \"digest\", nothing of it left",
         run_failing("good-" + ASSET, "-", failing("digest", "not the expected file"), size=len(good) + 1))
    case("wrong-sha256", "not the SHA-256 the release list gives: \"digest\", nothing of it left",
         run_failing("good-" + ASSET, "-", failing("digest", "not the expected file"), digest="0" * 64))

    def unpack_trace(r, errors, notes):
        # Windows: tar failed, so its words and both ways' outcomes are in the trace (written without the switch)
        trace = inst.game / "update" / "download-trace.txt"
        text = trace.read_text(encoding="utf-8", errors="replace") if trace.exists() else ""
        if "by Windows' tar: unpack" not in text or "outcome: unzip" not in text:
            errors.append(f"the trace does not say both ways failed: {text[-300:]!r}")
        trace.unlink(missing_ok=True)

    if LINUX:
        unpack_check = failing("unpack", "could not be unpacked", package_may_stay=True)
    else:
        def unpack_check(r, errors, notes):
            failing("unzip", "could unpack the download", package_may_stay=True,
                    more_allowed=("download-trace.txt",))(r, errors, notes)
            unpack_trace(r, errors, notes)
    case("unpack", "a package that is not an archive: \"unpack\" (Windows: \"unzip\", both ways), nothing placed",
         run_failing("broken-" + ASSET, "-", unpack_check))
    case("incomplete", "an archive without the launcher and the game: \"package\", nothing placed",
         run_failing("incomplete-" + ASSET, "-", failing("package", "incomplete", package_may_stay=True)))

    def place(errors, notes):
        # a file of the package (not the launcher, not the game's programs) that cannot be moved aside, while the
        # package changes a nested file and brings new nested files and folders: halfway, everything taken back
        before = inst.snapshot()
        held = None
        if LINUX:
            folder = next((p for p in sorted(inst.game.iterdir()) if p.is_dir() and p.name not in
                           ("update", "hdd", "assets", "textures", "logs", "compiler", Path(nested_rel).parts[0])
                           and any(p.iterdir())), None)
            if folder is None:
                errors.append("no folder of the package to make read-only")
                return
            folder.chmod(0o555)
            notes.append(f"{folder.name}/ read-only")
        else:
            target = next(p for p in sorted(inst.game.iterdir()) if p.is_file() and p.suffix.lower() in (".dll", ".md", ".txt")
                          and p.name not in ("version.txt",))
            held = open(target, "rb")  # without FILE_SHARE_DELETE: not renamed while it is open
            notes.append(f"{target.name} held open")
        try:
            serve("changed-" + ASSET)
            failing("place", "could not place its files", package_may_stay=True)(inst.apply(server.base), errors, notes)
        finally:
            if held:
                held.close()
            if LINUX:
                folder.chmod(0o755)
        if inst.same_as(before, errors):
            notes.append(f"the install byte for byte as before ({nested_rel} changed and new nested files in the package)")

    case("place", "the placement failing halfway: \"place\", the install byte for byte as before", place)

    # the version file's close made to fail as on a full disk (CV_TEST_VERSION_FAILS, the test launcher's), every file
    # of the package placed by then: the whole update taken back
    version_fails = {"CV_TEST_VERSION_FAILS": "1"}

    def version_fail(errors, notes):
        # version.txt's new text is written beside under a name of the attempt's own and renamed over it. A
        # version.txt.new of a player's (or of an earlier build's attempt) is not the attempt's: it stays (through
        # 1.15.1's first build it was deleted, and overwritten)
        theirs = inst.game / "version.txt.new"
        theirs.write_bytes(b"a player's file named version.txt.new\n")
        before = inst.snapshot()
        try:
            serve("changed-" + ASSET)
            failing("place", "could not place its files", package_may_stay=True)(
                inst.apply(server.base, more=version_fails), errors, notes)
            if inst.same_as(before, errors):  # compared before the test's own file is removed
                notes.append("the install byte for byte as before, a player's version.txt.new as it was")
        finally:
            theirs.unlink(missing_ok=True)

    case("version-fail", "version.txt not written (its close fails): \"place\", the install byte for byte as before, a "
         "version.txt.new that was there kept", version_fail)

    def kept_entries(errors, notes):
        # round 4 (must fix 3): what was there before the update stays, the roll-back puts back what it moved and
        # removes only what it made. A link that leads nowhere where the package brings a file (Linux) is an entry:
        # moved aside and put back (through 1.15.1's first build it was taken for nothing and lost); an empty folder
        # where the package brings files in a folder below it stays. version.txt.new a folder with a file in it too
        # (round 3's way to fail the version step, which the earlier launchers took): the attempt's own name is another
        planted = []
        if LINUX:
            link = inst.game / Path(nested_rel).parent / "new-beside.txt"
            link.unlink(missing_ok=True)  # (left by an earlier case's update that went through)
            link.symlink_to("nowhere-38")
            planted.append(link)
            notes.append(f"{link.relative_to(inst.game).as_posix()}: a link that leads nowhere")
        empty = inst.game / "newfolder"
        shutil.rmtree(empty, ignore_errors=True)  # (left by an earlier case's update that went through)
        empty.mkdir()
        blocker = inst.game / "version.txt.new"
        blocker.mkdir()
        (blocker / "keep").write_bytes(b"x")
        before = inst.snapshot()
        try:
            serve("changed-" + ASSET)
            failing("place", "could not place its files", package_may_stay=True)(
                inst.apply(server.base, more=version_fails), errors, notes)
            if inst.same_as(before, errors):  # compared before the test's own entries are removed
                notes.append("the install byte for byte as before, " + ("its link, " if LINUX else "") +
                             "its empty folder and version.txt.new folder there")
        finally:
            for p in planted:
                p.unlink(missing_ok=True)
            shutil.rmtree(empty, ignore_errors=True)
            shutil.rmtree(blocker, ignore_errors=True)

    case("kept-entries", "a link that leads nowhere, an empty folder, a version.txt.new folder: each as it was after "
         "the roll-back", kept_entries)

    def walk_fails(errors, notes):
        # round 4 (must fix 1): a folder of the unpacked package that cannot be read during the placement fails it,
        # taken back (through 1.15.1's first build the walk ended there as if it were done and the release's tag was
        # written over a part of its files). Linux: the package has a folder of mode 000 (tar sets it once its file is
        # in); Windows, where a test cannot make one so during the placement: CV_TEST_WALK_FAILS (the test launcher's)
        before = inst.snapshot()
        more = {} if LINUX else {"CV_TEST_WALK_FAILS": "1"}
        serve(("locked-" if LINUX else "changed-") + ASSET)
        try:
            r = inst.apply(server.base, more=more)
            # (Linux: the unpacked folder with its locked folder may stay: the launcher cannot remove what it cannot
            # read, and the next update makes it fresh or says it cannot)
            failing("place", "could not place its files", package_may_stay=True,
                    more_allowed=("unpacked",) if LINUX else ())(r, errors, notes)
            if inst.same_as(before, errors):
                notes.append("the install byte for byte as before, version.txt 1.0.0")
        finally:
            # the unpacked folder the launcher could not remove (its locked folder), opened and removed
            locked = inst.game / "update" / "unpacked"
            for dirpath, dirnames, _ in os.walk(locked):
                for d in dirnames:
                    try:
                        os.chmod(os.path.join(dirpath, d), 0o755)
                    except OSError:
                        pass
            shutil.rmtree(locked, ignore_errors=True)

    case("walk-fails", "a staged folder that cannot be read during the placement: \"place\", the install byte for byte "
         "as before", walk_fails)

    def note_replaced(errors, notes):
        # round 5 (item 3): a note the update copied (assets/ made by it: the folder moved aside here) replaced by a
        # player's file before a later step fails (CV_TEST_PLACE_WAIT: the test launcher waits there while the test
        # replaces it; then CV_TEST_VERSION_FAILS): the roll-back leaves the player's file as it is, with its folder,
        # and says not everything was put back, never "nothing changed" (through 1.15.1's first build the roll-back
        # deleted it with the update's own)
        assets, aside = inst.game / "assets", inst.game / "assets-aside-38"
        wait = root / "place-wait"
        wait.unlink(missing_ok=True)
        assets.rename(aside)
        before = inst.snapshot()
        mine = b"a player's own file, put where the update's note was\n"
        replaced = None
        proc = None
        try:
            serve("changed-" + ASSET)
            (inst.game / "update" / "check.txt").unlink(missing_ok=True)
            proc = inst.start_apply(server.base, dict(version_fails, CV_TEST_PLACE_WAIT=str(wait)))
            if not launcher_test.wait(lambda: wait.exists() or proc.poll() is not None, 300):
                errors.append("the placement never reached its wait")
                return
            if proc.poll() is not None:
                errors.append(f"the launcher ended before the placement's wait (exit {proc.returncode}): a launcher "
                              f"without CV_TEST_PLACE_WAIT")
                return
            notes_made = sorted(p for p in assets.rglob("*") if p.is_file()) if assets.is_dir() else []
            if not notes_made:
                errors.append("no note copied into assets/ by the update")
                return
            replaced = notes_made[0]
            replaced.unlink()
            replaced.write_bytes(mine)
            notes.append(f"{replaced.relative_to(inst.game).as_posix()} replaced by a player's file during the update")
            wait.unlink()
            code = proc.wait(timeout=120)
            r = dict(inst.report(), code=code)
            notes.append(f"exit {code}, {r['state']}, {r['kind']} {r['error']}: \"{r['sentence']}\"")
            if code == 0 or r["kind"] != "rollback" or "nothing changed" in r["sentence"]:
                errors.append("rollback wanted (not everything put back), never \"nothing changed\"")
            if ROLLBACK_WHERE not in r["sentence"]:
                errors.append(f"the sentence does not say where to look ({ROLLBACK_WHERE})")
            if not replaced.is_file() or replaced.read_bytes() != mine:
                errors.append("the player's file is gone or changed: the roll-back took it for the update's note")
            else:
                notes.append("the player's file as it was")
            files, folders = inst.snapshot()
            rel = replaced.relative_to(inst.game).as_posix()
            changed = sorted(f for f in before[0] if files.get(f) != before[0][f])
            new = sorted(set(files) - set(before[0]) - {rel})
            new_folders = sorted(f for f in folders - before[1] if f != "assets" and not rel.startswith(f + "/"))
            if changed or new or new_folders:
                errors.append(f"else not as before: changed {changed[:6]}, new {new[:6]}, folders {new_folders[:6]}")
            else:
                notes.append("everything else as before")
        finally:
            if proc is not None and proc.poll() is None:
                wait.unlink(missing_ok=True)
                proc.kill()
                proc.wait(timeout=10)
            wait.unlink(missing_ok=True)
            shutil.rmtree(assets, ignore_errors=True)
            aside.rename(assets)
            # the attempt's mark and backup (every file from before is back in place: nothing of it needed): as a
            # player would clear them, so the cases after start from an install with no attempt pending
            (inst.game / "update" / "placing").unlink(missing_ok=True)
            shutil.rmtree(inst.game / "update" / "previous", ignore_errors=True)

    case("note-replaced", "a note the update copied, replaced by a player's file before a later failure: kept, "
         "\"not everything put back\"", note_replaced)

    def undo_fails(errors, notes):
        # the roll-back itself made to fail (the test launcher's CV_TEST_UNDO_FAILS): the sentence says the update is
        # not installed, that not everything was put back, where to look, and the number of the step that failed last
        # (the roll-back's, 13: access denied), never "nothing changed"; and the files not put back are there
        before = inst.snapshot()
        serve("changed-" + ASSET)
        r = inst.apply(server.base, more=dict(version_fails, CV_TEST_UNDO_FAILS="1"))
        notes.append(f"exit {r['code']}, {r['state']}, {r['kind']} {r['error']}: \"{r['sentence']}\"")
        if r["code"] == 0 or r["kind"] != "rollback":
            errors.append("rollback wanted")
        if ROLLBACK_WHERE not in r["sentence"] or "nothing changed" in r["sentence"]:
            errors.append(f"the sentence does not say where to look ({ROLLBACK_WHERE})")
        if "not installed" not in r["sentence"] or "not all" not in r["sentence"]:
            errors.append("the sentence does not say the update is not installed and not everything was put back")
        if "(error 13)" not in r["sentence"]:
            errors.append("the number said is not the roll-back's own failure's (13)")
        files, _ = inst.snapshot()
        missing = sorted(rel for rel in before[0] if files.get(rel) != before[0][rel])
        previous = inst.game / "update" / "previous"
        for rel in missing:
            kept = previous / rel
            if not kept.is_file() or file_sha(kept) != before[0][rel].split()[0]:
                errors.append(f"{rel} is neither in place nor in update/previous")
            else:
                notes.append(f"{rel} not put back: in update/previous, whole")
                shutil.copy2(kept, inst.game / rel)  # put back by hand, as a player would, for the cases after
        if not missing:
            errors.append("nothing was left out of place: the roll-back's failure was not made")
        if not (inst.game / "update" / "placing").exists():
            errors.append("update/placing gone: the next update would delete the backup")

    case("undo-fails", "the roll-back failing too: \"rollback\", what was not put back in update/previous", undo_fails)

    def kept_backup(errors, notes):
        # the attempt before ended neither placed nor undone (update/placing there): its backup kept as previous-1
        mark = inst.game / "update" / "placing"
        previous = inst.game / "update" / "previous"
        if not mark.exists():  # run alone: an interrupted attempt made by hand
            previous.mkdir(parents=True, exist_ok=True)
            (previous / "from-before.bin").write_bytes(b"a file from before the interrupted update\n")
            mark.write_text(TAG + "\n", encoding="utf-8")
        old = {p.relative_to(previous).as_posix(): file_sha(p) for p in previous.rglob("*") if p.is_file()}
        serve("good-" + ASSET)
        r = inst.apply(server.base)
        notes.append(f"exit {r['code']}, {r['state']}")
        if r["code"] != 0 or r["state"] != "restart":
            errors.append(f"the update did not go through ({r})")
        kept = inst.game / "update" / "previous-1"
        got = {p.relative_to(kept).as_posix(): file_sha(p) for p in kept.rglob("*") if p.is_file()} if kept.is_dir() else {}
        if not old or got != old:
            errors.append(f"the backup of the attempt before not kept whole as previous-1 ({len(got)} of {len(old)} files)")
        else:
            notes.append(f"the attempt before's backup kept as update/previous-1 ({len(got)} files)")
        if mark.exists():
            errors.append("update/placing still there after an update that went through")
        shutil.rmtree(kept, ignore_errors=True)

    case("kept-backup", "after an attempt that ended neither placed nor undone, its backup kept, the update through",
         kept_backup)

    def game_running(errors, notes):
        exe = inst.game / ("Castlevania" if LINUX else "Castlevania.exe")
        if LINUX:
            # a stand-in run from the game's own path (/proc/<pid>/exe is what the launcher looks at), the real one
            # put back after
            aside = exe.with_name("Castlevania.real")
            exe.rename(aside)
            # this Python copied there (coreutils' sleep is a multi-call program that will not run by another name)
            shutil.copy2(sys.executable, exe)
            proc = subprocess.Popen([str(exe), "-I", "-S", "-c", "import time; time.sleep(600)"])
            if not launcher_test.wait(lambda: proc.poll() is None and os.path.realpath(f"/proc/{proc.pid}/exe") == str(exe), 10):
                errors.append(f"the stand-in did not run as {exe}")
            held = None
        else:
            held, proc = open(exe, "rb"), None  # a running exe is held so: the launcher cannot open it to write
        try:
            serve("good-" + ASSET)
            failing("game-open", "Close the game", package_may_stay=True)(inst.apply(server.base), errors, notes)
        finally:
            if proc:
                proc.kill()
                proc.wait()
                exe.unlink()
                aside.rename(exe)
            if held:
                held.close()

    case("game-running", "the game running: \"Close the game before updating\", nothing placed", game_running)

    def place_held(errors, notes):
        # round 4 (S2): another window's Play holds update/place-lock for the moment its game takes to start: the
        # updater waits a few seconds for it, then refuses, nothing placed (through 1.15.1's first build a game could
        # start after the updater's last look for it). Round 5: said as the lock it is, another window busy, not
        # "Close the game", which only the look for the game's program may say (no game runs here)
        held = HeldLock(inst.game / "update" / "place-lock")
        try:
            serve("good-" + ASSET)
            started = time.time()
            failing("busy", BUSY, package_may_stay=True)(inst.apply(server.base), errors, notes)
            notes.append(f"{round(time.time() - started, 1)} s")
        finally:
            held.release()

    case("place-held", "a Play holding the placement's lock: \"another launcher window is busy\", nothing placed",
         place_held)

    def framegen_goes_on(errors, notes, label):
        """a download (the Graphics page's, --download-framegen, asked of the test's server) not refused as busy"""
        before = len(server.requests())
        env = dict(inst.env(server.base), CV_DOWNLOAD_FROM=server.base)
        report = inst.game / "update" / "fetch.txt"
        report.unlink(missing_ok=True)
        try:
            subprocess.run([str(inst.game / LAUNCHER), "--download-framegen", "2" if LINUX else "1"], cwd=inst.game,
                           env=env, timeout=120, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        except subprocess.TimeoutExpired:
            errors.append(f"{label}: the download did not end within 120 s (a lock that hangs)")
            return
        rep = report.read_text(encoding="utf-8", errors="replace").split() if report.exists() else []
        report.unlink(missing_ok=True)  # (the cases after want nothing of the test's own under update/)
        if not rep or rep[0] == "busy" or len(server.requests()) == before:
            errors.append(f"{label}: the download did not go on ({' '.join(rep[:2]) or 'no report'}, "
                          f"{len(server.requests()) - before} requests)")
        else:
            notes.append(f"{label}: a download went on ({rep[0]})")

    def update_goes_on(errors, notes, label):
        """an update through: put in place, 9.9.9 (the install marked 1.0.0 again after)"""
        serve("good-" + ASSET)
        r = inst.apply(server.base, timeout=180)
        v = (inst.game / "version.txt").read_text(encoding="utf-8").strip()
        if r["code"] != 0 or r["state"] != "restart" or v != TAG:
            errors.append(f"{label}: the update did not go through ({r}, version.txt {v})")
        else:
            notes.append(f"{label}: an update went through")
        inst.mark()

    def lock_readers(errors, notes):
        # round 5 (item 1): another program holding the lock files open (an antivirus, a backup, a sync program) is
        # not a launcher: a download and an update go on (through 1.15.1's first build the Windows launcher's
        # exclusive open met any reader, and the install was "busy" for as long as it read). Windows: a plain read,
        # then an open with no sharing at all
        kinds = [("a reader", False)] + ([] if LINUX else [("a reader sharing nothing", True)])
        for label, share_none in kinds:
            held = []
            try:
                for name in ("lock", "place-lock"):
                    held.append(Reader(inst.game / "update" / name, share_none))
                framegen_goes_on(errors, notes, label)
                update_goes_on(errors, notes, label)
            finally:
                for h in held:
                    h.release()
        # a real owner still refuses the second launcher: two-launchers, place-held

    case("lock-readers", "another program reading the lock files: a download and an update go on", lock_readers)

    def lock_odd(errors, notes):
        # round 5 (item 1), Linux: a FIFO (read-only: the launcher's read/write open refused) and then a folder at the
        # lock files' names: no lock, and nothing waits on it (through 1.15.1's first build the FIFO's open waited for a
        # writer, for ever): a download and an update go on, each within a time limit
        upd = inst.game / "update"
        upd.mkdir(exist_ok=True)
        for label in ("a FIFO", "a folder"):
            paths = [upd / "lock", upd / "place-lock"]
            for p in paths:
                p.unlink(missing_ok=True)
                if label == "a FIFO":
                    os.mkfifo(p, 0o444)
                else:
                    p.mkdir()
            try:
                framegen_goes_on(errors, notes, label)
                update_goes_on(errors, notes, label)
            finally:
                kill_tools(server.base)
                for p in paths:
                    if p.is_dir() and not p.is_symlink():
                        p.rmdir()
                    else:
                        p.unlink(missing_ok=True)

    if LINUX:
        case("lock-odd", "a FIFO, then a folder, at the lock files' names: a download and an update go on, nothing "
             "waits", lock_odd)

    def game_readonly(errors, notes):
        # round 4 (S2), Windows: a read-only Castlevania.exe is not the game running (its probe's write open is denied,
        # not a sharing violation): its own outcome with its error, not "Close the game"
        exe = inst.game / "Castlevania.exe"
        exe.chmod(stat.S_IREAD)
        try:
            serve("good-" + ASSET)
            r = inst.apply(server.base)
            failing("place", "could not place its files", package_may_stay=True)(r, errors, notes)
            if "(error 5)" not in r["sentence"]:
                errors.append("the sentence does not give the probe's error (5, access denied)")
        finally:
            exe.chmod(stat.S_IREAD | stat.S_IWRITE)

    if not LINUX:
        case("game-readonly", "a read-only Castlevania.exe: \"place\" with its error, not \"Close the game\"",
             game_readonly)

    def play_placing(errors, notes):
        # round 4 (S2): Play in a window while an update is being placed on the install (its update/place-lock held
        # here, as the updater holds it): refused, another window busy, no game started (through 1.15.1's first
        # build Play stayed on and started the game whatever the updater was doing). A copy of the game linked into
        # assets (the suite's USA disc); CV_NO_PREPARE: no shaders prepared first
        disc = Path(disc_arg)
        dst = inst.game / "assets" / disc.name
        made = False
        if not dst.exists():
            try:
                if LINUX:
                    dst.symlink_to(disc)
                else:
                    os.link(disc, dst)
                made = True
            except OSError as e:
                errors.append(f"the disc could not be linked into assets: {e}")
                return
        held = HeldLock(inst.game / "update" / "place-lock")
        la = None
        try:
            serve("good-" + ASSET)
            la = Window(inst, server.base, {"CV_NO_PREPARE": "1"})
            if not la.control("play", 30) or not la.click("play"):
                errors.append(f"no Play button ({sorted(la.read().get('controls', {}))[:12]})")
                return
            if launcher_test.wait(lambda: any(BUSY in t for t in la.read().get("texts", [])), 15):
                notes.append("Play refused: another window busy")
            else:
                errors.append(f"Play's note never said \"{BUSY}\" ({la.read().get('texts', [])[:8]})")
            time.sleep(2)
            if game_pids(inst.game):
                errors.append("the game was started while an update was being placed")
        finally:
            held.release()
            if la is not None and la.proc.poll() is None:
                la.close()
            for pid in game_pids(inst.game):
                launcher_test.end_family(pid)
            if made:
                dst.unlink(missing_ok=True)
            (inst.game / "castlevania.toml").write_bytes(inst.mine["castlevania.toml"])

    if disc_arg:
        case("play-placing", "Play while an update is being placed: refused, no game started", play_placing)

    def with_disc(errors):
        """the suite's USA disc linked into assets: the link made (to remove after), None when it could not be"""
        disc = Path(disc_arg)
        dst = inst.game / "assets" / disc.name
        if dst.exists():
            return []
        try:
            if LINUX:
                dst.symlink_to(disc)
            else:
                os.link(disc, dst)
        except OSError as e:
            errors.append(f"the disc could not be linked into assets: {e}")
            return None
        return [dst]

    def play_readers(errors, notes):
        # round 5 (item 1): Play while another program, not a launcher, holds update/place-lock open (a plain read;
        # Windows also an open sharing nothing; Linux a FIFO at its name): the game starts (through 1.15.1's first build
        # Windows refused it as another window busy for as long as the program read, and Linux's Play waited for ever
        # on the FIFO's open). CV_NO_PREPARE: no shaders prepared first
        made = with_disc(errors)
        if made is None:
            return
        lock = inst.game / "update" / "place-lock"
        kinds = ["a reader"] + (["a FIFO"] if LINUX else ["a reader sharing nothing"])
        try:
            for label in kinds:
                held, la = None, None
                lock.unlink(missing_ok=True)
                if label == "a FIFO":
                    os.mkfifo(lock, 0o444)
                else:
                    held = Reader(lock, share_none=label.endswith("nothing"))
                try:
                    serve("good-" + ASSET)
                    la = Window(inst, server.base, {"CV_NO_PREPARE": "1"})
                    if not la.control("play", 30) or not la.click("play"):
                        errors.append(f"{label}: no Play button ({sorted(la.read().get('controls', {}))[:12]})")
                        continue
                    if launcher_test.wait(lambda: game_pids(inst.game), 30):
                        notes.append(f"{label}: Play started the game")
                    else:
                        texts = la.read().get("texts", []) if la.proc.poll() is None else ["(the window is gone)"]
                        errors.append(f"{label}: Play did not start the game ({texts[:8]})")
                finally:
                    for pid in game_pids(inst.game):
                        launcher_test.end_family(pid)
                    if la is not None and la.proc.poll() is None:
                        la.close()
                    if la is not None and la.proc.poll() is None:  # (a window hung on the lock: its process alone)
                        la.proc.kill()
                        la.proc.wait(timeout=10)
                    if held:
                        held.release()
                    lock.unlink(missing_ok=True)
                    time.sleep(1)
        finally:
            for dst in made:
                dst.unlink(missing_ok=True)
            (inst.game / "castlevania.toml").write_bytes(inst.mine["castlevania.toml"])

    if disc_arg:
        case("play-readers", "Play while another program holds the placement's lock file open: the game starts",
             play_readers)

    def prepare_placing(errors, notes):
        # round 5 (item 2), Windows: Play on a card whose shaders are not prepared yet (a list of pipelines there, no
        # stamp: Play runs the game's program with --prepare-shaders first) while an update is being placed (its
        # update/place-lock held here, as the updater holds it): nothing started, another window busy said as for Play,
        # and nothing started later once the lock is let go (through 1.15.1's first build the preparation's start went
        # ahead under the placement, and Play's own start came after it). No CV_NO_PREPARE here
        made = with_disc(errors)
        if made is None:
            return
        shaders = inst.game / "cache" / "shaders"
        shaders.mkdir(parents=True, exist_ok=True)
        (shaders / "pipelines.list").write_bytes(b"")
        logs = inst.game / "logs"

        def prepared():
            """the game's program run to prepare: its progress file, its log, or the program itself"""
            ran = [p.name for p in shaders.iterdir() if p.name.startswith(("prepare", "pipelines.stamp"))]
            ran += [p.name for p in logs.iterdir() if "prepare" in p.name] if logs.is_dir() else []
            return ran + [str(pid) for pid in game_pids(inst.game)]

        held = HeldLock(inst.game / "update" / "place-lock")
        la = None
        try:
            serve("good-" + ASSET)
            la = Window(inst, server.base)
            if not la.control("play", 30) or not la.click("play"):
                errors.append(f"no Play button ({sorted(la.read().get('controls', {}))[:12]})")
                return
            if launcher_test.wait(lambda: any(BUSY in t for t in la.read().get("texts", [])), 20):
                notes.append("Play refused: another window busy")
            else:
                errors.append(f"Play's note never said \"{BUSY}\" ({la.read().get('texts', [])[:8]})")
            time.sleep(2)
            if prepared():
                errors.append(f"the game's program was started to prepare shaders under the placement: {prepared()}")
            held.release()
            held = None
            time.sleep(6)
            if game_pids(inst.game):
                errors.append("the game was started once the placement's lock was let go (a launch left queued)")
            elif not errors:
                notes.append("nothing started, then or after the lock was let go")
        finally:
            if held:
                held.release()
            if la is not None and la.proc.poll() is None:
                la.close()
            for pid in game_pids(inst.game):
                launcher_test.end_family(pid)
            for dst in made:
                dst.unlink(missing_ok=True)
            shutil.rmtree(inst.game / "cache", ignore_errors=True)
            for p in logs.iterdir() if logs.is_dir() else []:
                if "prepare" in p.name:
                    p.unlink(missing_ok=True)
            (inst.game / "castlevania.toml").write_bytes(inst.mine["castlevania.toml"])

    if disc_arg and not LINUX:
        case("prepare-placing", "Play with shaders to prepare while an update is being placed: nothing started, then "
             "or after", prepare_placing)

    def window_open(errors, notes):
        # round 4 (S1): a window left open across another launcher's update of the same install, its Update then
        # pressed: the release is in place already, so nothing is downloaded or placed again (through 1.15.1's first
        # build it was installed again over itself and the backup of the release before, in update/previous, lost)
        serve("good-" + ASSET)
        la = Window(inst, server.base)
        try:
            if not la.control("update.apply", 30):
                errors.append(f"no Update button ({sorted(la.read().get('controls', {}))[:12]})")
                return
            r = inst.apply(server.base)  # another launcher's update meanwhile
            if r["code"] != 0 or r["state"] != "restart":
                errors.append(f"the other launcher's update did not go through ({r})")
                return
            backup = inst.game / "update" / "previous" / "version.txt"
            kept = backup.read_bytes() if backup.exists() else b""
            asked = len(server.requests("good-" + ASSET))
            la.click("update.apply")
            if launcher_test.wait(lambda: any(f"Up to date ({TAG})" in s for s in la.statuses()), 30):
                notes.append(f"the window says up to date ({TAG})")
            else:
                errors.append(f"the window did not say up to date ({la.statuses()[:8]})")
            time.sleep(2)
            if len(server.requests("good-" + ASSET)) != asked:
                errors.append("the window downloaded the release again")
            if (backup.read_bytes() if backup.exists() else b"") != kept:
                errors.append("update/previous no longer holds the release from before (put in place again)")
            else:
                notes.append("update/previous still the release from before")
        finally:
            if la.proc.poll() is None:
                la.close()
            for pid, _ in launcher_paths(inst.game):  # (a launcher that updated again restarted itself)
                launcher_test.end_family(pid)
            # the settings as the test made them (the window saves its own): the cases after compare them
            (inst.game / "castlevania.toml").write_bytes(inst.mine["castlevania.toml"])

    case("window-open", "a window left open across another's update: its Update says up to date, nothing downloaded",
         window_open)

    def staged_link(errors, notes):
        # round 4 (S8), Linux: a link among the package's files is refused, nothing placed (through 1.15.1's first
        # build it was placed, under the name of the file it leads to)
        before = inst.snapshot()
        serve("linked-" + ASSET)
        failing("place", "could not place its files", package_may_stay=True)(inst.apply(server.base), errors, notes)
        if inst.same_as(before, errors):
            notes.append("the install byte for byte as before")

    def not_executable(errors, notes):
        # round 4 (S8), Linux: a package whose launcher and game are not programs that run (no x bits): "package",
        # nothing moved (through 1.15.1's first build it was placed, and its launcher then did not start)
        before = inst.snapshot()
        serve("noexec-" + ASSET)
        failing("package", "incomplete", package_may_stay=True)(inst.apply(server.base), errors, notes)
        if inst.same_as(before, errors):
            notes.append("the install byte for byte as before")

    if LINUX:
        case("staged-link", "a link among the package's files: refused, nothing placed", staged_link)
        case("not-executable", "the package's programs without x bits: \"package\", nothing moved", not_executable)

    def mods_kept(errors, notes):
        # round 4 (S8): mods, the player's translations' folder, is never touched by an update, whatever the package
        mine = inst.game / "mods" / "PTBR-PS2" / "words.txt"
        mine.parent.mkdir(parents=True, exist_ok=True)
        mine.write_bytes(b"the player's own translation\n")
        try:
            serve("mods-" + ASSET)
            r = inst.apply(server.base)
            notes.append(f"exit {r['code']}, {r['state']}")
            if r["code"] != 0 or r["state"] != "restart":
                errors.append(f"the update did not go through ({r})")
            if mine.read_bytes() != b"the player's own translation\n":
                errors.append("the player's mods file was replaced by the package's")
            elif sorted(p.name for p in mine.parent.iterdir()) != ["words.txt"]:
                errors.append(f"files put into mods: {sorted(p.name for p in mine.parent.iterdir())}")
            else:
                notes.append("mods as it was")
        finally:
            shutil.rmtree(inst.game / "mods", ignore_errors=True)

    case("mods-kept", "a package bringing a file into mods: the player's mods as they were", mods_kept)

    def two_launchers(killed, readonly=False):
        # item 4 of the second review: one launcher at a time on an install. The first's download slowed (4 MiB/s).
        # readonly (round 4, must fix 2): update/lock read-only for this user (as another user's, or a copied install's
        # can be): the launchers lock it opened for reading and still exclude each other (through 1.15.1's first build
        # such a file let both go ahead)
        def run(errors, notes):
            lock = inst.game / "update" / "lock"
            if readonly:
                lock.parent.mkdir(parents=True, exist_ok=True)
                lock.touch()
                lock.chmod(0o444 if LINUX else stat.S_IREAD)
                notes.append("update/lock read-only")
            serve("good-" + ASSET, "slow4096")
            first = inst.start_apply(server.base)
            try:
                if not launcher_test.wait(lambda: any(q["sent"] >= (1 << 20) for q in server.requests("good-" + ASSET)), 60):
                    errors.append("the first launcher's download never reached the server")
                    return
                if killed:
                    first.kill()  # a crash: its lock goes with it
                    first.wait(timeout=10)
                    notes.append("the first killed during its download")
                    time.sleep(0.5)
                asked = len(server.requests("good-" + ASSET))
                (inst.game / "update" / "check.txt").unlink(missing_ok=True)
                second = inst.start_apply(server.base)
                code2 = second.wait(timeout=600)
                r2 = dict(inst.report(), code=code2)
                notes.append(f"the second: exit {code2}, {r2['state']}, {r2['kind']}")
                if not killed:
                    if code2 == 0 or r2["kind"] != "busy" or BUSY not in r2["sentence"]:
                        errors.append(f"the second launcher was not refused as busy ({r2})")
                    if len(server.requests("good-" + ASSET)) != asked:
                        errors.append("the second launcher asked for the package while the first downloaded it")
                    code1 = first.wait(timeout=600)
                    r1 = dict(inst.report(), code=code1)
                    notes.append(f"the first: exit {code1}, {r1['state']}")
                    if code1 != 0 or r1["state"] != "restart":
                        errors.append(f"the first launcher's update did not go through ({r1})")
                elif code2 != 0 or r2["state"] != "restart":
                    errors.append(f"after the first was killed the second's update did not go through ({r2})")
                v = (inst.game / "version.txt").read_text(encoding="utf-8").strip()
                whole = file_sha(inst.game / LAUNCHER) == inst.launcher_sha and v == TAG
                exe = "Castlevania" + cvtest.EXE
                if not whole or not (inst.game / exe).is_file():
                    errors.append(f"the update not whole (version.txt {v}, launcher "
                                  f"{'the package' + chr(39) + 's' if file_sha(inst.game / LAUNCHER) == inst.launcher_sha else 'another'})")
                else:
                    notes.append("the update whole")
            finally:
                if first.poll() is None:
                    first.kill()
                    first.wait(timeout=10)
                kill_tools(server.base)
                if readonly and lock.exists():
                    lock.chmod(0o666 if LINUX else stat.S_IREAD | stat.S_IWRITE)
        return run

    case("two-launchers", "a second launcher's update while the first downloads: \"busy\", nothing asked; the first's "
         "update whole", two_launchers(False))
    case("two-launchers-killed", "the first launcher killed during its download: the second's update goes through",
         two_launchers(True))
    case("two-launchers-readonly", "update/lock read-only: the second launcher still refused as busy while the first "
         "downloads, the first's update whole", two_launchers(False, readonly=True))

    def lock_shared(errors, notes):
        # round 4 (must fix 2), Linux: the lock file a launcher makes is readable and writable for every user of the
        # install (through 1.15.1's first build its maker's 0644 kept the others to a lock they could not open)
        lock = inst.game / "update" / "lock"
        lock.unlink(missing_ok=True)
        serve("good-" + ASSET)
        r = inst.apply(server.base)
        mode = stat.S_IMODE(lock.stat().st_mode) if lock.exists() else None
        umask = os.umask(0)
        os.umask(umask)
        notes.append(f"exit {r['code']}, {r['state']}; update/lock {oct(mode) if mode is not None else 'not made'} "
                     f"(umask {oct(umask)})")
        if mode != 0o666:
            errors.append("update/lock is not readable and writable for every user (0666)")

    if LINUX:
        case("lock-shared", "the lock file made for every user of the install (0666)", lock_shared)

    def bypass(errors, notes):
        serve("good-" + ASSET)
        r = inst.apply(f"http://127.0.0.1:1@localhost:{server.other_port}")
        notes.append(f"exit {r['code']}, {r['state']}, {r['kind']}: \"{r['sentence']}\"")
        if server.requests():
            errors.append(f"taken: the server was asked {[(q['host'], q['path']) for q in server.requests()]}")
        if r["state"] != "no-lookup" or r["kind"] != "refused":
            errors.append(f"no-lookup, refused wanted, not {r['state']}, {r['kind']}")
        inst.untouched(errors)

    case("bypass", "CV_UPDATE_FROM=http://127.0.0.1:1@localhost:<port>: refused, nothing asked", bypass)

    def tls_cases():
        """Linux: the release list on https, with curl and with wget alone"""
        bin_dir = root / "wget-only"
        bin_dir.mkdir(exist_ok=True)
        for tool in ("wget", "tar", "xz"):
            found = shutil.which(tool, path="/usr/local/bin:/usr/bin:/bin")
            if found and not (bin_dir / tool).exists():
                (bin_dir / tool).symlink_to(found)
        for label, more in (("", {}), (" (wget)", {"PATH": str(bin_dir)})):
            env = dict(tls_env, **more)

            def plain_asked():
                return [(q["path"], q["port"]) for q in server.requests() if q["port"] == server.port]

            def list_to_http(errors, notes, env=env):
                server.releases_mode = "redirecthttp"
                serve("good-" + ASSET, base=server.tls_base)
                r = inst.apply(server.tls_base, more=env)
                notes.append(f"exit {r['code']}, {r['state']}, {r['kind']}: \"{r['sentence']}\"")
                if r["state"] != "no-lookup" or r["kind"] != "refused":
                    errors.append("the release list's redirect to http not refused")
                if plain_asked():
                    errors.append(f"the http address was asked: {plain_asked()}")
                if not any(q["port"] == server.tls_port for q in server.requests()):
                    errors.append("the https server was not asked")
                inst.untouched(errors)

            def asset_http(errors, notes, env=env):
                serve("good-" + ASSET, asset_base=server.base)  # the list on https names a package on http
                r = inst.apply(server.tls_base, more=env)
                notes.append(f"exit {r['code']}, {r['state']}, {r['kind']}: \"{r['sentence']}\"")
                if r["kind"] != "refused":
                    errors.append("a package on http, named by a list on https, not refused")
                if plain_asked():
                    errors.append(f"the http address was asked: {plain_asked()}")
                inst.untouched(errors)

            def all_https(errors, notes, env=env):
                serve("good-" + ASSET, "redirect,cutonce80", base=server.tls_base)
                r = inst.apply(server.tls_base, more=env)
                reqs = server.requests("good-" + ASSET)
                notes.append(f"exit {r['code']}, {r['state']}; " +
                             "; ".join(f"{q['range'] or 'whole'}->{q['status']}" for q in reqs))
                v = (inst.game / "version.txt").read_text(encoding="utf-8").strip()
                if r["code"] != 0 or v != TAG:
                    errors.append(f"not put in place over https (version.txt {v})")
                if not any(q["status"] == 206 and q["range"] for q in reqs):
                    errors.append("not continued after the cut")
                if plain_asked():
                    errors.append(f"the http address was asked: {plain_asked()}")

            case("tls-list-http" + label.replace(" (", "-").replace(")", ""),
                 f"the release list on https redirected to http{label}: \"refused\", the http address asked nothing",
                 list_to_http)
            case("tls-asset-http" + label.replace(" (", "-").replace(")", ""),
                 f"a list on https naming a package on http{label}: \"refused\", the http address asked nothing",
                 asset_http)
            case("tls-ok" + label.replace(" (", "-").replace(")", ""),
                 f"on https all the way{label}, cut once after a redirect: continued and put in place", all_https)

    if LINUX and (not only or any(o.startswith("tls") for o in only)):
        if tls:
            tls_cases()
        else:
            results.append({"step": "update-fail", "label": "tls: the https cases", "ok": False,
                            "errors": ["no certificate could be made (openssl)"], "warnings": []})

    def closed(stage):
        def run(errors, notes):
            name = ("good-" if stage == "download" else "large-") + ASSET
            if stage == "lookup":
                server.releases_mode = "hang"
            serve(name if stage != "lookup" else "good-" + ASSET, "stall" if stage == "download" else "-")
            la = Window(inst, server.base)
            try:
                if stage == "lookup":
                    # the startup's lookup asked, and never answered
                    if not launcher_test.wait(lambda: any("/releases" in q["path"] for q in server.requests()), 30):
                        errors.append("the release list was never asked for")
                        return
                    time.sleep(1.5)
                elif not la.control("update.apply", 30) or not la.click("update.apply"):  # WSL's first frames: slow
                    errors.append(f"no Update button ({sorted(la.read().get('controls', {}))[:12]})")
                    return
                if stage == "download":
                    reached = launcher_test.wait(lambda: any(q["sent"] >= 65536 for q in server.requests(name)), 30)
                    if not reached:
                        errors.append("the download never reached the server")
                        return
                    time.sleep(1)
                elif stage == "unpack":
                    pad = inst.game / "update" / "unpacked" / "CastlevaniaCOD-PC" / "zz-padding.bin"
                    if not launcher_test.wait(lambda: pad.exists() and pad.stat().st_size > (8 << 20), 60, poll=0.05):
                        errors.append("tar never began to unpack")
                        return
                    notes.append(f"closed with {pad.stat().st_size >> 20} of 600 MiB unpacked")
                took = la.close_now()
                notes.append(f"closed in {took} s")
                if took is None:
                    errors.append("still running 30 s after its window was closed")
                elif took > 8:
                    errors.append(f"it took {took} s to close (it waited for the {stage})")
            finally:
                if la.proc.poll() is None:
                    la.close()
            time.sleep(1)
            if LINUX:  # the launcher's tools (curl, tar) ended with it: none left working on this install
                left = []
                for d in Path("/proc").iterdir():
                    try:
                        if d.name.isdigit() and str(inst.game).encode() in (d / "cmdline").read_bytes():
                            left.append((d / "cmdline").read_bytes().split(b"\0")[0].decode(errors="replace"))
                    except OSError:
                        pass
                if left:
                    errors.append(f"left running: {left}")
            inst.untouched(errors, package_may_stay=stage == "unpack", window=True)
            server.releases_mode = ""
            if not errors:
                updates_after(errors, notes)
        return run

    def restart(errors, notes):
        serve("good-" + ASSET)
        la = Window(inst, server.base)
        new = None
        try:
            if not la.control("update.apply", 30) or not la.click("update.apply"):  # WSL's first frames: slow
                errors.append(f"no Update button ({sorted(la.read().get('controls', {}))[:12]})")
                return
            try:
                la.proc.wait(timeout=120)  # the update in place, the new launcher started, this one closed
            except subprocess.TimeoutExpired:
                errors.append("the launcher did not restart within 120 s")
                return
            new = launcher_test.wait(lambda: launcher_paths(inst.game), 30)
            notes.append(f"restarted: {new}")
            want = str(inst.game / LAUNCHER)
            if not new or any(os.path.normcase(p) != os.path.normcase(want) for _, p in new):
                errors.append(f"the launcher started after the update is not {want}: {new}")
            v = (inst.game / "version.txt").read_text(encoding="utf-8").strip()
            if v != TAG:
                errors.append(f"version.txt says {v}")
        finally:
            if la.proc.poll() is None:
                la.close()
            for pid, _ in new or launcher_paths(inst.game) or []:
                launcher_test.end_family(pid)

    case("restart", "Update in the window: the new launcher started from the game's folder, not update/previous",
         restart)
    case("closed-lookup", "the window closed while the release list's server never answers: gone within seconds",
         closed("lookup"))
    case("closed-download", "the window closed while the package downloads: gone within seconds, nothing placed",
         closed("download"))
    case("closed-unpack", "the window closed while tar unpacks: tar ended, gone within seconds, nothing placed",
         closed("unpack"))
    server.close()

    failed = any(not r["ok"] for r in results) or not results
    cvtest.report(out, "update-fail", results, failed)
    print(f"{'FAILED' if failed else 'passed'}: {out / 'report.md'}")
    if not failed and "--keep" not in sys.argv:
        shutil.rmtree(root, ignore_errors=True)
    else:
        print(f"kept: {root}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
