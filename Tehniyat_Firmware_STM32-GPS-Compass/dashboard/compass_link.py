"""Reads the compass data out of the running board through the ST-LINK cable.
The board's program keeps running. Must match Telemetry_t in USV_Nav/Core/Src/main.c."""
import atexit, os, re, socket, struct, subprocess, tempfile, threading, time
from collections import deque

# The built program: next to this folder (as in the repository), else on the Desktop.
ELF = next((p for p in (os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build/Debug/USV_Compass.elf"),
                        os.path.expanduser("~/Desktop/USV_Nav/build/Debug/USV_Compass.elf")) if os.path.exists(p)), "")
ENV = dict(os.environ, PATH="/opt/homebrew/bin:" + os.environ.get("PATH", ""))
FIELDS = struct.Struct("<4I13f")
MAGIC = 0x55535643
MOD_FIELDS, MOD_MAGIC = struct.Struct("<8I3f"), 0x4D4F4433       # must match module_compass.h
CHIPS = {1: "HMC5883L", 2: "QMC5883L", 3: "IST8310", 4: "QMC5883P"}


def decode(words):
    """17 words -> (count, state, calibrated, [raw xyz, mag xyz, acc xyz, heading])"""
    f = FIELDS.unpack(struct.pack("<17I", *words))
    if f[0] != MAGIC:
        raise OSError("the compass program is not on the board")
    return f[1], f[2], f[3], [round(v, 3) for v in f[4:14]]


def decode_module(words):
    """11 words from the GPS module's compass -> (count, xyz in mG, chip name, problem)"""
    f = MOD_FIELDS.unpack(struct.pack("<11I", *words))
    _, count, chip, _, _, lines, scans, seen = f[:8]
    if f[0] != MOD_MAGIC:
        problem = "The program on the board does not read the GPS module's compass."
    elif chip in CHIPS:
        problem = ""
    elif not scans:
        problem = "Looking for the GPS module's compass."
    elif chip == 9:
        problem = f"Something answers at address {seen & 255:#04x}, but it is not a compass I know."
    else:
        problem = ["No answer: neither compass wire is connected, or the module has no power.",
                   "No answer: the wire on PA9 is connected, the one on PA10 is not.",
                   "No answer: the wire on PA10 is connected, the one on PA9 is not.",
                   "Both wires are connected, but no compass answers."][lines & 3]
    return count, [round(v, 1) for v in f[8:]], CHIPS.get(chip, ""), problem


class CompassLink(threading.Thread):
    def __init__(self):
        super().__init__(daemon=True)
        self.n, self.buf = 0, deque(maxlen=2400)        # about 2 minutes
        self.trouble, self.ocd, self.sock = "Connecting to the compass", None, None
        self.mod = dict(n=0, buf=deque(maxlen=2400), chip="", trouble="Connecting to the compass")
        atexit.register(self.close)

    def connect(self):
        nm = subprocess.run(["arm-none-eabi-nm", ELF], capture_output=True, text=True, env=ENV).stdout
        found = re.search(r"^(\w+) \w telemetry$", nm, re.M)
        if not found:
            raise OSError("the built program in USV_Nav was not found")
        self.addr = int(found.group(1), 16)
        found = re.search(r"^(\w+) \w module_compass$", nm, re.M)
        self.mod_addr = int(found.group(1), 16) if found else None
        with socket.socket() as s:                       # any free port
            s.bind(("127.0.0.1", 0)); port = s.getsockname()[1]
        log = tempfile.TemporaryFile("w+")               # a pipe would fill up and freeze OpenOCD
        self.ocd = subprocess.Popen(
            ["openocd", "-f", "interface/stlink.cfg", "-f", "target/stm32f3x.cfg", "-c",
             f"gdb_port disabled; telnet_port disabled; tcl_port {port}; init"],
            stdout=subprocess.DEVNULL, stderr=log, env=ENV)
        for _ in range(50):
            if self.ocd.poll() is not None:
                break
            try:
                self.sock = socket.create_connection(("127.0.0.1", port), 2)
                return
            except OSError:
                time.sleep(0.1)
        raise OSError("the board's ST-LINK cable is not answering")

    def words(self, addr, n):
        self.sock.sendall(f"read_memory {addr:#x} 32 {n}\x1a".encode())
        reply = b""
        while not reply.endswith(b"\x1a"):
            part = self.sock.recv(4096)
            if not part:
                raise OSError("the connection to the board was lost")
            reply += part
        try:
            w = [int(x, 16) for x in reply[:-1].split()]
        except ValueError:
            w = []
        if len(w) != n:
            raise OSError("the connection to the board was lost")
        return w

    def read_module(self):
        m, now = self.mod, time.time()
        if self.mod_addr is None:
            m["trouble"] = "The program on the board does not read the GPS module's compass."
            return
        count, xyz, m["chip"], problem = decode_module(self.words(self.mod_addr, 11))
        if not problem and count != self.mod_last:
            self.mod_last, self.mod_changed = count, now
            m["buf"].append([round(now, 2), *xyz]); m["n"] += 1
        elif not problem and now - self.mod_changed > 2:
            problem = "The GPS module's compass has stopped sending new readings."
        m["trouble"] = problem

    def run(self):
        last = None
        self.mod_last, self.mod_changed = None, time.time()
        while True:
            try:
                if not self.sock:
                    self.connect()
                count, state, cal, v = decode(self.words(self.addr, 17))
                self.read_module()
                self.trouble = ""
                if count != last:
                    last = count
                    self.buf.append([round(time.time(), 2), state, cal, *v])
                    self.n += 1
                    self.changed = time.time()
                elif time.time() - self.changed > 2:
                    self.trouble = "The compass has stopped sending new readings."
                time.sleep(0.05)
            except OSError as e:
                self.trouble = self.mod["trouble"] = f"No compass detail: {e}."
                self.mod_last = None
                self.close(); last = None
                time.sleep(2)

    def since(self, n):
        return dict(self.newer(self.buf, self.n, n), trouble=self.trouble)

    def module_since(self, n):
        m = self.mod
        return dict(self.newer(m["buf"], m["n"], n), trouble=m["trouble"], chip=m["chip"])

    @staticmethod
    def newer(buf, total, n):
        rows, new = list(buf), total - n
        return dict(n=total, rows=rows[-new:] if 0 < new <= len(rows) else ([] if new == 0 else rows))

    def close(self):
        if self.sock:
            self.sock.close(); self.sock = None
        if self.ocd:
            self.ocd.terminate()
            try:
                self.ocd.wait(2)
            except subprocess.TimeoutExpired:
                self.ocd.kill()
            self.ocd = None
