#!/usr/bin/env python3
"""Live GPS plot, reading the module through its USB-serial adapter.

    python3 plot_gps.py             live window + a new gps_log_<time>.csv
    python3 plot_gps.py --text 30   just print the status for 30 seconds
    python3 plot_gps.py --test      check the maths, no module needed

Only listens: it never sends anything to the module.
"""
import csv, fcntl, glob, math, os, select, sys, termios, time

HERE = os.path.dirname(os.path.abspath(__file__))
BAUD = 115200
SYSTEMS = {"GP": "GPS", "GA": "Galileo", "GB": "BeiDou", "GL": "GLONASS", "GQ": "QZSS"}


def satellite(talker, n):
    """GPS has numbers 1 to 32. NMEA lists 33 to 64 under GPS too, but those are
    SBAS correction satellites, whose real number is 87 higher."""
    if talker == "GP" and n.isdigit() and 33 <= int(n) <= 64:
        return f"SBAS {int(n) + 87}"
    return f"{SYSTEMS.get(talker, talker)} {n}"


# ---------- the messages (NMEA) ----------
def checked(line):
    """'$GNGGA,...*7B' -> list of fields, or None if the line is damaged.
    The checksum is the XOR of every character between $ and *."""
    if not line.startswith("$") or line[-3:-2] != "*":
        return None
    x = 0
    for c in line[1:-3]:
        x ^= ord(c)
    try:
        return line[1:-3].split(",") if x == int(line[-2:], 16) else None
    except ValueError:
        return None


