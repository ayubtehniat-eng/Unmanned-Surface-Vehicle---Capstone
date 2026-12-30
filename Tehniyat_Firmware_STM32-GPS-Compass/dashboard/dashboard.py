#!/usr/bin/env python3
"""Live GPS and compass dashboard as a web page, served only to this Mac.

    python3 dashboard.py            then open http://localhost:8765
    python3 dashboard.py --test     check the code, no module needed

Close the plot_gps.py window first: only one program can read the cable.
Needs no internet. Nothing leaves this computer.
"""
import csv, glob, json, os, signal, struct, sys, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs
from compass_link import CompassLink, decode, decode_module
from plot_gps import HERE, Port, State, checked, satellite

PORT = 8765
COLUMNS = ["utc", "fix", "lat", "lon", "alt_m", "speed_m_s", "used", "hdop", "heading"]
# each row sent to the page: [time, lat, lon, alt, speed, used, hdop, heading], lat empty = no fix


class Sky(State):
    """State, plus where each satellite is in the sky."""
    def __init__(self):
        super().__init__(); self.where = {}

    def feed(self, line):
        f = checked(line)
        if f and f[0][2:] == "GSV":
            for i in range(4, len(f) - 3, 4):
                if f[i] and f[i + 1] and f[i + 2]:
                    name = satellite(f[0][:2], f[i])
                    self.where[name] = (int(f[i + 1]), int(f[i + 2]), time.time())
        return super().feed(line)

    def satellites(self):
        heard, now = self.strengths(), time.time()
        names = set(heard) | {k for k, v in self.where.items() if now - v[2] < 10}
        return [dict(name=n, db=heard.get(n, 0), el=self.where.get(n, (None,))[0],
                     az=self.where.get(n, (None, None))[1]) for n in sorted(names)]


def num(x):
    try:
        return float(x)
    except (TypeError, ValueError):
        return None


def good_hdop(x):
    """The module writes 99.99 for 'unknown'."""
    v = num(x)
    return v if v is not None and v < 99 else None


def load(path):
    """Read a log. It stores only the time of day, so take the date from the file."""
    with open(path, newline="") as fh:
        raw = [r for r in csv.DictReader(fh) if len(r.get("utc") or "") >= 6 and r.get("hdop")]
    rows, day, late = [], 0, None
    for r in raw:
        u = r["utc"]
        t = int(u[:2]) * 3600 + int(u[2:4]) * 60 + float(u[4:])
        if late is not None and t < late - 43200:
            day += 86400                      # passed midnight UTC
        late = t
        rows.append([t + day, num(r["lat"]), num(r["lon"]), num(r["alt_m"]), num(r["speed_m_s"]),
                     int(num(r["used"]) or 0), good_hdop(r["hdop"]), num(r.get("heading"))])
    if rows:
        end = os.path.getmtime(path)
        shift = round((end - rows[-1][0]) / 86400) * 86400
        for r in rows:
            r[0] += shift
    return rows


def logs():
    return sorted((os.path.basename(p) for p in glob.glob(os.path.join(HERE, "gps_log_*.csv"))), reverse=True)


class Reader(threading.Thread):
    def __init__(self):
        super().__init__(daemon=True)
        self.s, self.rows, self.trouble = Sky(), [], ""
        self.run_id = str(time.time())
        start = time.time()                    # carry on from sessions that have only just stopped
        for name in logs():
            before = load(os.path.join(HERE, name))
            if before:
                if start - before[-1][0] > 900:
                    break
                self.rows, start = before + self.rows, before[0][0]
        self.name_ = time.strftime("gps_log_%Y%m%d_%H%M%S.csv")

    def run(self):
        port = None
        with open(os.path.join(HERE, self.name_), "w", newline="") as fh:
            out = csv.writer(fh); out.writerow(COLUMNS)
            while True:
                try:
                    if port is None:
                        port = Port()
                    self.trouble = ""
                    for line in port.lines(0.3):
                        try:
                            new = self.s.feed(line)
                        except (ValueError, IndexError):
                            continue
                        if new:
                            self.add(out); fh.flush()
                except OSError as e:
                    self.trouble = f"{e}. Close any other GPS window and check the cable."
                    if port:
                        port.close(); port = None
                    time.sleep(1)

    def add(self, out):
        s = self.s
        pos = (s.lat, s.lon, s.alt, s.speed) if s.fix else (None,) * 4
        hdop = s.hdop if s.hdop < 99 else None
        self.rows.append([time.time(), *pos, s.used, hdop, s.heading])
        out.writerow([s.utc, s.fix, *pos, s.used, s.hdop, s.heading])

    def since(self, run, n):
        if run != self.run_id or not 0 <= n <= len(self.rows):
            n = 0
        rows = self.rows[n:]
        silent = time.time() - self.s.heard > 3
        why = self.trouble or ("No messages from the module: check the cable." if silent else "")
        return dict(run=self.run_id, start=n, rows=rows, sats=[] if silent else self.s.satellites(), trouble=why)


