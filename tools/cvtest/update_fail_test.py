"""The launcher's own update (launcher.cpp's Updater) where it fails, against a GitHub of the test's own on 127.0.0.1
(download_server.py: its release list names a "9.9.9" whose package the server sends), without the internet: each
failure says which step failed, leaves the install as it was (its version.txt, its launcher, no package, part or
unpacked folder under update/), and the install can update afterwards. update_test.py is the update that works, from
the real GitHub.

usage: python -I tools/cvtest/update_fail_test.py <package> [--keep] [--only <a,b>]
<package> is release.bat's zip or tools/linux/release.sh's .tar.xz: installed outside this repository (TEMP or /tmp),
marked 1.0.0, a player's files in it, then, by --update-apply (check.txt: the state, the failure's name, the sentence)
and, for a close, the window (Home, Update):
  - cut-once: the package's download cut at 80% once: continued (Range, 206) and put in place
  - cut-always: cut at 80% every time: "cut", the install untouched, and an update after it goes through
  - wrong-size, wrong-sha256: the package not the size or SHA-256 the release list gives: "digest", and nothing of it
    left under update/ (a package never lies there unchecked)
  - unpack: a package that is not an archive (its size and SHA-256 as listed): "unpack"
  - incomplete: an archive without the launcher and the game: "package" ("nothing was changed")
  - place: a file the update must move held (Windows: open; Linux: its folder read-only): "place", what it had moved
    put back
  - game-running: the game's program running from the install (Windows: its exe held open; Linux: a stand-in process
    run as its Castlevania): "Close the game before updating."
  - restart: Update in the window: the launcher started after it is the new one, from the game's folder (through
    1.15.1's first build Linux's started the one from before the update, out of update/previous)
  - bypass: CV_UPDATE_FROM in a form that reads as 127.0.0.1 but names another host: refused, nothing asked
  - closed-download: the window closed while the package's download stalls: gone within seconds, nothing placed, no
    part; closed-unpack: closed while tar unpacks a large package: tar ended, gone within seconds, nothing placed,
    no unpacked folder (through 1.15.1's first build Linux's close waited for tar and then put the update in place)
The report is in out/test/update-fail-<time>; the install is deleted after a run that passed, unless --keep.
"""
import hashlib
import io
import json
import os
import random
import shutil
import signal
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
          "installing", "restart", "failed"]  # launcher.cpp's UpdateState, in its order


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


class Install:
    def __init__(self, package, root):
        self.root = root
        if package.name.endswith(".tar.xz"):
            with tarfile.open(package) as tf:
                tf.extractall(root, filter="tar")
        else:
            with zipfile.ZipFile(package) as z:
                z.extractall(root)
        self.game = next(p.parent for p in root.rglob(LAUNCHER) if p.is_file())
        self.mark()
        self.mine = {"castlevania.toml": b'update_check = true\nlauncher_language = "en"\n',
                     "hdd/update-test-save.bin": os.urandom(4096)}
        for rel, data in self.mine.items():
            (self.game / rel).parent.mkdir(parents=True, exist_ok=True)
            (self.game / rel).write_bytes(data)
        self.launcher_sha = file_sha(self.game / LAUNCHER)

    def mark(self):
        (self.game / "version.txt").write_text("1.0.0\n", encoding="utf-8")

    def env(self, server_base):
        env = {k: v for k, v in os.environ.items() if not k.startswith(("XBE_", "CV_"))}
        env["CV_UPDATE_FROM"] = server_base
        return env

    def apply(self, server_base, timeout=600):
        """--update-apply: exit code, the state's name, the failure's name, the sentence"""
        check = self.game / "update" / "check.txt"
        check.unlink(missing_ok=True)
        try:
            code = subprocess.run([str(self.game / LAUNCHER), "--update-apply"], cwd=self.game,
                                  env=self.env(server_base), timeout=timeout, stdout=subprocess.DEVNULL,
                                  stderr=subprocess.DEVNULL).returncode
        except subprocess.TimeoutExpired:
            code = None
        lines = check.read_text(encoding="utf-8", errors="replace").splitlines() if check.exists() else []
        f = lines[0].split() if lines else []
        state = STATES[int(f[0])] if f and f[0].isdigit() and int(f[0]) < len(STATES) else "?"
        return {"code": code, "state": state, "kind": f[5] if len(f) > 5 else "?", "error": f[4] if len(f) > 4 else "",
                "sentence": lines[1] if len(lines) > 1 else ""}

    def untouched(self, errors, package_may_stay=False, window=False):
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
        allowed = {"check.txt", "previous", "headers.txt"} | ({ASSET} if package_may_stay else set())
        bad = [n for n in left if n not in allowed]
        if bad:
            errors.append(f"left under update/: {bad}")


class Window(launcher_test.Launcher):
    """the launcher's window with its update check on (launcher_test's turns it off), asked of the test's server"""

    def __init__(self, inst, server_base):
        self.pkg, self.out = inst.game, None
        self.state = inst.game / "launcher-state.json"
        self.state.unlink(missing_ok=True)
        env = dict(inst.env(server_base), CV_LAUNCHER_STATE=str(self.state), XBE_BACKGROUND="1")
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


def release_list(server, path, data, size=None, digest=None):
    return json.dumps([{
        "tag_name": "v" + TAG, "draft": False, "prerelease": False, "published_at": "2026-12-01T00:00:00Z",
        "html_url": f"{server.base}/notes", "assets": [{
            "name": ASSET, "browser_download_url": f"{server.base}/{path}", "size": len(data) if size is None else size,
            "digest": "sha256:" + (digest or sha256(data))}]}]).encode()


