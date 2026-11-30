"""A small HTTP server for the launcher's download tests (download_test.py), Python's standard library alone, bound to
127.0.0.1: it serves made-up files and misbehaves as a path asks, so the launcher's downloads (launcher.cpp's Download
on Windows, FetchUrl's curl and wget on Linux) meet a cut connection, a status, a redirect and a server without Range.

A request's path is /<options>/<name>: <name> one of the files given (by its name), <options> comma-separated, "-" for
none:
  cut<P>        the connection closed once P percent of the file is sent, every time (a resumed request too: it gets
                nothing more past that point)
  cutonce<P>    the same, on the first request for this path only
  reset<P>, resetonce<P>  the same, the connection reset (an RST, as a router or a proxy that drops it) rather than
                closed
  norange       Range ignored: the whole file with a 200
  status<N>     answers N (with a short body) every time; status<N>once on the first request only
  redirect      a 302 to the same path without it (once followed, the file)
  stall         64 KiB sent, then nothing more until the client goes (a stalled connection); stallonce on the first
                request only, at 80% of the file (the client's timeout, then its retry)
The vendors' own paths (the launcher's CV_DOWNLOAD_FROM: /<their path>/<name>) take the options set for that name
(options_for), none by default. Each request is logged (path, Range, what it answered and sent) for the test.
"""
import re
import socket
import struct
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


class Server:
    def __init__(self, files):
        self.files = dict(files)  # name -> bytes
        self.options_for = {}  # name -> options, for the vendors' paths
        self.log = []
        self.seen = {}  # path -> requests so far
        self.lock = threading.Lock()
        self.stop = threading.Event()
        outer = self

        class Handler(BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def log_message(self, *args):
                pass

            def do_GET(self):
                outer.handle(self)

        class Quiet(ThreadingHTTPServer):
            def handle_error(self, request, client_address):
                pass  # a client that went (a cut, a launcher closed) is no error of the test's

        self.httpd = Quiet(("127.0.0.1", 0), Handler)
        self.httpd.daemon_threads = True
        self.port = self.httpd.server_address[1]
        self.base = f"http://127.0.0.1:{self.port}"
        self.thread = threading.Thread(target=self.httpd.serve_forever, daemon=True)
        self.thread.start()

    def url(self, options, name):
        return f"{self.base}/{options or '-'}/{name}"

    def close(self):
        self.stop.set()
        self.httpd.shutdown()
        self.httpd.server_close()

    def requests(self, name=None):
        with self.lock:
            return [r for r in self.log if name is None or r["path"].endswith("/" + name)]

    def clear(self):
        with self.lock:
            self.log.clear()
            self.seen.clear()

    def handle(self, h):
        path = h.path.split("?")[0]
        parts = path.strip("/").split("/")
        with self.lock:
            n = self.seen.get(path, 0)
            self.seen[path] = n + 1
        entry = {"path": path, "range": h.headers.get("Range"), "status": 0, "sent": 0, "cut": False}
        with self.lock:
            self.log.append(entry)
        # the vendors' paths (CV_DOWNLOAD_FROM): /<their path>, a file by its last part's name, options "-"
        if len(parts) >= 2 and parts[-1] in self.files and (len(parts) > 2 or parts[0] not in self.files):
            name = parts[-1]
            options = parts[0] if len(parts) == 2 else self.options_for.get(name, "-")
        else:
            options, name = "-", parts[-1] if parts else ""
        opts = [] if options == "-" else options.split(",")
        first = n == 0

        def answer(status, body=b"", headers=()):
            entry["status"] = status
            h.send_response(status)
            for k, v in headers:
                h.send_header(k, v)
            h.send_header("Content-Length", str(len(body)))
            h.end_headers()
            h.wfile.write(body)
            entry["sent"] = len(body)

        for o in opts:
            m = re.fullmatch(r"status(\d+)(once)?", o)
            if m and (first or not m.group(2)):
                return answer(int(m.group(1)), b"made-up error page\n", [("Content-Type", "text/plain")])
        if "redirect" in opts:
            rest = ",".join(o for o in opts if o != "redirect") or "-"
            return answer(302, b"", [("Location", f"/{rest}/{name}")])
        data = self.files.get(name)
        if data is None:
            return answer(404, b"no such file\n")
        size = len(data)
        cut_at, reset = None, False
        for o in opts:
            m = re.fullmatch(r"(cut|reset)(once)?(\d+)", o)
            if m and (first or not m.group(2)):
                cut_at = size * int(m.group(3)) // 100
                reset = m.group(1) == "reset"
        start = 0
        rng = h.headers.get("Range")
        m = re.fullmatch(r"bytes=(\d+)-", rng or "")
        if m and "norange" not in opts:
            start = int(m.group(1))
            if start >= size:
                entry["status"] = 416
                h.send_response(416)
                h.send_header("Content-Range", f"bytes */{size}")
                h.send_header("Content-Length", "0")
                h.end_headers()
                return
            entry["status"] = 206
            h.send_response(206)
            h.send_header("Content-Range", f"bytes {start}-{size - 1}/{size}")
        else:
            entry["status"] = 200
            h.send_response(200)
            if "norange" not in opts:
                h.send_header("Accept-Ranges", "bytes")
        h.send_header("Content-Type", "application/octet-stream")
        h.send_header("Content-Length", str(size - start))
        h.end_headers()
        pos = start
        try:
            while pos < size:
                end = min(size, pos + 65536)
                if cut_at is not None and pos >= cut_at:
                    break
                if cut_at is not None:
                    end = min(end, max(cut_at, pos))
                h.wfile.write(data[pos:end])
                entry["sent"] += end - pos
                pos = end
                if ("stall" in opts and pos - start >= 65536) or ("stallonce" in opts and first and pos >= size * 8 // 10):
                    h.wfile.flush()
                    while not self.stop.is_set():
                        if self.stop.wait(0.2):
                            break
                        try:  # the client gone: its socket readable (closed)
                            h.connection.setblocking(False)
                            if h.connection.recv(1, socket.MSG_PEEK) == b"":
                                break
                        except BlockingIOError:
                            pass
                        except OSError:
                            break
                        finally:
                            h.connection.setblocking(True)
                    entry["cut"] = True
                    break
            if pos < size and not entry["cut"]:
                entry["cut"] = True
            h.wfile.flush()
        except OSError:
            entry["cut"] = True
        if entry["cut"]:
            # the connection closed short of the length said, or reset
            try:
                if reset:
                    h.wfile.flush()
                    h.connection.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
                    h.connection.close()
                else:
                    h.connection.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            h.close_connection = True
