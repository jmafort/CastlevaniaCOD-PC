r"""Discord Rich Presence (src/common/presence.cpp) against a stand-in for the Discord app: its local pipe (Windows) or
socket (Linux) served here, scenarios/presence.json played, and what the game sent checked. Nothing reaches a Discord
that runs on this PC: a game a test drives connects only to CV_PRESENCE_PIPE.

usage: python -I tools/cvtest/presence_test.py [--build out/build/release] [--release eu] [--override]

  hello      each connection uses the project ID, or the ID in the settings file with --override
  title      the title screen is said before any play
  play       the first area with its level, on later connections too
  message    every update names the process, a start time that never moves and the picture, and nothing else
  pace       updates of one connection are 15 seconds apart or more
  ping       a ping is answered with its own bytes
  switch     turned off in the settings menu the game hangs up, which is what clears a profile; on again it connects
"""
import json
import os
import socket
import struct
import subprocess
import sys
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
PROJECT_ID = "1587834108812197922"
OVERRIDE_ID = "12345678901234567"
WINDOWS = os.name == "nt"


class WindowsEnd:
    """one instance of a named pipe, a client at a time"""

    def __init__(self, name):
        import ctypes
        from ctypes import wintypes
        self.c, self.k = ctypes, ctypes.WinDLL("kernel32", use_last_error=True)
        self.k.CreateNamedPipeW.restype = wintypes.HANDLE
        self.k.CreateNamedPipeW.argtypes = [wintypes.LPCWSTR] + [wintypes.DWORD] * 6 + [wintypes.LPVOID]
        for f in ("ConnectNamedPipe", "DisconnectNamedPipe", "PeekNamedPipe", "ReadFile", "WriteFile"):
            getattr(self.k, f).restype = wintypes.BOOL
        p = wintypes.LPVOID
        self.k.ConnectNamedPipe.argtypes = [wintypes.HANDLE, p]
        self.k.DisconnectNamedPipe.argtypes = [wintypes.HANDLE]
        self.k.PeekNamedPipe.argtypes = [wintypes.HANDLE, p, wintypes.DWORD, p, p, p]
        self.k.ReadFile.argtypes = self.k.WriteFile.argtypes = [wintypes.HANDLE, p, wintypes.DWORD, p, p]
        # PIPE_ACCESS_DUPLEX, bytes, one instance
        self.h = self.k.CreateNamedPipeW("\\\\.\\pipe\\" + name, 3, 0, 1, 65536, 65536, 0, None)
        if self.h == wintypes.HANDLE(-1).value:
            raise OSError(f"CreateNamedPipe: {ctypes.get_last_error()}")

    def accept(self):
        if not self.k.ConnectNamedPipe(self.h, None) and self.c.get_last_error() != 535:  # connected already
            raise OSError(f"ConnectNamedPipe: {self.c.get_last_error()}")

    def read(self):
        """what has arrived, b"" for nothing yet, None once the game has hung up"""
        there, n = self.c.c_ulong(), self.c.c_ulong()
        if not self.k.PeekNamedPipe(self.h, None, 0, None, self.c.byref(there), None):
            return None
        if not there.value:
            return b""
        b = self.c.create_string_buffer(there.value)
        return b.raw[:n.value] if self.k.ReadFile(self.h, b, there.value, self.c.byref(n), None) else None

    def write(self, data):
        n = self.c.c_ulong()
        self.k.WriteFile(self.h, data, len(data), self.c.byref(n), None)

    def hang_up(self):
        self.k.DisconnectNamedPipe(self.h)


class LinuxEnd:
    def __init__(self, path):
        self.s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.s.bind(path)
        self.s.listen(1)
        self.c = None

    def accept(self):
        self.c = self.s.accept()[0]
        self.c.setblocking(False)

    def read(self):
        try:
            return self.c.recv(65536) or None
        except BlockingIOError:
            return b""
        except OSError:
            return None

    def write(self, data):
        self.c.sendall(data)

    def hang_up(self):
        self.c.close()


def message(op, body):
    return struct.pack("<ii", op, len(body)) + body


