"""Take an Optick 1.4 capture from a running ProfiledDX11 game over Optick's TCP protocol, as the GUI does.

usage: python -I optick_capture.py <seconds> <out.opt> [mode] [port] [address]
  mode     capture mode bits, default 3 (instrumentation; sampling needs the game run as admin)
  port     the game's Optick port, default 31318; a second game on one PC binds 31319
  address  default 127.0.0.1; a remote game works over the LAN
Writes <out.opt> (zlib-compressed stream) and <out.opt>.raw, which OptickZones.cs reads.
The game serves one client: the newest connection replaces the GUI's.
"""
import socket, struct, sys, time, zlib

PORT = 31318
MARK = 0xB50FB50F
APP = 0xB50F
NAMES = {0: "FrameDescriptionBoard", 1: "EventFrame", 3: "NullFrame", 4: "ReportProgress",
         5: "Handshake", 7: "SynchronizationData", 9: "CallstackDescriptionBoard",
         10: "CallstackPack", 257: "SyscallPack", 258: "SummaryPack", 259: "FramesPack"}


def message(msg_type, payload=b""):
    body = struct.pack("<HH", APP, msg_type) + payload
    return struct.pack("<II", MARK, len(body)) + body


def start_payload(mode):
    # mode, categoryMask, samplingFrequency, frameLimit, timeLimitUs, spikeLimitUs, memoryLimitMb, password
    return struct.pack("<IIIIIIQ", mode, 0xFFFFFFFF, 1000, 0, 0, 0, 0) + struct.pack("<I", 0)


class Reader:
    def __init__(self, sock):
        self.sock, self.buf = sock, b""

    def need(self, n, deadline):
        while len(self.buf) < n:
            self.sock.settimeout(max(0.1, deadline - time.time()))
            chunk = self.sock.recv(1 << 20)
            if not chunk:
                raise ConnectionError("server closed the connection")
            self.buf += chunk

    def response(self, deadline):
        self.need(12, deadline)
        version, size, rtype, app = struct.unpack_from("<IIHH", self.buf)
        if app != APP:
            raise ValueError(f"bad application id {app:#x} (version {version})")
        self.need(12 + size, deadline)
        raw, data = self.buf[:12 + size], self.buf[12:12 + size]
        self.buf = self.buf[12 + size:]
        return rtype, data, raw


def read_str(d, o):
    n = struct.unpack_from("<I", d, o)[0]
    return d[o + 4:o + 4 + n].decode("utf-8", "replace"), o + 4 + n


def board_threads(d):
    o = 4 + 8 + 8 + 4 + 16           # boardNumber, frequency, origin, precision, timeSlice
    count = struct.unpack_from("<I", d, o)[0]
    o += 4
    threads = []
    for _ in range(count):
        tid, pid = struct.unpack_from("<QI", d, o)
        name, o = read_str(d, o + 12)
        o += 12                      # maxDepth, priority, mask
        threads.append((tid, name))
    return threads


def main():
    seconds, out = float(sys.argv[1]), sys.argv[2]
    mode = int(sys.argv[3]) if len(sys.argv) > 3 else 3
    port = int(sys.argv[4]) if len(sys.argv) > 4 else PORT
    addr = sys.argv[5] if len(sys.argv) > 5 else "127.0.0.1"
    sock = socket.create_connection((addr, port), timeout=10)
    rd = Reader(sock)
    sock.sendall(message(0, start_payload(mode)))
    t0 = time.time()
    rtype, data, _ = rd.response(t0 + 15)
    status = struct.unpack_from("<I", data)[0] if rtype == 5 else None
    print(f"start: first response {NAMES.get(rtype, rtype)}, capture status {status}")
    time.sleep(seconds)
    sock.sendall(message(1))
    t_stop = time.time()

    raw_all, counts, frames_per_thread, board, progress = [], {}, {}, None, []
    deadline = t_stop + 180
    while True:
        rtype, data, raw = rd.response(deadline)
        if rtype == 4:
            progress.append(read_str(data, 0)[0].rstrip("\0"))
            continue
        raw_all.append(raw)
        counts[rtype] = counts.get(rtype, 0) + 1
        if rtype == 0:
            board = board_threads(data)
        elif rtype == 1:
            thread_no = struct.unpack_from("<i", data, 4)[0]
            frames_per_thread[thread_no] = frames_per_thread.get(thread_no, 0) + 1
        elif rtype == 3:
            break
    sock.close()
    blob = b"".join(raw_all)
    with open(out, "wb") as f:
        f.write(zlib.compress(blob, 1))
    with open(out + ".raw", "wb") as f:
        f.write(blob)

    print(f"stop -> finish in {time.time() - t_stop:.1f} s, {len(blob) / 1e6:.1f} MB raw")
    print("responses:", ", ".join(f"{NAMES.get(k, k)}={v}" for k, v in sorted(counts.items())))
    print("last progress:", progress[-3:] if progress else "none")
    if board is None:
        print("FAIL: no FrameDescriptionBoard")
        return 1
    by_name = {}
    for i, (_tid, name) in enumerate(board):
        records, active, frames = by_name.get(name, (0, 0, 0))
        n = frames_per_thread.get(i, 0)
        by_name[name] = (records + 1, active + (n > 0), frames + n)
    print(f"threads: {len(board)} records")
    for name, (records, active, frames) in sorted(by_name.items(), key=lambda kv: -kv[1][2]):
        print(f"  {name:32} records {records:3}  with events {active:3}  event frames {frames}")
    tids = [tid for tid, _ in board]
    shared = sorted({t for t in tids if tids.count(t) > 1})
    if shared:
        print("thread ids with more than one record:", shared)
    return 0


if __name__ == "__main__":
    sys.exit(main())