class Page(BaseHTTPRequestHandler):
    def do_GET(self):
        # answer only this Mac's own address, so no other website can read the position
        if (self.headers.get("Host") or "") not in (f"localhost:{PORT}", f"127.0.0.1:{PORT}"):
            return self.reply(403, "text/plain", b"no")
        u = urlparse(self.path); q = {k: v[0] for k, v in parse_qs(u.query).items()}
        if u.path == "/":
            with open(os.path.join(HERE, "dashboard.html"), "rb") as fh:
                return self.reply(200, "text/html; charset=utf-8", fh.read())
        if u.path == "/live":
            n = q.get("n", "0")
            return self.data(self.server.reader.since(q.get("run", ""), int(n) if n.isdigit() else 0))
        if u.path == "/compass":
            n = q.get("n", "0")
            return self.data(self.server.compass.since(int(n) if n.isdigit() else 0))
        if u.path == "/module":
            n = q.get("n", "0")
            return self.data(self.server.compass.module_since(int(n) if n.isdigit() else 0))
        if u.path == "/logs":
            return self.data([x for x in logs() if x != self.server.reader.name_])
        if u.path == "/log" and q.get("name") in logs():
            return self.data(load(os.path.join(HERE, q["name"])))
        self.reply(404, "text/plain", b"not found")

    def data(self, x):
        self.reply(200, "application/json", json.dumps(x).encode())

    def reply(self, code, kind, body):
        self.send_response(code)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *a):
        pass


def self_test():
    import tempfile
    def msg(b):
        x = 0
        for c in b:
            x ^= ord(c)
        return f"${b}*{x:02X}"
    s = Sky()
    s.feed(msg("GPGSV,1,1,02,30,45,120,33,07,10,300,,1"))
    assert s.satellites() == [dict(name="GPS 07", db=0, el=10, az=300), dict(name="GPS 30", db=33, el=45, az=120)]
    with tempfile.NamedTemporaryFile("w", suffix=".csv", delete=False) as f:
        f.write("utc,fix,lat,lon,alt_m,speed_m_s,used,hdop\n235959.00,1,10.5,20.25,10,0.1,5,2\n000000.00,0,,,,,3,99.99\n")
    r = load(f.name); os.unlink(f.name)
    assert len(r) == 2 and r[1][0] - r[0][0] == 1 and r[1][1] is None and r[0][1] == 10.5 and r[1][6] is None, r
    w = struct.unpack("<17I", struct.pack("<4I13f", 0x55535643, 7, 1, 0, *range(13)))
    assert decode(w) == (7, 1, 0, [float(i) for i in range(10)])
    c = CompassLink(); c.buf.extend([1, 2, 3]); c.n = 5
    assert c.since(3)["rows"] == [2, 3] and c.since(5)["rows"] == [] and len(c.since(0)["rows"]) == 3 and len(c.since(99)["rows"]) == 3
    w = lambda chip, lines: struct.unpack("<11I", struct.pack("<8I3f", 0x4D4F4433, 9, chip, 30, 1, lines, 1, 0, 1, 2, 3))
    assert decode_module(w(1, 3)) == (9, [1, 2, 3], "HMC5883L", "")
    assert "PA10 is not" in decode_module(w(0, 1))[3] and "PA9 is not" in decode_module(w(0, 2))[3]
    print("all checks passed")


if __name__ == "__main__":
    if "--test" in sys.argv:
        self_test(); sys.exit()
    try:
        server = ThreadingHTTPServer(("127.0.0.1", PORT), Page)
    except OSError:
        sys.exit(f"The dashboard is already running: open http://localhost:{PORT}")
    server.daemon_threads = True
    signal.signal(signal.SIGTERM, lambda *_: sys.exit())      # so OpenOCD is closed too
    server.reader = Reader(); server.reader.start()
    server.compass = CompassLink(); server.compass.start()
    print(f"Dashboard: http://localhost:{PORT}   (Ctrl+C stops it)", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
