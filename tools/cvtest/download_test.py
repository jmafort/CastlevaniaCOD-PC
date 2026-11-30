"""The launcher's own downloads (launcher.cpp: Download by WinINet on Windows, FetchUrl by curl, else wget, on Linux)
against a small HTTP server of the test's own on 127.0.0.1 (download_server.py), without the game and without the
internet (issue 38: NVIDIA's 280 MB download failed near its end with error 2147500037, E_FAIL, whatever the step).

usage: python -I tools/cvtest/download_test.py <release .zip or .tar.xz, or a build folder> [--keep] [--only <a,b>]
The launcher is installed as launcher_test.py installs it (TEMP or /tmp), then, by its --fetch mode (the download
alone, its outcome in update/fetch.txt: the failure's name and number and the player's sentence):
  - plain: a made-up file of 8 MiB, whole
  - cut-once: the connection cut at 80% once: it completes, continued from 80% by a Range request (through 1.15.0
    Windows' URLDownloadToFile and Linux's curl gave up)
  - reset-once: the same with the connection reset (an RST) rather than closed
  - stall-once: the connection stalls at 80% once: the launcher's 30 s timeout, then it continues and completes
  - cut-always: cut at 80% every time: "cut" after its retries, and no file, no .part left
  - 404, 503: their statuses, the 404 asked once, the 503 again; 503-once: asked again, it completes
  - no-range: a server that takes no Range, cut once: it starts over and completes
  - redirect: a 302 followed; redirect-cut: through the redirect, cut once, it completes
  - connect: no server on the port: "connect"
  - read-only: the folder not writable: "folder"; disk-full: "disk-full" (Linux: a 2 MiB tmpfs of a user namespace
    of its own, unshare; Windows: CV_TEST_DISK_FULL, as a test there cannot fill a disk without an administrator)
  - Linux: cut-once, cut-always, 404 and no-range again with wget alone on the PATH
  - Windows, the unpacking (--unpack, Windows' tar.exe): a zip's named members out; in a folder named outside the code
    page (Cyrillic, CJK); no tar.exe: "no-tar"; a broken zip and a member not in it: "unpack"
  - the sidebar's note (CV_NOTE_SHOW): each failure's sentence in each of the seven languages under the language box,
    never over it, and inside the sidebar
  - the window: Download from NVIDIA (frame_generation 2; Linux: antialiasing 2, on an NVIDIA RTX card) asked of the server (CV_DOWNLOAD_FROM): cut once, it
    completes and the pin still turns the made-up file away (the note says so); a 404 says so; closed while the
    download stalls, the launcher is gone within seconds and leaves no part behind (through 1.15.0 its close waited
    for the download's end)
The report is in out/test/download-<time>; the install is deleted after a run that passed, unless --keep.
"""
import os
import random
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # cvtest.py beside this (python -I leaves it off)
import cvtest  # noqa: E402
import download_server  # noqa: E402
import launcher_test  # noqa: E402

LINUX = cvtest.LINUX
EXE = cvtest.EXE
LANGS = ("en", "pt-BR", "es", "it", "ru", "fr", "de")  # words.h's order
# each failure's English sentence, as launcher.cpp's Say gives it (status: a passing status says "try again later")
ENGLISH = {
    "connect": "The download could not connect (error {}): check the connection.",
    "status": "The download failed: the server answered {}.",
    "status-passing": "The download failed: the server answered {}. Try again later.",
    "cut": "The download was cut off (error {}): check the connection and try again.",
    "disk-full": "The download failed: the disk is full.",
    "folder": "The download could not be saved in the game's folder (error {}).",
    "digest": "The download is not the expected file: it was not used.",
    "no-tar": ("The system's tar, which unpacks the download, is missing." if LINUX
               else "Windows' tar.exe, which unpacks the download, is missing."),
    "unpack": "The download could not be unpacked (error {}).",
    "copy": "The files could not be copied into the game's folder (error {}).",
    "no-tool": "Neither curl nor wget, which download it, is installed.",
    "package": "The update's package is incomplete: nothing was changed.",
    "place": "The update could not place its files (error {}): nothing changed.",
    "restart": "Updated, but the new launcher did not start (error {}): open it again.",
}
# the sidebar's note: every failure (status twice: a 503 says "try again later", a 404 does not)
NOTE_KINDS = (("connect", 12345), ("status", 503), ("status", 404), ("cut", 12345), ("disk-full", 112),
              ("folder", 12345), ("digest", 12345), ("no-tar", 2), ("unpack", 12345), ("copy", 12345),
              ("no-tool", 127), ("package", 12345), ("place", 12345), ("restart", 12345))
