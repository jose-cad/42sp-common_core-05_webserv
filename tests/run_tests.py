#!/usr/bin/python3
"""Integration tests for webserv.

Usage (from the repository root):
    python3 tests/run_tests.py                 # all cases
    python3 tests/run_tests.py T03 T04         # only the given cases
    python3 tests/run_tests.py --skip-slow     # skip the slow cases
"""
import contextlib
import glob
import os
import re
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time
from urllib.parse import quote, unquote

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CONF = "tests/test.conf"
PORTS = (8180, 8181)
DEFAULT_PORT = 8180
DEFAULT_HOST = "test.local"
RECV_TIMEOUT = 10
UPLOAD_DIR = os.path.join(ROOT, "tests", "www", "upload")
LOCKED_DIR = os.path.join(ROOT, "tests", "www", "locked")
CGI_MARK = "tests/cgi/"

# Functions allowed by the subject.
ALLOWED = set("""
execve pipe strerror gai_strerror errno dup dup2 fork socketpair htons htonl
ntohs ntohl select poll epoll_create epoll_ctl epoll_wait kqueue kevent socket
accept listen send recv chdir bind connect getaddrinfo freeaddrinfo setsockopt
getsockname getprotobyname fcntl close read write waitpid kill signal access
stat open opendir readdir closedir
""".split())

# C/C++ standard library functions (<cstring>, <cstdio>, <cstdlib>, <ctime>,
# <cctype>), accepted as "C++ versions" of C functions.
STDLIB = set("""
memchr memcmp memcpy memmove memset strcpy strncpy strlen strcmp strncmp
strchr strrchr strstr strcat strncat remove exit time rand srand atoi atol
strtol strtoul strtod isdigit isalpha isalnum isspace isprint toupper tolower
""".split())

# Prefixes emitted by the C++ runtime and the ABI, not by our code.
NM_IGNORED = ("std::", "operator", "__cxa", "__gxx", "_Unwind", "__stack",
              "_ITM", "__gmon", "__libc_start", "__dso", "__errno", "typeinfo", "vtable", "VTT")

OWN_INSTANCES = ("T39", "T40", "T41", "T43", "T44", "T45", "T46")  # cases that start servers
MAIN = None  # the main server process (tests/test.conf), set by main()


class Skip(Exception):
    """Raised by a case that cannot run in this environment."""


class Response(object):
    def __init__(self, raw):
        self.raw = raw
        head, _, self.body = raw.partition(b"\r\n\r\n")
        lines = head.decode("latin-1").split("\r\n")
        parts = lines[0].split(" ", 2) if lines and lines[0] else []
        self.status = int(parts[1]) if len(parts) > 1 and parts[1].isdigit() else 0
        self.headers = {}
        self.header_list = []
        for line in lines[1:]:
            name, sep, value = line.partition(":")
            if sep:
                self.headers[name.strip().lower()] = value.strip()
                self.header_list.append((name.strip().lower(), value.strip()))

    def text(self):
        return self.body.decode("latin-1")

    def header_all(self, name):
        return [v for n, v in self.header_list if n == name.lower()]


def response_complete(buf):
    """True when the headers and Content-Length bytes of the body have arrived."""
    head, sep, body = buf.partition(b"\r\n\r\n")
    if not sep:
        return False
    match = re.search(rb"(?im)^content-length:\s*(\d+)", head)
    return bool(match) and len(body) >= int(match.group(1))


def request(raw, port=DEFAULT_PORT, timeout=RECV_TIMEOUT):
    """Sends raw bytes and reads the whole response (until it is complete or the server closes)."""
    sock = socket.create_connection(("127.0.0.1", port), timeout=timeout)
    try:
        sock.sendall(raw)
        chunks = []
        while True:
            data = sock.recv(65536)
            if not data:
                break
            chunks.append(data)
            if response_complete(b"".join(chunks)):
                break
    finally:
        sock.close()
    return Response(b"".join(chunks))


def talk(raw, port=DEFAULT_PORT, wait=5.0, until_headers=False):
    """Sends raw bytes (may be empty) and reads until EOF, reset, deadline or,
    with until_headers, the end of the response headers.
    Returns (data, state) with state in "eof", "reset", "timeout", "headers"."""
    sock = socket.create_connection(("127.0.0.1", port), timeout=wait)
    data = b""
    state = "timeout"
    end = time.time() + wait
    try:
        try:
            if raw:
                sock.sendall(raw)
        except (BrokenPipeError, ConnectionResetError):
            pass
        while True:
            left = end - time.time()
            if left <= 0:
                break
            sock.settimeout(left)
            try:
                chunk = sock.recv(65536)
            except socket.timeout:
                break
            except ConnectionResetError:
                state = "reset"
                break
            if not chunk:
                state = "eof"
                break
            data += chunk
            if until_headers and b"\r\n\r\n" in data:
                state = "headers"
                break
    finally:
        sock.close()
    return data, state


def build(method, target, headers=None, body=b"", host=DEFAULT_HOST, close=True):
    """Builds a raw HTTP/1.1 request. host=None omits the Host header."""
    lines = ["%s %s HTTP/1.1" % (method, target)]
    if host is not None:
        lines.append("Host: %s" % host)
    if close:
        lines.append("Connection: close")
    for name, value in (headers or {}).items():
        lines.append("%s: %s" % (name, value))
    if body and not any(n.lower() == "content-length" for n in (headers or {})) \
            and not any(n.lower() == "transfer-encoding" for n in (headers or {})):
        lines.append("Content-Length: %d" % len(body))
    return ("\r\n".join(lines) + "\r\n\r\n").encode("latin-1") + body


