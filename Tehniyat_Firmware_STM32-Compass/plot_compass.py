#!/usr/bin/env python3
"""Live compass plot over the ST-LINK USB cable (no serial module needed).

    python3 plot_compass.py             live window + compass_log.csv
    python3 plot_compass.py --text 5    just print readings for 5 seconds

How: OpenOCD reads the 'telemetry' struct from the chip's memory while the
program keeps running. Close this before flashing: they share the cable.
"""
import csv, os, re, shutil, socket, struct, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
os.environ["PATH"] = "/opt/homebrew/bin:" + os.environ["PATH"]
ELF = os.path.join(HERE, "build", "Debug", "USV_Compass.elf")
# Must match Telemetry_t in main.c
FIELDS = struct.Struct("<4I" + "3f3f3ff" + "3f")
NEEDED = {"X": 600, "Y": 600, "Z": 400}     # must match CAL_MIN_RANGE in compass.c
STATES = {0: "running", 1: "CALIBRATING: turn the board every way", 2: "SENSOR ERROR"}
COLUMNS = ["time_s", "heading", "raw_x", "raw_y", "raw_z", "mag_x", "mag_y", "mag_z",
           "acc_x", "acc_y", "acc_z", "state", "calibrated"]


class Board:
    def __init__(self):
        if not os.path.exists(ELF):
            sys.exit("Not built yet. Run ./flash.sh first.")
        if not shutil.which("openocd"):
            sys.exit("openocd not found.")
        nm = subprocess.run(["arm-none-eabi-nm", ELF], capture_output=True, text=True).stdout
        self.addr = int(re.search(r"^(\w+) \w telemetry$", nm, re.M).group(1), 16)
        self.connect()

    def connect(self):
        # OpenOCD prints every reply it sends. Those messages go to a file: in
        # a pipe that nobody empties they fill up, and OpenOCD then freezes.
        self.log = tempfile.TemporaryFile("w+")
        self.ocd = subprocess.Popen(
            ["openocd", "-f", "interface/stlink.cfg", "-f", "target/stm32f3x.cfg",
             "-c", "gdb_port disabled; telnet_port disabled; tcl_port 6666; init"],
            stdout=subprocess.DEVNULL, stderr=self.log)
        for _ in range(50):
            if self.ocd.poll() is not None:
                self.log.seek(0)
                why = [x for x in self.log.read().splitlines() if x.startswith("Error")]
                raise RuntimeError(why[0] if why else "cannot reach the board")
            try:
                self.sock = socket.create_connection(("127.0.0.1", 6666), 2)
                return
            except OSError:
                time.sleep(0.1)
        self.close()
        raise RuntimeError("OpenOCD did not start")

    def reconnect(self):
        self.close()
        self.connect()

    def read(self):
        words = FIELDS.size // 4
        self.sock.sendall(f"read_memory {self.addr:#x} 32 {words}\x1a".encode())
        reply = b""
        while not reply.endswith(b"\x1a"):
            part = self.sock.recv(4096)
            if not part:
                raise RuntimeError("lost the board")
            reply += part
        v = [int(x, 16) for x in reply[:-1].split()]
        if len(v) != words or v[0] != 0x55535643:
            raise RuntimeError("compass program not found on the board, run ./flash.sh")
        f = FIELDS.unpack(struct.pack(f"<{words}I", *v))
        return dict(count=f[1], state=f[2], calibrated=f[3], raw=f[4:7], mag=f[7:10],
                    acc=f[10:13], heading=f[13], offset=f[14:17])

    def close(self):
        if getattr(self, "sock", None):
            self.sock.close()
        self.ocd.terminate()
        try:
            self.ocd.wait(2)
        except subprocess.TimeoutExpired:
            self.ocd.kill()
            self.ocd.wait()


def row(t, d):
    return [round(t, 3), round(d["heading"], 1), *(round(x, 1) for x in d["raw"] + d["mag"]),
            *(round(x, 3) for x in d["acc"]), d["state"], d["calibrated"]]


