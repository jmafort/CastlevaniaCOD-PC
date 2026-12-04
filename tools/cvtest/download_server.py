"""A small HTTP server for the launcher's download tests (download_test.py, update_fail_test.py), Python's standard
library alone, bound to 127.0.0.1 (two ports: the second stands for another host, reached as localhost): it serves
made-up files and misbehaves as a path asks, so the launcher's downloads (launcher.cpp's Download on Windows,
FetchUrl's curl and wget on Linux) meet a cut connection, a status, a redirect, a server without Range, a file that
changes between two requests and a trickle.

A request's path is /<options>/<name>: <name> one of the files given (by its name), <options> comma-separated, "-" for
none:
  cut<P>        the connection closed once P percent of the file is sent, every time (a resumed request too: it gets
                nothing more past that point)
  cutonce<P>    the same, on the first request for this path only
  reset<P>, resetonce<P>  the same, the connection reset (an RST, as a router or a proxy that drops it) rather than
                closed
  norange       Range ignored: the whole file with a 200
  noifrange     If-Range ignored: the range asked of whatever the file is now (a server that does not take it)
  status<N>     answers N (with a short body) every time; status<N>once on the first request only
  redirect      a 302 to the same path without it on the same host (once followed, the file)
  redirecthost  a 302 to the same path without it on the second port, by the name localhost: another host, as
                GitHub's release files are sent on to its asset host
  stall         64 KiB sent, then nothing more until the client goes (a stalled connection); stallonce on the first
                request only, at 80% of the file (the client's timeout, then its retry)
  trickleonce   the first request: 80% of the file, then 4 bytes every half second until the client goes (a trickle
                that no receive timeout ends)
  change        from the second request on, the file is another one of the same size (Server.changed: its ETag and
                date change too); changesize the same with one of another size
  wrongrange    the first Range request answered 206 from another byte than asked (1000 before it)
  htmlcontinue  every Range request answered 200 with a small HTML page (a captive portal, a proxy's notice)
  noetag, nodate, nolength  the answers without their ETag, their Last-Modified, or their Content-Length (the body then
                ends with the connection), one at a time or together
  etagvanish    a 206 without the ETag the first answer had
  rangestar     a 206 whose Content-Range gives no whole size ("bytes <first>-<last>/*")
  slow<K>       sent at K KiB a second
  redirecthttp  a 302 to the same path without it on the plain (http) server: from the https server, an insecure hop
  rangejunk     a 206 whose Content-Range has the right numbers and other text after them ("... JUNK38")
  redirectquery a 302 whose Location is a query alone ("?v=2": the same file), unless the request has that query
  redirectfrag  the first request: a 302 whose Location is a fragment alone ("#part": the same address)
  redirectloop  a 302 to the very same address, every time (a loop a client must end)
  early103      an interim answer (103 Early Hints) before the file's own
The root, /, with any query: a 302 to the relative "-/made-up.bin" (an address without a path, a query after its host:
the reference taken against it is /-/made-up.bin).
Every answer of a file has its ETag and Last-Modified (unless left out); If-Range that does not match them is answered
with the whole (new) file, as HTTP says. The vendors' own paths (the launcher's CV_DOWNLOAD_FROM: /<their path>/<name>)
take the options set for that name (options_for), none by default. /repos/<owner>/<repo>/releases answers
releases_json (the update tests' GitHub), or as releases_mode says: "redirecthttp" (a 302 to the plain server's same
path), "hang" (nothing, until the client goes: a server that never answers). Each request is logged (path, port,
Host, Range, If-Range, what it answered and sent).
With tls=(cert, key) a third server speaks https on 127.0.0.1 (tls_base), with that certificate, for the tests of
an https download (Linux: curl and wget told to trust it by CURL_CA_BUNDLE and a WGETRC, nothing of the PC's).
"""
import hashlib
import re
import socket
import ssl
import struct
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HTML = b"<html><body><h1>Sign in to the network</h1><p>A made-up captive portal's page.</p></body></html>\n"