def get(target, host=DEFAULT_HOST, port=DEFAULT_PORT):
    raw = "GET %s HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n" % (target, host)
    return request(raw.encode(), port)


def send(method, target, headers=None, body=b"", host=DEFAULT_HOST, port=DEFAULT_PORT,
         timeout=RECV_TIMEOUT):
    return request(build(method, target, headers, body, host), port, timeout)


def check(cond, expected, got):
    if not cond:
        raise AssertionError("expected: %s | got: %s" % (expected, got))


def env_of(res):
    """Parses the output of tests/cgi/env.py into a dict (cwd, env vars, BODY)."""
    result = {}
    for line in res.text().splitlines():
        name, sep, value = line.partition("=")
        if sep:
            result[name] = value
    return result


def alive():
    res = get("/")
    check(res.status == 200, "server still answers GET / with 200", res.status)


# ---------------------------------------------------------------- filesystem

def clean_upload():
    """Removes everything in tests/www/upload/ except .gitkeep."""
    if not os.path.isdir(UPLOAD_DIR):
        return
    for name in os.listdir(UPLOAD_DIR):
        if name == ".gitkeep":
            continue
        path = os.path.join(UPLOAD_DIR, name)
        if os.path.isdir(path) and not os.path.islink(path):
            shutil.rmtree(path, ignore_errors=True)
        else:
            os.remove(path)


def remove_locked():
    """Removes tests/www/locked/ even if the cases left it without permissions."""
    if not os.path.isdir(LOCKED_DIR):
        return
    os.chmod(LOCKED_DIR, 0o755)
    for name in os.listdir(LOCKED_DIR):
        path = os.path.join(LOCKED_DIR, name)
        os.chmod(path, 0o644)
        os.remove(path)
    os.rmdir(LOCKED_DIR)


@contextlib.contextmanager
def locked_fixture(file_mode, dir_mode):
    """Creates tests/www/locked/r.txt with the given modes; always restores and removes."""
    if hasattr(os, "geteuid") and os.geteuid() == 0:
        raise Skip("running as root: permission bits are not enforced")
    remove_locked()
    os.mkdir(LOCKED_DIR)
    path = os.path.join(LOCKED_DIR, "r.txt")
    try:
        with open(path, "w") as f:
            f.write("locked\n")
        os.chmod(path, file_mode)
        os.chmod(LOCKED_DIR, dir_mode)
        yield path
    finally:
        remove_locked()


@contextlib.contextmanager
def tempdir():
    path = tempfile.mkdtemp(prefix="wstest_")
    try:
        yield path
    finally:
        shutil.rmtree(path, ignore_errors=True)


def cgi_processes():
    """Returns {pid: cmdline} for processes running a script under tests/cgi/."""
    found = {}
    for entry in os.listdir("/proc"):
        if not entry.isdigit() or int(entry) == os.getpid():
            continue
        try:
            with open("/proc/%s/cmdline" % entry, "rb") as f:
                args = f.read().split(b"\0")
        except OSError:
            continue
        line = " ".join(a.decode("latin-1") for a in args if a)
        if any(CGI_MARK in a.decode("latin-1") for a in args):
            found[int(entry)] = line
    return found


def kill_pids(pids):
    for pid in pids:
        try:
            os.kill(pid, signal.SIGKILL)
        except OSError:
            pass


# ------------------------------------------------------- extra server instances

class Instance(object):
    """A webserv started from a config generated in a temp dir (outside the repo)."""

    def __init__(self, conf_text, name="t.conf"):
        self.dir = tempfile.mkdtemp(prefix="wstest_")
        self.conf = os.path.join(self.dir, name)
        with open(self.conf, "w") as f:
            f.write(conf_text)
        self.err = open(os.path.join(self.dir, "stderr"), "w+b")
        self.proc = None

    def __enter__(self):
        self.proc = subprocess.Popen(["./webserv", self.conf], cwd=ROOT,
                                     env=dict(os.environ, PWD=ROOT),
                                     stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                     stderr=self.err)
        return self

    def __exit__(self, *exc):
        if self.proc and self.proc.poll() is None:
            self.proc.kill()
        if self.proc:
            self.proc.wait()
        self.err.close()
        shutil.rmtree(self.dir, ignore_errors=True)

    def stderr(self):
        self.err.flush()
        self.err.seek(0)
        return self.err.read().decode("latin-1")

    def wait_ports(self, ports, deadline=5.0):
        return wait_ports(self.proc, ports, deadline)

    def wait_exit(self, within, watch_port=None):
        """Waits for the process to exit. Returns (exit code or None, port ever opened)."""
        end = time.time() + within
        opened = False
        while time.time() < end and self.proc.poll() is None:
            if watch_port and port_open(watch_port):
                opened = True
            time.sleep(0.05)
        return self.proc.poll(), opened


def port_open(port, host="127.0.0.1"):
    try:
        socket.create_connection((host, port), timeout=0.2).close()
        return True
    except OSError:
        return False


def simple_server(port, name, root, extra=""):
    return ("server {\n    listen %s;\n    server_name %s;\n    root %s;\n    index index.html;\n"
            "%s    location / {\n        allow_methods GET;\n    }\n}\n" % (port, name, root, extra))


# --------------------------------------------------------------------- uploads