# the update row: the update's own steps' failures (the download's, the unpacking's, the package's, putting it in place)
CARD_KINDS = tuple((k, n) for k, n in NOTE_KINDS if k not in ("copy", "restart") and (LINUX or k != "no-tool"))


def sentence(kind, number, lang):
    """a failure's sentence in a language, as src/common/words.h has it, with its number"""
    english = ENGLISH["status-passing" if kind == "status" and (number >= 500 or number in (408, 429)) else kind]
    text = (cvtest.REPO / "src" / "common" / "words.h").read_text(encoding="utf-8")
    at = text.find('{{"' + english.replace('"', '\\"') + '"')
    if at < 0:
        return f"<{english} not in words.h>"
    block = text[at:text.find("}}", at)]
    words = [re.sub(r"\\(.)", r"\1", w) for w in re.findall(r'"((?:[^"\\]|\\.)*)"', block)]
    return words[LANGS.index(lang)].replace("{}", str(number))
SIZE = 8 << 20
# the vendor file the window's download asks for first (Windows: Streamline's zip; Linux: the DLSS SDK's licence)
VENDOR = "LICENSE.txt" if LINUX else "streamline-sdk-v2.14.1.zip"


def result(label, errors, warnings=()):
    return {"step": "download", "label": label, "ok": not errors, "errors": list(errors), "warnings": list(warnings)}