class Server:
    def __init__(self, files, tls=None):
        self.files = dict(files)  # name -> bytes
        self.changed = {}  # name -> the other bytes "change" serves (made from the file when not given)
        self.options_for = {}  # name -> options, for the vendors' paths
        self.releases_json = b"[]"
        self.releases_mode = ""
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

        self.servers = []
        for _ in range(2):
            httpd = Quiet(("127.0.0.1", 0), Handler)
            httpd.daemon_threads = True
            threading.Thread(target=httpd.serve_forever, daemon=True).start()
            self.servers.append(httpd)
        self.port = self.servers[0].server_address[1]
        self.other_port = self.servers[1].server_address[1]
        self.base = f"http://127.0.0.1:{self.port}"
        self.other_base = f"http://localhost:{self.other_port}"
        self.tls_port, self.tls_base = None, None
        if tls:
            httpd = Quiet(("127.0.0.1", 0), Handler)
            httpd.daemon_threads = True
            ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            ctx.load_cert_chain(*tls)
            httpd.socket = ctx.wrap_socket(httpd.socket, server_side=True)
            threading.Thread(target=httpd.serve_forever, daemon=True).start()
            self.servers.append(httpd)
            self.tls_port = httpd.server_address[1]
            self.tls_base = f"https://127.0.0.1:{self.tls_port}"

    def url(self, options, name):
        return f"{self.base}/{options or '-'}/{name}"

    def close(self):
        self.stop.set()
        for httpd in self.servers:
            httpd.shutdown()
            httpd.server_close()

    def requests(self, name=None):
        with self.lock:
            return [r for r in self.log if name is None or r["path"].endswith("/" + name)]

    def clear(self):
        with self.lock:
            self.log.clear()
            self.seen.clear()

    def version(self, name, later):
        """the file's bytes as served now: the first, or (change, a later request) the other"""
        data = self.files[name]
        if not later:
            return data
        if name not in self.changed:
            other = bytes(b ^ 0x5A for b in data[:4096]) + data[4096:]
            self.changed[name] = other
        return self.changed[name]

    def handle(self, h):
        path = h.path.split("?")[0]
        parts = path.strip("/").split("/")
        port = h.connection.getsockname()[1]
        with self.lock:
            n = self.seen.get(path, 0)
            self.seen[path] = n + 1
        entry = {"path": path, "port": port, "host": h.headers.get("Host"), "range": h.headers.get("Range"),
                 "ifrange": h.headers.get("If-Range"), "status": 0, "sent": 0, "cut": False}
        with self.lock:
            self.log.append(entry)

        def answer(status, body=b"", headers=()):
            entry["status"] = status
            h.send_response(status)
            for k, v in headers:
                h.send_header(k, v)
            h.send_header("Content-Length", str(len(body)))
            h.end_headers()
            h.wfile.write(body)
            entry["sent"] = len(body)

        if re.fullmatch(r"/repos/[^/]+/[^/]+/releases", path):
            if self.releases_mode == "redirecthttp" and port != self.port:
                return answer(302, b"", [("Location", f"{self.base}{h.path}")])
            if self.releases_mode == "hang":
                # nothing at all until the client goes (a server that never answers)
                entry["status"] = -1
                while not self.stop.wait(0.2):
                    try:
                        h.connection.setblocking(False)
                        if h.connection.recv(1, socket.MSG_PEEK) == b"":
                            break
                    except BlockingIOError:
                        pass
                    except (OSError, ValueError):
                        break
                    finally:
                        try:
                            h.connection.setblocking(True)
                        except OSError:
                            pass
                h.close_connection = True
                return
            return answer(200, self.releases_json, [("Content-Type", "application/json")])
        # the vendors' paths (CV_DOWNLOAD_FROM): /<their path>, a file by its last part's name, options "-"
        if len(parts) >= 2 and parts[-1] in self.files and (len(parts) > 2 or parts[0] not in self.files):
            name = parts[-1]
            options = parts[0] if len(parts) == 2 else self.options_for.get(name, "-")
        else:
            options, name = "-", parts[-1] if parts else ""
        opts = [] if options == "-" else options.split(",")
        first = n == 0

        for o in opts:
            m = re.fullmatch(r"status(\d+)(once)?", o)
            if m and (first or not m.group(2)):
                return answer(int(m.group(1)), b"made-up error page\n", [("Content-Type", "text/plain")])
        query = h.path[len(path):]
        if path == "/":
            return answer(302, b"", [("Location", "-/made-up.bin")])
        if "redirectloop" in opts:
            return answer(302, b"", [("Location", path + query)])
        if "redirectquery" in opts and "v=2" not in query:
            return answer(302, b"", [("Location", "?v=2")])
        if "redirectfrag" in opts and first:
            return answer(302, b"", [("Location", "#part")])
        for o, to in (("redirect", None), ("redirecthost", self.other_base), ("redirecthttp", self.base)):
            if o in opts:
                rest = ",".join(x for x in opts if x != o) or "-"
                query = h.path[len(path):]  # kept, as a signed address's
                return answer(302, b"", [("Location", f"{to or ''}/{rest}/{name}{query}")])
        if name not in self.files:
            return answer(404, b"no such file\n")
        rng = h.headers.get("Range")
        m = re.fullmatch(r"bytes=(\d+)-", rng or "")
        if m and "htmlcontinue" in opts:
            return answer(200, HTML, [("Content-Type", "text/html")])
        later = ("change" in opts or "changesize" in opts) and not first
        data = self.version(name, later)
        if later and "changesize" in opts:
            data = data + b"\x00" * 4096
        size = len(data)
        etag = '"' + hashlib.sha256(data).hexdigest()[:16] + '"'
        modified = "Mon, 30 Nov 2026 12:00:00 GMT" if not later else "Mon, 30 Nov 2026 18:00:00 GMT"
        cut_at, reset = None, False
        for o in opts:
            m2 = re.fullmatch(r"(cut|reset)(once)?(\d+)", o)
            if m2 and (first or not m2.group(2)):
                cut_at = size * int(m2.group(3)) // 100
                reset = m2.group(1) == "reset"
        start = 0
        if_range = h.headers.get("If-Range")
        fresh = if_range is None or "noifrange" in opts or if_range in (etag, modified)
        if "early103" in opts:
            h.wfile.write(b"HTTP/1.1 103 Early Hints\r\nLink: </made-up.css>; rel=preload\r\n\r\n")
        if m and "norange" not in opts and fresh:
            start = int(m.group(1))
            if start >= size:
                entry["status"] = 416
                h.send_response(416)
                h.send_header("Content-Range", f"bytes */{size}")
                h.send_header("Content-Length", "0")
                h.end_headers()
                return
            if "wrongrange" in opts and not any(r["range"] for r in self.requests()[:-1] if r["path"] == path):
                start = max(0, start - 1000)
            entry["status"] = 206
            h.send_response(206)
            h.send_header("Content-Range", f"bytes {start}-{size - 1}/{'*' if 'rangestar' in opts else size}"
                                           f"{' JUNK38' if 'rangejunk' in opts else ''}")
        else:
            entry["status"] = 200
            h.send_response(200)
            if "norange" not in opts:
                h.send_header("Accept-Ranges", "bytes")
        h.send_header("Content-Type", "application/octet-stream")
        if "noetag" not in opts and not ("etagvanish" in opts and entry["status"] == 206):
            h.send_header("ETag", etag)
        if "nodate" not in opts:
            h.send_header("Last-Modified", modified)
        if "nolength" in opts:
            h.send_header("Connection", "close")  # the body ends with the connection
            h.close_connection = True
        else:
            h.send_header("Content-Length", str(size - start))
        h.end_headers()
        pos = start
        rate = next((int(o[4:]) << 10 for o in opts if re.fullmatch(r"slow\d+", o)), 0)
        began = time.time()

        def hold(step=None):
            """nothing more (or, step, a few bytes every half second) until the client goes"""
            h.wfile.flush()
            nonlocal pos
            while not self.stop.is_set():
                if self.stop.wait(0.5 if step else 0.2):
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
                if step and pos < size:
                    try:
                        h.wfile.write(data[pos:pos + step])
                        h.wfile.flush()
                    except OSError:
                        break
                    entry["sent"] += min(step, size - pos)
                    pos += step
            entry["cut"] = True

        try:
            while pos < size:
                end = min(size, pos + 65536)
                if rate:
                    end = min(end, pos + 8192)
                    ahead = (pos - start) / rate - (time.time() - began)
                    if ahead > 0 and self.stop.wait(ahead):
                        break
                if cut_at is not None and pos >= cut_at:
                    break
                if cut_at is not None:
                    end = min(end, max(cut_at, pos))
                if "trickleonce" in opts and first:
                    end = min(end, max(size * 8 // 10, pos))
                h.wfile.write(data[pos:end])
                entry["sent"] += end - pos
                pos = end
                if ("stall" in opts and pos - start >= 65536) or ("stallonce" in opts and first and pos >= size * 8 // 10):
                    hold()
                    break
                if "trickleonce" in opts and first and pos >= size * 8 // 10:
                    hold(step=4)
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