def multipart(files, boundary=None):
    """files: list of (field name, filename, bytes). Returns (content type, body)."""
    boundary = boundary or "----WebServTest" + os.urandom(6).hex()
    body = b""
    for field, filename, data in files:
        body += ('--%s\r\nContent-Disposition: form-data; name="%s"; filename="%s"\r\n'
                 'Content-Type: application/octet-stream\r\n\r\n'
                 % (boundary, field, filename)).encode("latin-1") + data + b"\r\n"
    body += ("--%s--\r\n" % boundary).encode()
    return "multipart/form-data; boundary=%s" % boundary, body


def upload(files, port=DEFAULT_PORT, host=DEFAULT_HOST, target="/upload/"):
    ctype, body = multipart(files)
    return send("POST", target, {"Content-Type": ctype}, body, host, port)


def locate(res, original):
    """Finds the stored name of an uploaded file: the response (Location or body) first,
    then the original name in tests/www/upload/."""
    stem = os.path.splitext(original)[0]
    pattern = r"[A-Za-z0-9_.\-]*%s[A-Za-z0-9_.\-]*" % re.escape(stem)
    text = unquote(res.headers.get("location", "")) + "\n" + unquote(res.text())
    match = re.search(pattern, text)
    on_disk = os.listdir(UPLOAD_DIR)
    if match and match.group(0) in on_disk:
        return match.group(0)
    for name in on_disk:
        if stem in name:
            return name
    return original


def fetch_stored(name):
    return get("/upload/" + quote(name))


def unique_name(prefix, ext=".bin"):
    return "%s_%s%s" % (prefix, os.urandom(4).hex(), ext)


# ----------------------------------------------------------------------- cases

def t01():
    res = get("/")
    check(res.status == 200, "status 200", res.status)
    check("TEST_INDEX" in res.text(), "TEST_INDEX in body", res.text()[:80])


def t02():
    res = get("/nao_existe")
    check(res.status == 404, "status 404", res.status)
    check("TEST_404" in res.text(), "TEST_404 in body", res.text()[:80])


def t03():
    res = get("/cgi/env.py?nome=42SP&x=1")
    check(res.status == 200, "status 200", res.status)
    lines = res.text().splitlines()
    check("QUERY_STRING=nome=42SP&x=1" in lines, "QUERY_STRING=nome=42SP&x=1",
          [l for l in lines if l.startswith("QUERY_STRING")])
    check("REQUEST_METHOD=GET" in lines, "REQUEST_METHOD=GET",
          [l for l in lines if l.startswith("REQUEST_METHOD")])


def t04():
    res = get("/static/a.txt?x=1")
    check(res.status == 200, "status 200", res.status)


def t05():
    res = send("POST", "/cgi/env.py", {"Content-Type": "application/x-www-form-urlencoded"}, b"a=1")
    check(res.status == 200, "status 200", res.status)
    env = env_of(res)
    check(env.get("BODY") == "a=1", "BODY=a=1", env.get("BODY"))
    check(env.get("CONTENT_LENGTH") == "3", "CONTENT_LENGTH=3", env.get("CONTENT_LENGTH"))


def t06():
    raw = build("POST", "/cgi/env.py", {"Transfer-Encoding": "chunked",
                                         "Content-Type": "text/plain"},
                b"3\r\nabc\r\n0\r\n\r\n")
    res = request(raw)
    check(res.status == 200, "status 200", res.status)
    env = env_of(res)
    check(env.get("BODY") == "abc", "BODY=abc", env.get("BODY"))
    check(env.get("CONTENT_LENGTH") == "3", "CONTENT_LENGTH=3", env.get("CONTENT_LENGTH"))


def check_roundtrip(res, files):
    """files: list of (field, filename, data). Checks every stored file byte by byte."""
    check(200 <= res.status < 300, "2xx on upload", "%d %s" % (res.status, res.text()[:80]))
    names = []
    for _, filename, data in files:
        name = locate(res, filename)
        back = fetch_stored(name)
        check(back.status == 200, "GET /upload/%s -> 200" % name, back.status)
        check(back.body == data, "%d identical bytes for %s" % (len(data), filename),
              "%d bytes, equal=%s" % (len(back.body), back.body == data))
        names.append(name)
    return names


def t07():
    name = unique_name("t07")
    with tempdir() as tmp:
        src = os.path.join(tmp, name)
        with open(src, "wb") as f:
            f.write(os.urandom(100 * 1024))
        with open(src, "rb") as f:
            data = f.read()
    files = [("file", name, data)]
    stored = check_roundtrip(upload(files), files)[0]
    res = send("DELETE", "/upload/" + quote(stored))
    check(res.status == 200, "DELETE status 200", res.status)
    check(not os.path.exists(os.path.join(UPLOAD_DIR, stored)), "file removed", stored)


def t08():
    files = [("f1", unique_name("t08a"), os.urandom(1)),
             ("f2", unique_name("t08b"), b"")]
    for entry in files:
        check_roundtrip(upload([entry]), [entry])


def t09():
    files = [("f1", unique_name("t09a"), os.urandom(3000)),
             ("f2", unique_name("t09b"), os.urandom(70000))]
    names = check_roundtrip(upload(files), files)
    check(len(set(names)) == 2, "2 distinct stored files", names)