def text_mode(board, seconds):
    t0 = time.time()
    while time.time() - t0 < seconds:
        d = board.read()
        print(f"#{d['count']:6d} {STATES.get(d['state'], '?'):10.38s} heading {d['heading']:6.1f}  "
              f"mag mG {d['mag'][0]:7.1f} {d['mag'][1]:7.1f} {d['mag'][2]:7.1f}  "
              f"acc g {d['acc'][0]:5.2f} {d['acc'][1]:5.2f} {d['acc'][2]:5.2f}  "
              f"calibrated={d['calibrated']}")
        time.sleep(0.25)


def plot_mode(board):
    import math
    from collections import deque
    import matplotlib.pyplot as plt
    from matplotlib.animation import FuncAnimation

    log = open(os.path.join(HERE, "compass_log.csv"), "w", newline="")
    out = csv.writer(log)
    out.writerow(COLUMNS)
    t0, hist, last, retry = time.time(), deque(maxlen=400), [None], [-9]

    fig = plt.figure(figsize=(13, 5), layout="constrained")
    dial = fig.add_subplot(1, 3, 1, projection="polar")
    dial.set_theta_zero_location("N"); dial.set_theta_direction(-1)
    dial.set_xticks([i * math.pi / 4 for i in range(8)], ["N", "NE", "E", "SE", "S", "SW", "W", "NW"])
    dial.set_yticks([]); dial.set_ylim(0, 1)
    needle, = dial.plot([0, 0], [0, 1], color="tab:red", lw=4)
    ring = fig.add_subplot(1, 3, 2)
    dots = {n: ring.plot([], [], ".", ms=4, color=c, label=n)[0]
            for n, c in (("before calibration", "0.7"), ("after calibration", "tab:blue"))}
    swept = [[], [], []]              # raw readings seen during this calibration
    ring.set(xlim=(-900, 900), ylim=(-900, 900), aspect="equal", xlabel="X (mG)", ylabel="Y (mG)",
             title="Turn the board flat:\na circle around 0,0 = good")
    ring.axhline(0, color="0.8"); ring.axvline(0, color="0.8"); ring.legend(loc="upper right", fontsize=8)
    axis = fig.add_subplot(1, 3, 3)
    lines = [axis.plot([], [], label=n)[0] for n in "XYZ"]
    axis.set(ylim=(-900, 900), xlabel="time (s)", ylabel="field (mG)", title="Magnetic field")
    axis.legend(loc="upper right")

    def update(_):
        t = time.time() - t0
        try:
            d = board.read()
        except (OSError, ValueError, RuntimeError) as e:
            fig.suptitle(f"NO DATA, reconnecting: {e}", color="red")
            if t - retry[0] > 1:
                retry[0] = t
                try:
                    board.reconnect()
                except (OSError, RuntimeError):
                    pass    # still unplugged: try again in a second
            return
        if d["count"] != last[0]:
            last[0] = d["count"]
            hist.append((t, d["raw"], d["mag"]))
            out.writerow(row(t, d)); log.flush()
        needle.set_data([math.radians(d["heading"])] * 2, [0, 1])
        dial.set_title(f"Heading of the LD3 side: {d['heading']:.0f}°")
        for name, k in (("before calibration", 1), ("after calibration", 2)):
            dots[name].set_data([h[k][0] for h in hist], [h[k][1] for h in hist])
        for i, line in enumerate(lines):
            line.set_data([h[0] for h in hist], [h[2][i] for h in hist])
        axis.set_xlim(max(0, t - 20), max(20, t))
        note = "" if d["calibrated"] else "   (using starting offsets: press the blue button to calibrate)"
        title = STATES.get(d["state"], "?") + note
        if d["state"] == 1:
            for s, v in zip(swept, d["raw"]):
                s.append(v)
            title = "CALIBRATING:   " + "   ".join(
                f"{n} {max(s) - min(s):.0f} of {NEEDED[n]}" for n, s in zip("XYZ", swept))
        else:
            for s in swept:
                s.clear()
        fig.suptitle(title, color="black")

    anim = FuncAnimation(fig, update, interval=50, cache_frame_data=False)  # noqa: F841
    plt.show()
    log.close()


if __name__ == "__main__":
    try:
        b = Board()
    except RuntimeError as e:
        sys.exit(f"{e}\nIs the board plugged in, and is every other compass plot closed?")
    try:
        if "--text" in sys.argv:
            text_mode(b, float(sys.argv[sys.argv.index("--text") + 1]))
        else:
            plot_mode(b)
    except KeyboardInterrupt:
        pass
    finally:
        b.close()