class Discord(threading.Thread):
    """each connection a list of (seconds, opcode, body)"""

    def __init__(self, end):
        super().__init__(daemon=True)
        self.end, self.connections, self.error = end, [], None

    def run(self):
        try:
            while True:
                self.end.accept()
                got, buffer = [], b""
                self.connections.append(got)
                while (data := self.end.read()) is not None:
                    buffer += data
                    while len(buffer) >= 8:
                        op, size = struct.unpack("<ii", buffer[:8])
                        if len(buffer) < 8 + size:
                            break
                        body, buffer = buffer[8:8 + size], buffer[8 + size:]
                        got.append((time.monotonic(), op, body))
                        if op == 0:  # in two pieces, as a pipe may give them
                            dispatch = {"cmd": "DISPATCH", "evt": "READY", "data": {"v": 1}}
                            separators = (",", ":") if len(self.connections) == 1 else (", ", ": ")
                            ready = message(1, json.dumps(dispatch, separators=separators).encode())
                            self.end.write(ready[:5])
                            time.sleep(0.7)
                            self.end.write(ready[5:] + message(3, b'{"ping":1}'))
                        elif op == 1:
                            nonce = json.loads(body)["nonce"]
                            self.end.write(message(1, json.dumps({"cmd": "SET_ACTIVITY", "evt": None, "nonce": nonce,
                                                                  "data": {}}).encode()))
                    time.sleep(0.05)
                self.end.hang_up()
        except Exception as e:  # said in the results
            self.error = f"{type(e).__name__}: {e}"


def check(connections, app_id):
    """(case, problem or None) for each case"""
    out = {}
    hellos = [json.loads(c[0][2]) if c and c[0][1] == 0 else None for c in connections]
    expected = {"v": 1, "client_id": app_id}
    out["hello"] = None if hellos and all(h == expected for h in hellos) else f"expected {expected}, got {hellos}"
    updates = [[(t, json.loads(b)) for t, op, b in c if op == 1] for c in connections]
    said = [[(m["args"]["activity"]["details"], m["args"]["activity"].get("state")) for _, m in c] for c in updates]
    out["title"] = None if said and said[0] and said[0][0] == ("Title screen", None) else f"said first: {said[:1]}"
    out["play"] = None if said and all(any(d == "Abandoned Castle" and s and s.startswith("Lv 1") for d, s in c)
                                       for c in said) else f"said: {said}"
    every = [m for c in updates for _, m in c]
    keys = [m for m in every if m["cmd"] != "SET_ACTIVITY" or set(m["args"]) != {"pid", "activity"}
            or not set(m["args"]["activity"]) <= {"details", "state", "timestamps", "assets"}
            or m["args"]["activity"]["assets"] != {"large_image": "icon", "large_text": "Unofficial fan-made PC port"}]
    ids = {(m["args"]["pid"], m["args"]["activity"]["timestamps"]["start"]) for m in every if m not in keys}
    out["message"] = None if every and not keys and len(ids) == 1 else f"unexpected {keys[:1]}, processes and starts {ids}"
    gaps = [b[0] - a[0] for c in updates for a, b in zip(c, c[1:])]
    out["pace"] = None if gaps and min(gaps) > 14.5 else f"seconds between updates: {[round(g, 1) for g in gaps]}"
    out["ping"] = None if connections and all(any(op == 4 and b == b'{"ping":1}' for _, op, b in c)
                                              for c in connections) else "a ping without its answer"
    out["switch"] = None if len(connections) == 2 else f"{len(connections)} connections, not 2"
    return out, said


def main():
    args = sys.argv[1:]
    app_id = PROJECT_ID
    if "--override" in args:
        args.remove("--override")
        app_id = OVERRIDE_ID
        args += ["--set", "discord_application_id=" + json.dumps(app_id)]
    name = f"cv-presence-test-{os.getpid()}"
    if not WINDOWS:
        name = f"/tmp/{name}"
    discord = Discord((WindowsEnd if WINDOWS else LinuxEnd)(name))
    discord.start()
    r = subprocess.run([sys.executable, "-I", str(HERE / "cvtest.py"), str(HERE / "scenarios" / "presence.json"),
                        *args], env=dict(os.environ, CV_PRESENCE_PIPE=name))
    time.sleep(0.5)
    if not WINDOWS:
        os.unlink(name)
    out, said = check(discord.connections, app_id)
    out["scenario"] = f"cvtest ended with {r.returncode}" if r.returncode else None
    out["discord"] = discord.error
    for case, problem in out.items():
        print(f"{'FAIL' if problem else 'ok':<5} {case}{': ' + problem if problem else ''}")
    print(f"said: {said}")
    return 1 if any(out.values()) else 0


if __name__ == "__main__":
    sys.exit(main())