def t10():
    res = get("/cgi/relative.py")
    check(res.status == 200, "status 200", res.status)
    check("RELATIVE_OK" in res.text(), "RELATIVE_OK in body", res.text()[:80])
    res = get("/cgi/env.py")
    check(res.status == 200, "status 200", res.status)
    env = env_of(res)
    check(env.get("cwd", "").endswith("/tests/cgi"), "cwd ending in /tests/cgi", env.get("cwd"))
    check(env.get("SCRIPT_FILENAME", "").startswith("/"), "absolute SCRIPT_FILENAME",
          env.get("SCRIPT_FILENAME"))


def t11():
    out = subprocess.run(["grep", "-rn", "errno", "srcs", "includes"], cwd=ROOT,
                         stdout=subprocess.PIPE, universal_newlines=True).stdout
    check(out == "", "no occurrence of errno", out.strip())


def t12():
    if not os.path.isfile(os.path.join(ROOT, "webserv")):
        raise AssertionError("./webserv not found: run make first")
    out = subprocess.run(["nm", "-uC", "webserv"], cwd=ROOT, check=True,
                         stdout=subprocess.PIPE, universal_newlines=True).stdout
    names = set()
    for line in out.splitlines():
        fields = line.split()
        if len(fields) >= 2:
            names.add(fields[1].split("@")[0])
    bad = sorted(n for n in names
                 if not n.startswith(NM_IGNORED) and n not in ALLOWED and n not in STDLIB)
    check(not bad, "only allowed functions", bad)


def t13():
    start = time.time()
    data, state = talk(b"", wait=5.5)
    check(state in ("eof", "reset"), "connection closed within 5 s", "%s after %.1f s" %
          (state, time.time() - start))


def t14():
    start = time.time()
    data, state = talk(b"GET / HTTP/1.1\r\nHost: test.local\r\n", wait=5.5, until_headers=True)
    elapsed = time.time() - start
    if state in ("eof", "reset") and not data:
        return
    check(state in ("eof", "reset", "headers") and data.startswith(b"HTTP/1.1 408"),
          "408 or close within 5 s", "%s %r after %.1f s" % (state, data[:30], elapsed))


def t15():
    name = unique_name("t15")
    ctype, body = multipart([("file", name, os.urandom(4096))])
    head = build("POST", "/upload/", {"Content-Type": ctype,
                                      "Content-Length": str(len(body))}, b"")
    sock = socket.create_connection(("127.0.0.1", DEFAULT_PORT), timeout=RECV_TIMEOUT)
    start = time.time()
    try:
        sock.sendall(head)
        sent = 0
        while sent < len(body):
            sock.sendall(body[sent:sent + 512])
            sent += 512
            if sent < len(body):
                time.sleep(1)
        chunks = []
        while True:
            data = sock.recv(65536)
            if not data:
                break
            chunks.append(data)
            if response_complete(b"".join(chunks)):
                break
    finally:
        sock.close()
    res = Response(b"".join(chunks))
    check(time.time() - start >= 7, "slow upload lasting >= 7 s", "%.1f s" % (time.time() - start))
    check(res.status == 201, "status 201", res.status)


def t16():
    res = get("/bla/youpi.bla")
    check(res.status == 200, "status 200", res.status)
    check("BLA_FILE_CONTENT" in res.text(), "BLA_FILE_CONTENT in body", res.text()[:80])


def t17():
    res = send("POST", "/onlyget/x.bla", {"Content-Length": "0"})
    check(res.status == 405, "status 405", res.status)


def t18():
    res = get("/cgi/env.py?a=1&b=2")
    check(res.status == 200, "status 200", res.status)
    env = env_of(res)
    for name, value in (("SCRIPT_NAME", "/cgi/env.py"), ("SERVER_PORT", "8180"),
                        ("REMOTE_ADDR", "127.0.0.1"), ("SERVER_NAME", "test.local")):
        check(env.get(name) == value, "%s=%s" % (name, value), env.get(name))
    path_info = env.get("PATH_INFO", "")
    check(path_info != "" and "?" not in path_info and "a=1" not in path_info,
          "non-empty PATH_INFO without the query", path_info)
    check(env.get("REQUEST_URI") == "/cgi/env.py?a=1&b=2", "REQUEST_URI=/cgi/env.py?a=1&b=2",
          env.get("REQUEST_URI"))


def t19():
    res = get("/cgi/cookie.py")
    check(res.status == 200, "status 200", res.status)
    cookies = res.header_all("set-cookie")
    check(any(c.startswith("t=1") for c in cookies), "Set-Cookie: t=1", cookies)


def t20():
    head = build("POST", "/", {"Content-Length": "1000"}, b"", host="c.local")
    start = time.time()
    data, state = talk(head, port=8181, wait=3.0, until_headers=True)
    elapsed = time.time() - start
    res = Response(data)
    check(res.status == 413 and elapsed < 1.0, "413 in < 1 s", "%d in %.1f s" % (res.status, elapsed))


def t21():
    res = get("/static")
    check(res.status == 200, "status 200", res.status)
    text = res.text()
    for needle in ('href="/static/a.txt"', 'href="/static/sub/"', "Index of /static/"):
        check(needle in text, needle, text[:200])


def t22():
    with locked_fixture(0o000, 0o755):
        res = get("/locked/r.txt")
        check(res.status == 403, "status 403", res.status)


def t23():
    with locked_fixture(0o644, 0o555) as path:
        res = send("DELETE", "/locked/r.txt")
        check(res.status == 403, "status 403", res.status)
        check(os.path.exists(path), "file still exists", "removed")


def t24():
    path = os.path.join(UPLOAD_DIR, "vazio")
    os.mkdir(path)
    try:
        res = send("DELETE", "/upload/vazio")
        check(res.status == 403, "status 403", res.status)
        check(os.path.isdir(path), "directory still exists", "removed")
    finally:
        if os.path.isdir(path):
            os.rmdir(path)