def degrees(text, side):
    """NMEA writes 24 deg 51.6 min as 2451.6, so split off the minutes."""
    v = float(text)
    d = int(v // 100)
    return (d + (v - 100 * d) / 60) * (-1 if side in "SW" else 1)


class State:
    def __init__(self):
        self.fix = 0; self.used = 0; self.hdop = 99.99
        self.lat = self.lon = self.alt = self.speed = None
        self.utc = ""; self.sats = {}; self._new = {}; self.heard = 0.0; self.heading = None

    def feed(self, line):
        """Take one line. True when it completes a new position report (GGA)."""
        f = checked(line)
        if not f:
            return False
        self.heard = time.time()
        talker, kind = f[0][:2], f[0][2:]
        if kind == "GGA":
            self.utc, self.fix = f[1], int(f[6] or 0)
            self.used, self.hdop = int(f[7] or 0), float(f[8] or 99.99)
            if self.fix and f[2] and f[4]:
                self.lat, self.lon = degrees(f[2], f[3]), degrees(f[4], f[5])
                self.alt = float(f[9]) if f[9] else None
            else:
                self.fix = 0
            return True
        if kind == "RMC":
            self.speed = float(f[7]) * 0.514444 if f[2] == "A" and f[7] else None   # knots to m/s
        elif kind == "HDM":
            self.heading = float(f[1])      # our own compass, from the combined program
        elif kind == "GSV":
            # a list may be split over several messages; swap it in when complete
            body = f[4:]
            signal = body.pop() if len(body) % 4 == 1 else ""
            key = (talker, signal)
            if f[2] == "1":
                self._new[key] = {}
            if key in self._new:
                for i in range(0, len(body) - 3, 4):
                    if body[i] and body[i + 3]:
                        self._new[key][body[i]] = int(body[i + 3])
                if f[1] == f[2]:
                    self.sats[key] = self._new.pop(key)
        return False

    def strengths(self):
        """Strongest signal of each satellite: {'GPS 30': 23}"""
        best = {}
        for (talker, _), group in self.sats.items():
            for prn, db in group.items():
                name = satellite(talker, prn)
                best[name] = max(db, best.get(name, 0))
        return dict(sorted(best.items(), key=lambda kv: -kv[1]))

    def summary(self):
        if time.time() - self.heard > 3:
            return "NO DATA from the module: check the cable"
        s = self.strengths()
        seen = f"{len(s)} satellites heard, strongest {max(s.values(), default=0)} dB-Hz"
        if not self.fix:
            return f"NO FIX yet   ({seen})"
        return (f"FIX   lat {self.lat:.6f}  lon {self.lon:.6f}   {self.used} satellites used, "
                f"HDOP {self.hdop:.1f}   ({seen})")

    def readout(self):
        clock = f"{self.utc[:2]}:{self.utc[2:4]}:{self.utc[4:6]} UTC" if self.utc else "--"
        alt = f"{self.alt:.1f} m" if self.fix and self.alt is not None else "--"
        speed = f"{self.speed:.2f} m/s" if self.fix and self.speed is not None else "--"
        heading = f"     heading {self.heading:.0f} deg" if self.heading is not None else ""
        return f"GPS clock {clock}     altitude {alt}     speed {speed}{heading}"


# ---------- the map ----------
def to_metres(lat, lon, lat0, lon0):
    """Metres east and north of (lat0, lon0), treating the ground as flat.
    Arc = radius x angle. M and N are the WGS84 radii north-south and east-west."""
    a, e2 = 6378137.0, 0.00669437999014
    p = math.radians(lat0)
    w = 1 - e2 * math.sin(p) ** 2
    M, N = a * (1 - e2) / w ** 1.5, a / math.sqrt(w)
    return N * math.cos(p) * math.radians(lon - lon0), M * math.radians(lat - lat0)


# ---------- the cable ----------
class Port:
    def __init__(self):
        found = glob.glob("/dev/cu.usbserial*") + glob.glob("/dev/cu.SLAB*")
        if not found:
            raise OSError("GPS adapter not found: is its USB cable in?")
        self.fd = os.open(found[0], os.O_RDONLY | os.O_NOCTTY | os.O_NONBLOCK)
        try:
            fcntl.ioctl(self.fd, termios.TIOCEXCL)      # one reader at a time
            a = termios.tcgetattr(self.fd)
            a[0] = a[1] = a[3] = 0
            a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
            a[4] = a[5] = BAUD
            termios.tcsetattr(self.fd, termios.TCSANOW, a)
            termios.tcflush(self.fd, termios.TCIFLUSH)
        except (OSError, termios.error) as e:
            os.close(self.fd)
            raise OSError(str(e))
        self.rest = b""

    def lines(self, wait=0):
        while select.select([self.fd], [], [], wait)[0]:
            part = os.read(self.fd, 4096)
            if not part:
                raise OSError("adapter unplugged")
            self.rest += part
            wait = 0
        *done, self.rest = self.rest.split(b"\n")
        return [x.decode("ascii", "replace").strip() for x in done]

    def close(self):
        os.close(self.fd)


def text_mode(seconds):
    port, s, end = Port(), State(), time.time() + seconds
    try:
        while time.time() < end:
            for line in port.lines(0.5):
                if s.feed(line):
                    print(s.utc, s.summary(), flush=True)
        if not s.heard:
            print("No valid messages arrived.")
    finally:
        port.close()


def plot_mode():
    import matplotlib.pyplot as plt
    from matplotlib.animation import FuncAnimation
    port, s = [Port()], State()
    name = os.path.join(HERE, time.strftime("gps_log_%Y%m%d_%H%M%S.csv"))
    log = open(name, "w", newline="")
    out = csv.writer(log)
    out.writerow(["utc", "fix", "lat", "lon", "alt_m", "speed_m_s", "used", "hdop", "east_m", "north_m"])
    fixes, retry = [], [0.0]
    fig, (track, bars) = plt.subplots(1, 2, figsize=(12, 6), layout="constrained")

    def draw():
        track.clear(); bars.clear()
        track.set(xlabel="east (m)", ylabel="north (m)", title="Position, relative to the average")
        track.grid(alpha=0.3)
        if fixes:
            lat0 = sum(p[0] for p in fixes) / len(fixes)
            lon0 = sum(p[1] for p in fixes) / len(fixes)
            xy = [to_metres(a, b, lat0, lon0) for a, b in fixes]
            track.plot(*zip(*xy), ".-", color="tab:blue", lw=0.6, ms=4)
            track.plot(*xy[-1], "o", color="tab:red", ms=9)
            r = 1.15 * max(5, *(abs(v) for p in xy for v in p))
            track.set(xlim=(-r, r), ylim=(-r, r))
        else:
            track.text(0.5, 0.5, "waiting for a fix", ha="center", transform=track.transAxes)
        track.set_aspect("equal")
        st = list(s.strengths().items())[:16]
        bars.barh([k for k, _ in st], [v for _, v in st], color="tab:green")
        bars.invert_yaxis()
        bars.axvline(30, color="0.5", ls="--")
        bars.set(xlim=(0, 55), xlabel="signal strength (dB-Hz); right of the dashes is comfortable",
                 title="Satellites heard")

    def update(_):
        try:
            if port[0] is None:
                if time.time() - retry[0] < 1:
                    return
                retry[0] = time.time()
                port[0] = Port()
            for line in port[0].lines():
                if s.feed(line):
                    if s.fix:
                        fixes.append((s.lat, s.lon))
                    e, n = to_metres(s.lat, s.lon, *fixes[0]) if s.fix else ("", "")
                    pos = (s.lat, s.lon, s.alt, s.speed) if s.fix else ("", "", "", "")
                    out.writerow([s.utc, s.fix, *pos, s.used, s.hdop, e, n])
                    log.flush()
                    draw()
        except OSError:
            if port[0]:
                port[0].close()
            port[0] = None
        fig.suptitle(s.summary() + "\n" + s.readout())

    draw()
    anim = FuncAnimation(fig, update, interval=200, cache_frame_data=False)  # noqa: F841
    plt.show()
    log.close()
    if port[0]:
        port[0].close()


def self_test():
    def msg(b):
        x = 0
        for c in b:
            x ^= ord(c)
        return f"${b}*{x:02X}"
    s = State()
    assert not s.feed("$GNGGA,074055.00,,,,,0,00,99.99,,,,,,*7A"), "damaged line accepted"
    assert s.feed("$GNGGA,074055.00,,,,,0,00,99.99,,,,,,*7B") and s.fix == 0
    s.feed("$GPGSV,1,1,01,30,,,22,1*66")
    assert s.strengths() == {"GPS 30": 22}
    s.feed(msg("GPGSV,2,1,05,01,40,083,46,02,17,308,41,12,07,344,39,14,22,228,45,1"))
    s.feed(msg("GPGSV,2,2,05,30,10,100,28,1"))
    assert len(s.strengths()) == 5 and s.strengths()["GPS 30"] == 28
    assert s.feed(msg("GNGGA,120000.00,1030.0000,N,02015.0000,E,1,08,1.1,10.0,M,,M,,"))
    assert (s.lat, s.lon, s.used) == (10.5, 20.25, 8)
    s.feed(msg("GNGGA,120000.00,1030.0000,S,02015.0000,W,1,08,1.1,10.0,M,,M,,"))
    assert (s.lat, s.lon) == (-10.5, -20.25)
    s.feed(msg("GNRMC,120000.00,A,1030.0,N,02015.0,E,10.0,,301226,,,A,V"))
    assert abs(s.speed - 5.14444) < 1e-6
    assert satellite("GP", "41") == "SBAS 128" and satellite("GP", "32") == "GPS 32"
    assert satellite("GB", "41") == "BeiDou 41"
    s.feed(msg("HCHDM,81.5,M"))
    assert s.heading == 81.5
    e, n = to_metres(1.0, 1.0, 0.0, 0.0)
    assert abs(e - 111319.5) < 1 and abs(n - 110574.3) < 1, (e, n)   # known WGS84 values
    print("all checks passed")


if __name__ == "__main__":
    try:
        if "--test" in sys.argv:
            self_test()
        elif "--text" in sys.argv:
            text_mode(float(sys.argv[sys.argv.index("--text") + 1]))
        else:
            plot_mode()
    except OSError as e:
        sys.exit(f"{e}\nIf it is plugged in, close any other GPS window first.")
    except KeyboardInterrupt:
        pass