class Run:
    def __init__(self, pkg, env, out, server, data):
        self.pkg, self.env, self.out, self.server, self.data = pkg, env, out, server, data
        self.launcher = pkg / ("CastlevaniaLauncher" + EXE)
        self.work = pkg.parent / "downloads"
        self.work.mkdir(exist_ok=True)

    def fetch(self, url, to, more_env=None, prefix=(), timeout=240):
        """the launcher's --fetch: its exit code, the failure's name and number, the sentence, the seconds it took"""
        report = self.pkg / "update" / "fetch.txt"
        report.unlink(missing_ok=True)
        env = dict(self.env, **(more_env or {}))
        started = time.time()
        try:
            code = subprocess.run([*prefix, str(self.launcher), "--fetch", url, str(to)], cwd=self.pkg, env=env,
                                  timeout=timeout, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode
        except subprocess.TimeoutExpired:
            code = None
        lines = report.read_text(encoding="utf-8", errors="replace").splitlines() if report.exists() else []
        kind, number = (lines[0].split() + ["", ""])[:2] if lines else ("", "")
        return {"code": code, "kind": kind, "number": number, "sentence": lines[1] if len(lines) > 1 else "",
                "seconds": round(time.time() - started, 1)}

    def unpack(self, zip_path, into, names, tar=None):
        report = self.pkg / "update" / "fetch.txt"
        report.unlink(missing_ok=True)
        args = [str(self.launcher), "--unpack", str(zip_path), str(into)] + (["--tar", str(tar)] if tar else []) + names
        code = subprocess.run(args, cwd=self.pkg, env=self.env, timeout=120, stdout=subprocess.DEVNULL,
                              stderr=subprocess.DEVNULL).returncode
        lines = report.read_text(encoding="utf-8", errors="replace").splitlines() if report.exists() else []
        kind, number = (lines[0].split() + ["", ""])[:2] if lines else ("", "")
        return {"code": code, "kind": kind, "number": number, "sentence": lines[1] if len(lines) > 1 else ""}


def said(r):
    return f"exit {r['code']}, {r['kind'] or 'no report'} {r['number']}, \"{r['sentence']}\", {r.get('seconds', '?')} s"


def fetch_case(run, name, options, want, *, more_env=None, prefix=(), tool="", folder=None, checks=None, url=None,
               data=None, timeout=240):
    """one download of the made-up file by the launcher, options as download_server takes them; want: the failure's
    name, "none" when it should go through (then the file must be data: the made-up file unless given)"""
    label = f"{name}{' (' + tool + ')' if tool else ''}"
    folder = folder or run.work / label.replace(" ", "-").replace("(", "").replace(")", "")
    folder.mkdir(parents=True, exist_ok=True)
    to = folder / "made-up.bin"
    to.unlink(missing_ok=True)
    run.server.clear()
    r = run.fetch(url or run.server.url(options, "made-up.bin"), to, more_env=more_env, prefix=prefix, timeout=timeout)
    errors = []
    if r["kind"] != want:
        errors.append(f"{want} wanted: {said(r)}")
    part = Path(str(to) + ".part")
    wants = data if isinstance(data, tuple) else (run.data if data is None else data,)
    want_data = wants[0]
    if want == "none":
        if not to.exists() or to.read_bytes() not in wants:
            got = to.read_bytes() if to.exists() else b""
            spliced = len(got) > 1000 and got[:1000] == run.data[:1000] and got != want_data and want_data != run.data
            how = ", spliced: the first file's start, another's rest" if spliced else ""
            errors.append(f"the file is not the whole of what the server sent last ({len(got) if to.exists() else 'none'}"
                          f" of {len(want_data)} bytes{how})")
        if r["code"] != 0:
            errors.append(f"exit code {r['code']}")
    else:
        if to.exists() or part.exists():
            errors.append(f"left behind: {', '.join(p.name for p in (to, part) if p.exists())}")
        if not r["sentence"]:
            errors.append("no sentence for the player")
    reqs = run.server.requests("made-up.bin")
    warnings = []
    if checks:
        checks(r, reqs, errors, warnings)
    seen = "; ".join(f"{'other host ' if q['port'] == run.server.other_port else ''}{q['range'] or 'whole'}"
                     f"{' If-Range' if q['ifrange'] else ''}->{q['status']} {q['sent']}{' cut' if q['cut'] else ''}"
                     for q in reqs)
    detail = f"{said(r)}; server: {seen}"
    print(f"  {'ok  ' if not errors else 'FAIL'} {label}: {detail}", flush=True)
    return result(f"{label}: {want}" + (f" ({options})" if options != "-" else ""), errors,
                  warnings + [detail])


def continued(at):
    """a later request asked for the rest, from where the part stopped: past its start, at most where the cut was (a
    reset loses what was still on its way)"""
    def check(r, reqs, errors, warnings):
        cut = SIZE * at // 100
        starts = [int(q["range"][6:-1]) for q in reqs[1:] if (q["range"] or "").startswith("bytes=")]
        if not any(0 < s <= cut for s in starts):
            errors.append(f"not continued from where it stopped, at most {cut} ({[q['range'] for q in reqs]})")
    return check


def asked_again(least):
    def check(r, reqs, errors, warnings):
        if len(reqs) < least:
            errors.append(f"asked {len(reqs)} times, not {least} or more (a server busy for a moment is asked again)")
    return check


def asked_once(r, reqs, errors, warnings):
    if len(reqs) != 1:
        errors.append(f"asked {len(reqs)} times: a file that is not there is not asked again")


def number_is(n):
    def check(r, reqs, errors, warnings):
        if r["number"] != str(n):
            errors.append(f"its number is {r['number']}, not {n}")
    return check


def both(*checks):
    def check(*a):
        for c in checks:
            c(*a)
    return check


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


def read_only(folder, on):
    if LINUX:
        folder.chmod(0o555 if on else 0o755)
    else:
        user = os.environ.get("USERNAME", "")
        if on:
            subprocess.run(["icacls", str(folder), "/deny", f"{user}:(OI)(CI)(W,AD,WD)"], capture_output=True)
        else:
            subprocess.run(["icacls", str(folder), "/remove:d", user], capture_output=True)


def download_cases(run, only):
    results = []

    def want(name):
        return not only or name in only

    if want("plain"):
        results.append(fetch_case(run, "plain", "-", "none"))
    if want("cut-once"):
        results.append(fetch_case(run, "cut-once", "cutonce80", "none", checks=continued(80)))
    if want("reset-once"):
        results.append(fetch_case(run, "reset-once", "resetonce80", "none", checks=continued(80)))
    if want("stall-once"):
        results.append(fetch_case(run, "stall-once", "stallonce", "none", checks=continued(81)))  # past 80%: its next 64 KiB
    if want("cut-always"):
        results.append(fetch_case(run, "cut-always", "cut80", "cut", checks=asked_again(3)))
    if want("404"):
        results.append(fetch_case(run, "404", "status404", "status", checks=both(number_is(404), asked_once)))
    if want("503"):
        results.append(fetch_case(run, "503", "status503", "status", checks=both(number_is(503), asked_again(2))))
    if want("503-once"):
        results.append(fetch_case(run, "503-once", "status503once", "none", checks=asked_again(2)))
    if want("no-range"):
        def restarted(r, reqs, errors, warnings):
            if len(reqs) < 2 or reqs[-1]["status"] != 200:
                errors.append("not started over with the whole file")
        results.append(fetch_case(run, "no-range", "norange,cutonce80", "none", checks=restarted))
    if want("redirect"):
        results.append(fetch_case(run, "redirect", "redirect", "none"))
    def range_reached(other_host):
        """the continue reached the host that sends the file with its Range, and was answered 206 (a Range lost on
        the redirect would start the file over each time: the player's cut at 80% then never ends)"""
        def check(r, reqs, errors, warnings):
            cut = SIZE * 80 // 100
            sent = [q for q in reqs if q["status"] in (200, 206) and (q["port"] == run.server.other_port) == other_host]
            if not any(q["status"] == 206 and q["range"] and 0 < int(q["range"][6:-1]) <= cut for q in sent):
                errors.append("the continue after the redirect" + (" to another host" if other_host else "") +
                              f" did not ask its host for the rest with Range and get 206 ({[(q['host'], q['range'], q['status']) for q in reqs]})")
        return check

    if want("redirect-cut"):
        results.append(fetch_case(run, "redirect-cut", "redirect,cutonce80", "none", checks=range_reached(False)))
    if want("redirect-host-cut"):
        # GitHub's release files: github.com sends on to another host (its asset host); here localhost on another port
        results.append(fetch_case(run, "redirect-host-cut", "redirecthost,cutonce80", "none",
                                  checks=range_reached(True)))
    # the same file continued, or started over: never two files spliced (S2)
    changed = run.server.version("made-up.bin", True)
    if want("changed"):
        # the file replaced by another of the same size between the cut and the continue: If-Range brings it whole
        def restarted_whole(r, reqs, errors, warnings):
            if not any(q["ifrange"] for q in reqs[1:]):
                errors.append("the continue did not send If-Range")
        results.append(fetch_case(run, "changed", "cutonce80,change", "none", data=changed, checks=restarted_whole))
    if want("changed-size"):
        # another size, and a server that does not take If-Range: the 206's whole size is not the first answer's
        results.append(fetch_case(run, "changed-size", "cutonce80,changesize,noifrange", "none",
                                  data=changed + b"\x00" * 4096))
    if want("wrong-range"):
        # a 206 from another byte than asked: from the start
        results.append(fetch_case(run, "wrong-range", "cutonce80,wrongrange", "none"))
    if want("html-continue"):
        # a 200 page on the continue (a captive portal's): the part dropped, the page taken whole (the pin or GitHub's
        # SHA-256 then turns it away) or (curl, wget: they will not take a 200 for a continue) the file asked again
        # whole, never the page put after the part
        results.append(fetch_case(run, "html-continue", "cutonce80,htmlcontinue", "none",
                                  data=(download_server.HTML, run.data)))
    if want("trickle-once"):
        # 4 bytes every half second after 80%: no receive timeout ends it; the launcher's own minute does
        def in_time(r, reqs, errors, warnings):
            if r["seconds"] > 100:  # the launcher's minute from where the trickle began, then the rest
                errors.append(f"it took {r['seconds']} s")
        results.append(fetch_case(run, "trickle-once", "trickleonce", "none", checks=both(continued(81), in_time)))
    if want("connect-silent"):
        # an address whose packets go nowhere (TEST-NET-1, RFC 5737), as a firewall that drops them in silence: the
        # sentence within a minute, not after five tries of 30 s
        def soon(r, reqs, errors, warnings):
            if r["seconds"] > 60:
                errors.append(f"it took {r['seconds']} s before it said so")
        results.append(fetch_case(run, "connect-silent", "-", "connect", url="http://192.0.2.1:9/-/made-up.bin",
                                  checks=soon))
    if want("connect"):
        folder = run.work / "connect"
        folder.mkdir(exist_ok=True)
        to = folder / "made-up.bin"
        r = run.fetch(f"http://127.0.0.1:{free_port()}/-/made-up.bin", to)
        errors = [] if r["kind"] == "connect" else [f"connect wanted: {said(r)}"]
        if to.exists() or Path(str(to) + ".part").exists():
            errors.append("a file left behind")
        print(f"  {'ok  ' if not errors else 'FAIL'} connect: {said(r)}", flush=True)
        results.append(result("connect: no server on the port", errors, [said(r)]))
    if want("read-only"):
        folder = run.work / "read-only"
        folder.mkdir(exist_ok=True)
        read_only(folder, True)
        try:
            results.append(fetch_case(run, "read-only", "-", "folder", folder=folder))
        finally:
            read_only(folder, False)
    if want("disk-full"):
        if LINUX:
            folder = run.work / "disk-full"
            folder.mkdir(exist_ok=True)
            probe = subprocess.run(["unshare", "-rm", "sh", "-c", f"mount -t tmpfs -o size=2m tmpfs '{folder}'"],
                                   capture_output=True)
            if probe.returncode != 0:
                results.append(result("disk-full: a 2 MiB tmpfs", [f"unshare -rm could not mount a tmpfs: "
                                                                   f"{probe.stderr.decode(errors='replace')[-200:]}"]))
            else:
                # the launcher inside the namespace whose tmpfs the folder is
                results.append(fetch_case(run, "disk-full", "-", "disk-full", folder=folder, prefix=(
                    "unshare", "-rm", "sh", "-c", f"mount -t tmpfs -o size=2m tmpfs '{folder}' && exec \"$0\" \"$@\"")))
        else:
            results.append(fetch_case(run, "disk-full", "-", "disk-full", more_env={"CV_TEST_DISK_FULL": str(1 << 20)}))
    if LINUX:
        # wget alone on the PATH (no curl)
        bin_dir = run.work / "wget-only"
        bin_dir.mkdir(exist_ok=True)
        wget = shutil.which("wget", path="/usr/local/bin:/usr/bin:/bin")
        if wget and not (bin_dir / "wget").exists():
            (bin_dir / "wget").symlink_to(wget)
        env = {"PATH": str(bin_dir)}
        if not wget:
            results.append(result("wget: the cases with wget alone", ["no wget on this PC"]))
        else:
            for name, options, w, checks in (("cut-once", "cutonce80", "none", continued(80)),
                                             ("cut-always", "cut80", "cut", None),
                                             ("404", "status404", "status", number_is(404)),
                                             ("no-range", "norange,cutonce80", "none", None)):
                if want(name):
                    results.append(fetch_case(run, name, options, w, more_env=env, tool="wget", checks=checks))
    return results


def unpack_cases(run, only):
    """Windows: the unpacking by Windows' tar.exe"""
    results = []
    names = ["license.txt", "bin/x64/sl.common.dll", "bin/x64/nvngx_dlss.license.txt"]

    def make_zip(path):
        path.parent.mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
            for n in names + ["bin/x64/other.dll", "docs/readme.txt"]:
                z.writestr(n, (n * 1000).encode())

    def case(label, zip_path, into, members, want, tar=None):
        into.mkdir(parents=True, exist_ok=True)
        r = run.unpack(zip_path, into, members, tar)
        errors = [] if r["kind"] == want else [f"{want} wanted: {said(r)}"]
        if want == "none":
            missing = [n for n in members if not (into / n).is_file()]
            if missing:
                errors.append(f"not unpacked: {missing}")
        elif not r["sentence"]:
            errors.append("no sentence for the player")
        print(f"  {'ok  ' if not errors else 'FAIL'} {label}: {said(r)}", flush=True)
        return result(label, errors, [said(r)])

    base = run.work / "unpack"
    if not only or "unpack" in only:
        z = base / "plain" / "streamline.zip"
        make_zip(z)
        results.append(case("unpack: the named members out of a zip", z, z.parent, names, "none"))
        odd = base / "загрузка ü 下载"
        z = odd / "streamline.zip"
        make_zip(z)
        results.append(case("unpack: in a folder named outside the code page (загрузка ü 下载)", z, odd, names, "none"))
        z = base / "no-tar" / "streamline.zip"
        make_zip(z)
        results.append(case("unpack: no tar.exe", z, z.parent, names, "no-tar", tar=base / "none" / "tar.exe"))
        z = base / "broken" / "streamline.zip"
        z.parent.mkdir(parents=True, exist_ok=True)
        z.write_bytes(random.Random(7).randbytes(100000))
        results.append(case("unpack: a broken zip", z, z.parent, names, "unpack"))
        z = base / "missing" / "streamline.zip"
        make_zip(z)
        results.append(case("unpack: a member not in the zip", z, z.parent, names + ["bin/x64/not-there.dll"], "unpack"))
    return results


def close(la, errors):
    """the test's launcher ended; one still there 10 s after it was killed is said, and the test goes on"""
    try:
        la.close()
    except subprocess.TimeoutExpired:
        errors.append(f"the launcher (pid {la.proc.pid}) was still there 10 s after it was killed")


def note_cases(run):
    """each failure's sentence in each language in the sidebar's note (CV_NOTE_SHOW, lasting as a failure's is): under
    the language box, not over it, inside the sidebar (the sentences are short: the sidebar is narrow), and the words
    the launcher's words.h gives that language"""
    errors, worst = [], {}
    for code in LANGS:
        launcher_test.set_settings(run.pkg, launcher_language=code)
        for kind, number in NOTE_KINDS:
            la = launcher_test.Launcher(run.pkg, run.env, run.out, args=("--page", "graphics"),
                                        more_env={"CV_NOTE_SHOW": f"{kind},{number}"})
            try:
                got = launcher_test.wait(lambda: (lambda c: c.get("note") and c.get("language") and c)(
                    la.read().get("controls", {})), 15)  # WSL draws its first frames slowly
                texts = la.read().get("texts", [])
                if not got:
                    errors.append(f"{code} {kind}: no note drawn (controls {sorted(la.read().get('controls', {}))[:8]})")
                    continue
                note, box = got["note"], got["language"]
                side = max([v[2] for k, v in got.items() if k.startswith("page.")] + [box[2]])
                worst[code] = max(worst.get(code, (0, "")), (note[3] - note[1], f"{kind} {number}"))
                if note[1] < box[3] - 1:
                    errors.append(f"{code} {kind}: the note {note} runs over the language box {box}")
                if note[2] > side + 2:
                    errors.append(f"{code} {kind}: the note {note} runs past the sidebar's edge {side}")
                want = sentence(kind, number, code)
                if want not in texts:
                    errors.append(f"{code} {kind} {number}: not its words \"{want}\" ({texts[:3]})")
                if code == "de" and kind == "copy":
                    la.shot(f"note-{code}-{kind}")
            finally:
                close(la, errors)
    launcher_test.set_settings(run.pkg, launcher_language="en")
    tall = ", ".join(f"{c} {h}px ({k})" for c, (h, k) in worst.items())
    print(f"  {'ok  ' if not errors else 'FAIL'} the note in seven languages: tallest {tall}", flush=True)
    return result("the sidebar's note: each failure's sentence in each language, under the language box", errors,
                  [f"tallest note per language: {tall}"])


def card_cases(run):
    """the Home page's update row after an update that failed at each step (CV_UPDATE_SHOW=<release>,failed:<failure>),
    in each language: its words that language's sentence, before the Release notes and Update buttons (or on a row of
    their own above them), at most two lines, the note under them not over the row"""
    errors, worst = [], {}

    def cross(a, b):
        return min(a[2], b[2]) > max(a[0], b[0]) and min(a[3], b[3]) > max(a[1], b[1])

    for code in LANGS:
        launcher_test.set_settings(run.pkg, launcher_language=code)
        for kind, number in CARD_KINDS:
            want = sentence(kind, number, code)
            la = launcher_test.Launcher(run.pkg, run.env, run.out,
                                        more_env={"CV_UPDATE_SHOW": f"9.99.0,failed:{kind},{number}"})
            try:
                def row():
                    c = la.read().get("controls", {})
                    parts = [c.get("status:" + want), c.get("update.notes"), c.get("update.apply"), c.get("update.note")]
                    return parts if all(parts) else None

                got = launcher_test.wait(row, 15)
                if not got:
                    errors.append(f"{code} {kind} {number}: the row does not say \"{want}\" ({la.statuses()[:4]})")
                    continue
                words, notes, apply, note = got
                worst[code] = max(worst.get(code, (0, "")), (words[3] - words[1], f"{kind} {number}"))
                if cross(words, notes) or cross(words, apply):
                    errors.append(f"{code} {kind}: the words {words} run into the buttons {notes} {apply}")
                if words[3] - words[1] > 44:
                    errors.append(f"{code} {kind}: the words {words} are broken into more than two lines")
                if cross(note, words) or cross(note, notes) or cross(note, apply):
                    errors.append(f"{code} {kind}: the note {note} is over the row ({words}, {notes}, {apply})")
                if code == "fr" and kind == "place":
                    la.shot(f"card-{code}-{kind}")
            finally:
                close(la, errors)
    launcher_test.set_settings(run.pkg, launcher_language="en")
    tall = ", ".join(f"{c} {h}px ({k})" for c, (h, k) in worst.items())
    print(f"  {'ok  ' if not errors else 'FAIL'} the update row in seven languages: tallest {tall}", flush=True)
    return result("the update row: each step's failure in each language, before its buttons, two lines at most",
                  errors, [f"tallest words per language: {tall}"])


def framegen_cases(run, only):
    """the vendors' files put in place only once checked (S3), by --download-framegen against the test's server
    (CV_DOWNLOAD_FROM): a file already there (standing for a good one) is left as it is when the new download is not
    the pinned file, and when the launcher is killed during the download; no .part or unchecked file under the name
    the game loads (Windows: AMD's loader DLL; Linux: the DLSS SDK's licence, the first of its files)"""
    results = []
    if only and "pin-keeps" not in only:
        return results
    kind = 2 if LINUX else 1
    name = "LICENSE.txt" if LINUX else "amd_fidelityfx_loader_dx12.dll"
    target = run.pkg / ("licences/NVIDIA-DLSS-SDK-licence.txt" if LINUX else name)
    good = b"the file that was here, checked before: kept\n" * 100
    env = dict(run.env, CV_DOWNLOAD_FROM=run.server.base)

    def files_near():
        return sorted(p.name for p in target.parent.iterdir() if p.name.startswith(target.name))

    for label, options in (("pin-keeps", "-"), ("pin-keeps-killed", "stall")):
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(good)
        run.server.clear()
        run.server.options_for[name] = options
        errors = []
        args = [str(run.launcher), "--download-framegen", str(kind)]
        if options == "-":
            r = subprocess.run(args, cwd=run.pkg, env=env, timeout=240, stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL)
            report = run.pkg / "update" / "fetch.txt"
            rep = report.read_text(encoding="utf-8", errors="replace").split() if report.exists() else []
            if r.returncode == 0 or not rep or rep[0] != "digest":
                errors.append(f"digest wanted: exit {r.returncode}, {' '.join(rep[:2]) or 'no report'}")
        else:
            proc = subprocess.Popen(args, cwd=run.pkg, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            if not launcher_test.wait(lambda: any(q["sent"] >= 65536 for q in run.server.requests(name)), 60):
                errors.append("the download never reached the server")
            time.sleep(1)
            proc.kill()  # a crash, a power cut: no close
            proc.wait(timeout=10)
            if LINUX:  # the tool it ran, left behind by the kill
                subprocess.run(["pkill", "-f", "--", run.server.base], capture_output=True)
        if not target.exists() or target.read_bytes() != good:
            errors.append(f"the file that was there is gone or changed ({target.stat().st_size if target.exists() else 'gone'})")
        unchecked = [n for n in files_near() if n not in (target.name, target.name + ".part", target.name + ".headers",
                                                              target.name + ".trace")]
        if unchecked or (options == "-" and target.name + ".part" in files_near()):
            errors.append(f"left beside it: {files_near()}")
        if not run.server.requests(name):
            errors.append("the server was not asked for the file")
        print(f"  {'ok  ' if not errors else 'FAIL'} {label}: {files_near()}", flush=True)
        results.append(result(f"{label}: a file already there kept when the download is not the pinned one"
                              + (" (the launcher killed during it)" if options != "-" else ""), errors, [str(files_near())]))
        (target.parent / (target.name + ".part")).unlink(missing_ok=True)
    run.server.options_for.clear()
    target.unlink(missing_ok=True)
    return results


def window_cases(run, only):
    """the Graphics page's Download from NVIDIA, asked of the test's server (CV_DOWNLOAD_FROM)"""
    results = []
    # Windows: frame generation by NVIDIA DLSS shows its download on any card; Linux: DLSS anti-aliasing, on an NVIDIA
    # RTX card (this PC's, through WSL's Direct3D 12)
    if LINUX:
        launcher_test.set_settings(run.pkg, antialiasing=2, frame_generation=0, launcher_language="en")
    else:
        launcher_test.set_settings(run.pkg, frame_generation=2, antialiasing=0, launcher_language="en")
    env = {"CV_DOWNLOAD_FROM": run.server.base}
    button = "Download from NVIDIA"

    def leftovers():
        return [str(p.relative_to(run.pkg)) for p in run.pkg.rglob("*") if p.name.endswith(".part")
                or p.name == "streamline-download"]

    def note_says(la, words, timeout):
        return launcher_test.wait(lambda: any(words in t for t in la.read().get("texts", [])), timeout)

    # window-bypass (S4): CV_DOWNLOAD_FROM in a form that reads as 127.0.0.1 but names another host (127.0.0.1:1 as
    # user and password, the host after the @): refused, nothing asked of anyone
    bypass = f"http://127.0.0.1:1@localhost:{run.server.other_port}"
    for label, options, words, more in (
            ("window-cut", "cutonce80", "The download is not the expected file", {}),
            ("window-404", "status404", "the server answered 404.", {}),
            ("window-bypass", "-", "The download could not connect", {"CV_DOWNLOAD_FROM": bypass})):
        if only and label not in only:
            continue
        run.server.clear()
        run.server.options_for[VENDOR] = options
        la = launcher_test.Launcher(run.pkg, run.env, run.out, args=("--page", "graphics"), more_env=dict(env, **more))
        errors, warnings = [], []
        try:
            if not la.click(button):
                errors.append(f"no {button} button ({sorted(la.read().get('controls', {}))[:12]})")
            elif not note_says(la, words, 90):
                errors.append(f"the note never said \"{words}\" ({la.read().get('texts', [])})")
            elif label == "window-404":
                # a failure's note stays until the player's next action (it faded after 4 s through 1.15.1's first
                # build): there 6 s on, gone once another page is opened
                time.sleep(6)
                if not note_says(la, words, 1):
                    errors.append("the failure's note was gone 6 s later, with nothing done")
                elif not la.click("page.1") or launcher_test.wait(lambda: not note_says(la, words, 0.1), 4) is None:
                    errors.append("the failure's note still there after another page was opened")
            reqs = run.server.requests(VENDOR)
            if options.startswith("cut") and not any(q["range"] for q in reqs[1:]):
                errors.append(f"not continued after the cut ({[(q['range'], q['status']) for q in reqs]})")
            if label == "window-bypass" and run.server.requests():
                errors.append(f"CV_DOWNLOAD_FROM={bypass} was taken: the server was asked "
                              f"{[(q['host'], q['path']) for q in run.server.requests()]}")
            if (run.pkg / "streamline").is_dir() and any((run.pkg / "streamline").iterdir()):
                errors.append("files put in streamline from a download that is not NVIDIA's")
        finally:
            close(la, errors)
        if leftovers():
            errors.append(f"left behind: {leftovers()}")
        detail = "; ".join(f"{q['host']} {q['range'] or 'whole'}->{q['status']} {q['sent']}" for q in run.server.requests())
        print(f"  {'ok  ' if not errors else 'FAIL'} {label}: {detail or 'nothing asked'}", flush=True)
        results.append(result(f"{label}: Download from NVIDIA, {options}{' ' + str(more) if more else ''}: \"{words}\"",
                              errors, warnings + [detail]))

    if not only or "window-close" in only:
        run.server.clear()
        run.server.options_for[VENDOR] = "stall"
        la = launcher_test.Launcher(run.pkg, run.env, run.out, args=("--page", "graphics"), more_env=env)
        errors, took = [], None
        try:
            if not la.click(button):
                errors.append(f"no {button} button")
            elif not launcher_test.wait(lambda: any(q["sent"] >= 65536 for q in run.server.requests(VENDOR)), 30):
                errors.append("the download never reached the server")
            else:
                time.sleep(1.5)
                if la.proc.poll() is not None:
                    errors.append(f"the launcher ended by itself (exit code {la.proc.returncode}) before its close")
                started = time.time()
                if LINUX:
                    # the launcher's window closed (SDL's quit on SIGTERM), its own process alone: not curl or wget,
                    # which cvtest.close_window's whole family would end too
                    os.kill(la.proc.pid, 15)
                else:
                    cvtest.close_window(la.proc, la.win)
                try:
                    la.proc.wait(timeout=20)
                    took = round(time.time() - started, 1)
                    if la.proc.returncode != 0:
                        errors.append(f"it ended with exit code {la.proc.returncode}, not 0")
                    if took > 8:
                        errors.append(f"it took {took} s to close")
                except subprocess.TimeoutExpired:
                    errors.append("still running 20 s after its window was closed (its close waits for the download)")
        finally:
            if la.proc.poll() is None:
                close(la, errors)
        time.sleep(0.5)
        if leftovers():
            errors.append(f"left behind: {leftovers()}")
        print(f"  {'ok  ' if not errors else 'FAIL'} window-close: closed in {took} s", flush=True)
        results.append(result("window-close: closed while the download stalls, gone within seconds, nothing left",
                              errors, [f"closed in {took} s"]))
    run.server.options_for.clear()
    launcher_test.set_settings(run.pkg, frame_generation=0, antialiasing=0)
    return results


def main():
    for stream in (sys.stdout, sys.stderr):  # the folder named outside the code page, printed into the suite's log
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="replace")
    args = [a for i, a in enumerate(sys.argv[1:], 1) if not a.startswith("--") and sys.argv[i - 1] != "--only"]
    if len(args) != 1:
        print(__doc__)
        return 2
    only = set(sys.argv[sys.argv.index("--only") + 1].split(",")) if "--only" in sys.argv else set()
    release = Path(args[0]).resolve()
    out = cvtest.REPO / "out" / "test" / f"download-{time.strftime('%Y%m%d-%H%M%S')}"
    out.mkdir(parents=True)
    installed = launcher_test.setup(release, "download")
    if not installed:
        return 2
    root, pkg, env, _ = installed
    launcher_test.set_settings(pkg, launcher_language="en", update_check=False)
    data = random.Random(38).randbytes(SIZE)
    server = download_server.Server({"made-up.bin": data, VENDOR: data, "license.md": data,
                                     "amd_fidelityfx_loader_dx12.dll": data})
    run = Run(pkg, env, out, server, data)
    results = []
    try:
        print("downloads (--fetch):", flush=True)
        results += download_cases(run, only)
        if not LINUX:
            print("unpacking (--unpack):", flush=True)
            results += unpack_cases(run, only)
        print("the vendors' files, put in place once checked (--download-framegen):", flush=True)
        results += framegen_cases(run, only)
        if not only or "note" in only:
            print("the sidebar's note:", flush=True)
            results.append(note_cases(run))
        if not only or "card" in only:
            print("the update row:", flush=True)
            results.append(card_cases(run))
        print("the window:", flush=True)
        results += window_cases(run, only)
    finally:
        server.close()
    failed = any(not r["ok"] for r in results)
    cvtest.report(out, "download", results, failed)
    for r in results:
        print(f"{'ok  ' if r['ok'] else 'FAIL'} {r['label']}" + "".join(f"\n       {e}" for e in r["errors"]))
    print(f"{'FAILED' if failed else 'passed'}: {out / 'report.md'}")
    if not failed and "--keep" not in sys.argv:
        for p in (run.work / "read-only",):
            if p.exists():
                read_only(p, False)
        shutil.rmtree(root, ignore_errors=True)
    else:
        print(f"kept: {pkg}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