def t25():
    res = send("DELETE", "/")
    check(res.status == 405, "status 405", res.status)
    check(res.headers.get("allow") == "GET", "Allow: GET", res.headers.get("allow"))


def t26():
    res = get("/r307")
    check(res.status == 307, "status 307", res.status)
    check(res.headers.get("location") == "/static/", "Location: /static/",
          res.headers.get("location"))


def t27():
    res = request(b"GET / HTTP/9.9\r\nHost: test.local\r\nConnection: close\r\n\r\n")
    check(res.status == 505, "status 505", res.status)


def t28():
    res = request(b"GET / HTTP/1.1\r\nConnection: close\r\n\r\n")
    check(res.status == 400, "status 400", res.status)


def t29():
    res = send("POST", "/upload/novo.txt", {"Content-Type": "text/plain"}, b"abc")
    check(res.status == 201, "status 201", res.status)
    check("location" in res.headers, "Location header", sorted(res.headers))
    path = os.path.join(UPLOAD_DIR, "novo.txt")
    check(os.path.isfile(path), "tests/www/upload/novo.txt exists", os.listdir(UPLOAD_DIR))
    with open(path, "rb") as f:
        check(f.read() == b"abc", "content abc", "different")


def t30():
    expected = (("a.txt", "text/plain"), ("a.js", "application/javascript"),
                ("a.css", "text/css"), ("a.png", "image/png"), ("a.svg", "image/svg+xml"),
                ("a.ico", "image/x-icon"), ("noext", "application/octet-stream"))
    for name, ctype in expected:
        res = get("/static/" + name)
        check(res.status == 200, "%s -> 200" % name, res.status)
        got = res.headers.get("content-type", "")
        check(got.startswith(ctype), "%s -> %s" % (name, ctype), got)


def t31():
    res = send("POST", "/small/", {"Content-Type": "text/plain"}, b"x" * 200)
    check(res.status == 413, "status 413", res.status)
    check("TEST_413" in res.text(), "TEST_413 in body", res.text()[:80])


def t32():
    res = get("/static/arquivo%20com%20espaco.txt")
    check(res.status == 200, "status 200", res.status)
    check("SPACE_OK" in res.text(), "SPACE_OK in body", res.text()[:80])


def t33():
    for target in ("/%2e%2e/%2e%2e/etc/passwd", "/../../etc/passwd",
                   "/static/..%2f..%2f..%2fetc/passwd"):
        res = get(target)
        leaked = res.status == 200 and "root:" in res.text()
        check(not leaked, "no /etc/passwd for %s" % target, res.status)