def main():
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="replace")
    args = [a for i, a in enumerate(sys.argv[1:], 1) if not a.startswith("--") and sys.argv[i - 1] != "--only"]
    if len(args) != 1:
        print(__doc__)
        return 2
    only = set(sys.argv[sys.argv.index("--only") + 1].split(",")) if "--only" in sys.argv else set()
    package = Path(args[0]).resolve()
    out = cvtest.REPO / "out" / "test" / f"update-fail-{time.strftime('%Y%m%d-%H%M%S')}"
    out.mkdir(parents=True)
    root = Path(tempfile.gettempdir()).resolve() / f"cvtest-update-fail-{time.strftime('%Y%m%d-%H%M%S')}"
    root.mkdir(parents=True)
    inst = Install(package, root)
    print(f"installed into {inst.game}", flush=True)
    good = package.read_bytes()
    inner = "CastlevaniaCOD-PC/"
    files = {"good-" + ASSET: good,
             "broken-" + ASSET: random.Random(38).randbytes(200000),
             "incomplete-" + ASSET: archive({inner + "readme.txt": b"no launcher, no game\n"})}
    if not only or "closed-unpack" in only:
        files["large-" + ASSET] = archive({inner + "readme.txt": b"no launcher, no game\n"}, padding_first=600 << 20)
    server = download_server.Server(files)
    results = []

    def case(name, label, run):
        if only and name not in only:
            return
        server.clear()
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

    def serve(path_name, options="-", **kw):
        server.releases_json = release_list(server, f"{options}/{path_name}", files[path_name], **kw)

    def updates_after(errors, notes):
        """the install still able to update: the good package, put in place"""
        serve("good-" + ASSET)
        r = inst.apply(server.base)
        v = (inst.game / "version.txt").read_text(encoding="utf-8").strip()
        if r["code"] != 0 or v != TAG or r["state"] != "restart":
            errors.append(f"the update after it did not go through: {r}, version.txt {v}")
        else:
            notes.append("an update after it went through")

    def failing(kind, sentence_has, package_may_stay=False, after=False):
        def check(r, errors, notes):
            notes.append(f"exit {r['code']}, {r['state']}, {r['kind']} {r['error']}: \"{r['sentence']}\"")
            if r["code"] == 0 or r["state"] != "failed" or r["kind"] != kind:
                errors.append(f"{kind} wanted")
            if sentence_has not in r["sentence"]:
                errors.append(f"the sentence does not say \"{sentence_has}\"")
            inst.untouched(errors, package_may_stay)
            if after and not errors:
                updates_after(errors, notes)
        return check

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
    case("unpack", "a package that is not an archive: \"unpack\", nothing placed",
         run_failing("broken-" + ASSET, "-", failing("unpack", "could not be unpacked", package_may_stay=True)))
    case("incomplete", "an archive without the launcher and the game: \"package\", nothing placed",
         run_failing("incomplete-" + ASSET, "-", failing("package", "incomplete", package_may_stay=True)))

    def place(errors, notes):
        # a file of the package (not the launcher, not the game's programs) that cannot be moved aside
        names = {p.name for p in inst.game.iterdir()}
        held = None
        if LINUX:
            folder = next((p for p in sorted(inst.game.iterdir()) if p.is_dir() and p.name not in
                           ("update", "hdd", "assets", "textures", "logs", "compiler") and any(p.iterdir())), None)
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
            serve("good-" + ASSET)
            failing("place", "could not place its files", package_may_stay=True)(inst.apply(server.base), errors, notes)
        finally:
            if held:
                held.close()
            if LINUX:
                folder.chmod(0o755)
        if names != {p.name for p in inst.game.iterdir()}:
            errors.append(f"the install's files changed: {sorted(names ^ {p.name for p in inst.game.iterdir()})}")

    case("place", "a file the update must move held: \"place\", what it moved put back", place)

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

    def bypass(errors, notes):
        serve("good-" + ASSET)
        r = inst.apply(f"http://127.0.0.1:1@localhost:{server.other_port}")
        notes.append(f"exit {r['code']}, {r['state']}")
        if server.requests():
            errors.append(f"taken: the server was asked {[(q['host'], q['path']) for q in server.requests()]}")
        if r["state"] != "unreachable":
            errors.append(f"unreachable wanted, not {r['state']}")
        inst.untouched(errors)

    case("bypass", "CV_UPDATE_FROM=http://127.0.0.1:1@localhost:<port>: refused, nothing asked", bypass)

    def closed(stage):
        def run(errors, notes):
            name = ("good-" if stage == "download" else "large-") + ASSET
            serve(name, "stall" if stage == "download" else "-")
            la = Window(inst, server.base)
            try:
                if not la.click("update.apply"):
                    errors.append(f"no Update button ({sorted(la.read().get('controls', {}))[:12]})")
                    return
                if stage == "download":
                    reached = launcher_test.wait(lambda: any(q["sent"] >= 65536 for q in server.requests(name)), 30)
                    if not reached:
                        errors.append("the download never reached the server")
                        return
                    time.sleep(1)
                else:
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
            if not errors:
                updates_after(errors, notes)
        return run

    def restart(errors, notes):
        serve("good-" + ASSET)
        la = Window(inst, server.base)
        new = None
        try:
            if not la.click("update.apply"):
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