def padded_headers(total=20 * 1024):
    pad = "".join("X-Pad-%d: %s\r\n" % (i, "a" * 1000) for i in range(total // 1000))
    return "GET / HTTP/1.1\r\nHost: test.local\r\n" + pad


def t34():
    data, state = talk(padded_headers().encode(), wait=5.0)
    res = Response(data)
    check(res.status == 431, "status 431", res.status)
    check(state in ("eof", "reset"), "connection closed", state)


def t35():
    outside = [os.path.join(ROOT, "tests", "evil.txt"), os.path.join(ROOT, "evil.txt"),
               os.path.join(ROOT, "tests", "www", "evil.txt")]
    existed = [os.path.exists(p) for p in outside]
    try:
        files = [("file", "../../evil.txt", b"EVIL")]
        res = upload(files)
        check(res.status in (200, 201, 400), "2xx (base name) or 400", res.status)
        stray = [p for p, e in zip(outside, existed) if not e and os.path.exists(p)]
        check(not stray, "nothing written outside tests/www/upload/", stray)
        if res.status != 400:
            check(os.path.isfile(os.path.join(UPLOAD_DIR, "evil.txt")),
                  "saved as tests/www/upload/evil.txt", os.listdir(UPLOAD_DIR))
    finally:
        for path, e in zip(outside, existed):
            if not e and os.path.exists(path):
                os.remove(path)


def t36():
    sock = socket.create_connection(("127.0.0.1", DEFAULT_PORT), timeout=RECV_TIMEOUT)
    try:
        sock.sendall(build("POST", "/cgi/closeout.py", {"Content-Length": "0"}))
        time.sleep(1)
        start = time.time()
        res = get("/")
        elapsed = time.time() - start
        check(res.status == 200 and elapsed < 1.0, "GET / answered in < 1 s",
              "%d in %.1f s" % (res.status, elapsed))
    finally:
        sock.close()


def t37():
    res = get("/cgi/fds.py")
    check(res.status == 200, "status 200", res.status)
    extra = []
    for match in re.finditer(r"fd=(\d+) target=(.*)", res.text()):
        fd, target = int(match.group(1)), match.group(2).strip()
        if fd > 2:
            extra.append((fd, target))
    own = [e for e in extra if e[1] == "<gone>" or re.match(r"^/proc/\d+/fd$", e[1])]
    leaked = [e for e in extra if e not in own]
    check(not leaked and len(own) <= 1, "only fds 0, 1, 2 (plus the listdir fd)", extra)


def tmp_cgi_files():
    return set(glob.glob("/tmp/webserv_cgi_*"))


def t38():
    before = tmp_cgi_files()
    get("/cgi/error.py")
    time.sleep(0.5)
    left = sorted(tmp_cgi_files() - before)
    check(not left, "no new /tmp/webserv_cgi_*", left)


def loop_pids():
    return set(p for p, line in cgi_processes().items() if line.endswith("loop.py"))


def t39():
    before = loop_pids()
    conf = ("server {\n    listen 8195;\n    server_name test.local;\n    root tests/www;\n"
            "    location /cgi/ {\n        allow_methods GET;\n        root tests/cgi;\n"
            "        cgi_ext .py;\n        cgi_path /usr/bin/python3;\n    }\n}\n")
    with Instance(conf) as inst:
        check(inst.wait_ports((8195,)), "instance listening on 8195", inst.stderr()[:200])
        sock = socket.create_connection(("127.0.0.1", 8195), timeout=RECV_TIMEOUT)
        try:
            sock.sendall(build("GET", "/cgi/loop.py"))
            end = time.time() + 3
            while time.time() < end and not (loop_pids() - before):
                time.sleep(0.1)
            time.sleep(1)
            started = loop_pids() - before
            check(started, "loop.py started by the server", "no process")
            inst.proc.send_signal(signal.SIGINT)
            try:
                code = inst.proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                raise AssertionError("expected: server exits after SIGINT | got: still running")
            time.sleep(0.5)
            orphans = loop_pids() - before
            kill_pids(orphans)
            check(not orphans, "no orphan loop.py", sorted(orphans))
            check(code == 0, "exit code 0", code)
        finally:
            sock.close()
            kill_pids(loop_pids() - before)


def t40():
    conf = simple_server(8190, "a", "tests/www") + simple_server(8190, "a", "tests/www")
    with Instance(conf) as inst:
        code, opened = inst.wait_exit(2.0, watch_port=8190)
        check(code is not None, "process exits within 2 s", "still running")
        check(code != 0, "non-zero exit code", code)
        check(not opened and not port_open(8190), "port 8190 never opens", "opened")


def t41():
    with tempdir() as tmp:
        for name in ("a", "b"):
            os.mkdir(os.path.join(tmp, name))
            with open(os.path.join(tmp, name, "index.html"), "w") as f:
                f.write("SITE_%s\n" % name.upper())
        conf = (simple_server(8191, "a", os.path.join(tmp, "a")) +
                simple_server(8191, "b", os.path.join(tmp, "b")))
        with Instance(conf) as inst:
            check(inst.wait_ports((8191,)), "instance listening on 8191", inst.stderr()[:200])
            for host, marker in (("a", "SITE_A"), ("b", "SITE_B")):
                res = get("/", host=host, port=8191)
                check(res.status == 200 and marker in res.text(), "%s for Host: %s" % (marker, host),
                      "%d %s" % (res.status, res.text()[:40]))
            err = inst.stderr()
            check(not re.search(r"error|fail|invalid|duplicate", err, re.I),
                  "no error message on stderr", err[:200])


def t42():
    with Instance(open(os.path.join(ROOT, CONF)).read(), name="second.conf") as inst:
        # Same relative paths as tests/test.conf: the copy is only a different file.
        start = time.time()
        code, _ = inst.wait_exit(2.0)
        check(code is not None and code != 0, "error exit in < 2 s with ports in use",
              "code %s after %.1f s" % (code, time.time() - start))


def t43():
    for label, text in (("empty config", ""), ("config without server", "# nothing here\n")):
        with Instance(text) as inst:
            code, _ = inst.wait_exit(2.0)
            check(code is not None and code != 0, "%s: fatal error (non-zero exit)" % label,
                  "still running" if code is None else code)


def t44():
    conf = "# padding\n" * 4 + simple_server(8196, "a", "tests/www", extra="").replace(
        "    location / {\n", "    location / {\n        foo bar;\n")
    lines = conf.splitlines()
    number = [i + 1 for i, l in enumerate(lines) if "foo bar" in l][0]
    with Instance(conf) as inst:
        code, opened = inst.wait_exit(2.0, watch_port=8196)
        check(code is not None and code != 0, "fatal error (non-zero exit)",
              "still running" if code is None else code)
        check(not opened, "port 8196 never opens", "opened")
        err = inst.stderr()
        check(re.search(r"(?<!\d)%d(?!\d)" % number, err), "error citing line %d" % number, err[:200])


def t45():
    conf = simple_server("127.0.0.1:8192", "test.local", "tests/www")
    with Instance(conf) as inst:
        check(inst.wait_ports((8192,)), "instance listening on 127.0.0.1:8192", inst.stderr()[:200])
        res = get("/", port=8192)
        check(res.status == 200 and "TEST_INDEX" in res.text(), "200 + TEST_INDEX",
              "%d %s" % (res.status, res.text()[:40]))


def t46():
    conf = simple_server(8193, "test.local", "tests/www").replace(
        "    listen 8193;\n", "    listen 8193;\n    listen 8194;\n")
    with Instance(conf) as inst:
        check(inst.wait_ports((8193, 8194)), "instance listening on 8193 and 8194",
              inst.stderr()[:200])
        for port in (8193, 8194):
            res = get("/", port=port)
            check(res.status == 200, "200 on port %d" % port, res.status)


def t47():
    body = b"x=Transfer-Encoding: chunked\r\n"
    start = time.time()
    res = send("POST", "/small/", {"Content-Type": "text/plain"}, body, timeout=2)
    check(res.status != 0 and time.time() - start < 2, "response in < 2 s",
          "%d in %.1f s" % (res.status, time.time() - start))


def t48():
    for header in ("Content-Length:5", "CONTENT-LENGTH: 5"):
        raw = ("POST /cgi/env.py HTTP/1.1\r\nHost: test.local\r\nConnection: close\r\n"
               "%s\r\n\r\nhello" % header).encode()
        res = request(raw)
        check(res.status == 200, "status 200 for '%s'" % header, res.status)
        check(env_of(res).get("BODY") == "hello", "BODY=hello for '%s'" % header,
              env_of(res).get("BODY"))


def t49():
    res = get("/cgi/hello.sh?q=1")
    check(res.status == 200, "GET status 200", res.status)
    env = env_of(res)
    check(env.get("REQUEST_METHOD") == "GET" and env.get("QUERY_STRING") == "q=1",
          "REQUEST_METHOD=GET, QUERY_STRING=q=1", res.text()[:80])
    res = send("POST", "/cgi/hello.sh", {"Content-Type": "text/plain"}, b"k=v")
    check(res.status == 200, "POST status 200", res.status)
    env = env_of(res)
    check(env.get("REQUEST_METHOD") == "POST" and env.get("BODY") == "k=v",
          "REQUEST_METHOD=POST, BODY=k=v", res.text()[:80])


def fd_count(pid):
    return len(os.listdir("/proc/%d/fd" % pid))


def t50():
    total, threads_n = 10000, 50
    time.sleep(0.5)  # let the server close connections of the previous cases
    baseline = fd_count(MAIN.pid)
    results = []

    def worker():
        for _ in range(total // threads_n):
            try:
                results.append(get("/").status)
            except Exception as exc:
                results.append(repr(exc))

    threads = [threading.Thread(target=worker) for _ in range(threads_n)]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    bad = [r for r in results if r != 200]
    check(len(results) == total and not bad, "%d x 200" % total,
          "%d bad, e.g. %s" % (len(bad), bad[:3]))
    end = time.time() + 3
    while fd_count(MAIN.pid) != baseline and time.time() < end:
        time.sleep(0.1)
    check(fd_count(MAIN.pid) == baseline, "server fds back to %d" % baseline, fd_count(MAIN.pid))


def t51():
    for method in ("FOO", "PATCH"):
        res = send(method, "/")
        check(res.status == 405, "%s -> 405" % method, res.status)
    alive()


def t52():
    res = get("/cgi/error.py")
    check(res.status == 500, "status 500", res.status)
    alive()


def t53():
    before = loop_pids()
    start = time.time()
    res = send("GET", "/cgi/loop.py", timeout=35)
    elapsed = time.time() - start
    check(res.status == 504 and elapsed <= 32, "504 within 32 s", "%d in %.1f s" % (res.status, elapsed))
    alive()
    time.sleep(1)
    left = loop_pids() - before
    kill_pids(left)
    check(not left, "no loop.py left", sorted(left))


def t54():
    res = get("/r302")
    check(res.status == 302, "status 302", res.status)
    check(res.headers.get("location") == "/static/", "Location: /static/",
          res.headers.get("location"))


def t55():
    res = get("/", host="other.local")
    check(res.status == 200, "status 200", res.status)
    check("VHOST_B" in res.text(), "VHOST_B in body", res.text()[:80])


def t56():
    form = {"Content-Type": "application/x-www-form-urlencoded"}
    cookies = []
    for _ in range(2):
        res = send("POST", "/session_login", form, b"username=<script>x</script>")
        values = [c.split(";")[0] for c in res.header_all("set-cookie")]
        check(values, "Set-Cookie on login", res.status)
        cookies.append(values[0])
    check(cookies[0] != cookies[1], "different session ids", cookies)
    for cookie in cookies:
        res = send("GET", "/session_profile", {"Cookie": cookie})
        check("&lt;script&gt;" in res.text(), "&lt;script&gt; (escaped) in profile", res.text()[:200])
        check("<script>" not in res.text(), "no raw <script> in profile", res.text()[:200])


def t57():
    start = time.time()
    res = get("/cgi/env.py")
    elapsed = time.time() - start
    check(res.status == 200 and elapsed < 0.2, "complete response in < 200 ms",
          "%d in %.0f ms" % (res.status, elapsed * 1000))


def t58():
    res = send("POST", "/small/", {"Content-Type": "text/plain",
                                   "Content-Length": "99999999999999999999999"}, timeout=5)
    check(res.status in (400, 413), "status 400 or 413", res.status)
    alive()


def t59():
    body = b"x" * 101
    res = send("POST", "/small/", {"Content-Type": "application/x-www-form-urlencoded"}, body)
    check(res.status == 413, "status 413", res.status)
    length = res.headers.get("content-length")
    check(length is None or len(res.body) == int(length), "complete 413 response",
          "%d of %s body bytes" % (len(res.body), length))


def t60():
    res = request((padded_headers() + "\r\n").encode())
    check(res.status == 431, "status 431", res.status)


def t61():
    start = time.time()
    res = get("/cgi/stdin.py")
    elapsed = time.time() - start
    check(res.status == 200 and elapsed < 2, "200 in < 2 s",
          "%d in %.1f s" % (res.status, elapsed))
    check("STDIN=\n" in res.text(), "empty stdin", res.text()[:80])


# (id, function, needs the main server running, slow)
CASES = [
    ("T01", t01, True, False), ("T02", t02, True, False), ("T03", t03, True, False),
    ("T04", t04, True, False), ("T05", t05, True, False), ("T06", t06, True, False),
    ("T07", t07, True, False), ("T08", t08, True, False), ("T09", t09, True, False),
    ("T10", t10, True, False), ("T11", t11, False, False), ("T12", t12, False, False),
    ("T13", t13, True, False), ("T14", t14, True, False), ("T15", t15, True, True),
    ("T16", t16, True, False), ("T17", t17, True, False), ("T18", t18, True, False),
    ("T19", t19, True, False), ("T20", t20, True, False), ("T21", t21, True, False),
    ("T22", t22, True, False), ("T23", t23, True, False), ("T24", t24, True, False),
    ("T25", t25, True, False), ("T26", t26, True, False), ("T27", t27, True, False),
    ("T28", t28, True, False), ("T29", t29, True, False), ("T30", t30, True, False),
    ("T31", t31, True, False), ("T32", t32, True, False), ("T33", t33, True, False),
    ("T34", t34, True, False), ("T35", t35, True, False), ("T36", t36, True, False),
    ("T37", t37, True, False), ("T38", t38, True, False), ("T39", t39, False, False),
    ("T40", t40, False, False), ("T41", t41, False, False), ("T42", t42, True, False),
    ("T43", t43, False, False), ("T44", t44, False, False), ("T45", t45, False, False),
    ("T46", t46, False, False), ("T47", t47, True, False), ("T48", t48, True, False),
    ("T49", t49, True, False), ("T50", t50, True, False), ("T51", t51, True, False),
    ("T52", t52, True, False), ("T53", t53, True, True), ("T54", t54, True, False),
    ("T55", t55, True, False), ("T56", t56, True, False), ("T57", t57, True, False),
    ("T58", t58, True, False), ("T59", t59, True, False), ("T60", t60, True, False),
    ("T61", t61, True, False),
]


def wait_ports(proc, ports=PORTS, deadline=5.0):
    end = time.time() + deadline
    pending = list(ports)
    while pending and time.time() < end:
        if proc.poll() is not None:
            return False
        try:
            socket.create_connection(("127.0.0.1", pending[0]), timeout=0.2).close()
            pending.pop(0)
        except OSError:
            time.sleep(0.1)
    return not pending


def start_server():
    if not os.path.isfile(os.path.join(ROOT, "webserv")):
        sys.exit("./webserv not found: run make first")
    env = dict(os.environ, PWD=ROOT)
    err = tempfile.TemporaryFile()
    proc = subprocess.Popen(["./webserv", CONF], cwd=ROOT, env=env,
                            stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=err)
    proc.err_file = err
    if not wait_ports(proc):
        proc.kill()
        sys.exit("webserv did not open ports %s" % (PORTS,))
    return proc


def stop_server(proc):
    if proc.poll() is not None:
        return "server exited during the tests with code %d" % proc.returncode
    proc.send_signal(signal.SIGINT)
    try:
        code = proc.wait(timeout=5)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait()
        return "server did not exit after SIGINT"
    if code != 0:
        return "server exited with code %d" % code
    return None


def final_checks(tmp_before, cgi_before, started_server):
    """Leftovers created during the run: /tmp/webserv_* files and orphan CGI processes."""
    problems = []
    left = sorted(set(glob.glob("/tmp/webserv_*")) - tmp_before)
    if left and started_server:
        problems.append("new files left in /tmp: %s" % left)
    end = time.time() + 3
    orphans = {}
    while time.time() < end:
        orphans = dict((p, l) for p, l in cgi_processes().items() if p not in cgi_before)
        if not orphans:
            break
        time.sleep(0.2)
    if orphans:
        problems.append("orphan CGI processes: %s" % sorted(orphans.values()))
        kill_pids(orphans)
    return problems


def main():
    global MAIN
    os.chdir(ROOT)
    args = sys.argv[1:]
    skip_slow = "--skip-slow" in args
    wanted = set(a.upper() for a in args if not a.startswith("--"))
    known = set(c[0] for c in CASES)
    if wanted - known:
        sys.exit("unknown case(s): %s" % ", ".join(sorted(wanted - known)))
    cases = [c for c in CASES if (not wanted or c[0] in wanted) and not (skip_slow and c[3])]
    if any(c[0] != "T11" for c in cases) and not os.path.isfile(os.path.join(ROOT, "webserv")):
        sys.exit("./webserv not found: run make first")

    tmp_before = set(glob.glob("/tmp/webserv_*"))
    cgi_before = set(cgi_processes())
    clean_upload()
    remove_locked()
    failed = 0
    skipped = 0
    passed = 0
    try:
        MAIN = start_server() if any(c[2] for c in cases) else None
        for case_id, func, _, _ in cases:
            try:
                func()
                passed += 1
                print("PASS %s" % case_id)
            except Skip as exc:
                skipped += 1
                print("SKIP %s: %s" % (case_id, exc))
            except socket.timeout:
                failed += 1
                print("FAIL %s: timeout waiting for the server" % case_id)
            except Exception as exc:
                failed += 1
                print("FAIL %s: %s" % (case_id, exc or type(exc).__name__))
            sys.stdout.flush()
    finally:
        if MAIN:
            error = stop_server(MAIN)
            if error:
                failed += 1
                print("FAIL shutdown: %s" % error)
        clean_upload()
        remove_locked()
    started_server = any(c[2] or c[0] in OWN_INSTANCES for c in cases)
    for problem in final_checks(tmp_before, cgi_before, started_server):
        failed += 1
        print("FAIL cleanup: %s" % problem)
    print("%d/%d passed%s" % (passed, len(cases), ", %d skipped" % skipped if skipped else ""))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
