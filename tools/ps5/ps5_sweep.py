#!/usr/bin/env python3
"""ps5_sweep.py - run the level sweep on a PS5 (console-port branch).

  ps5_sweep.py <ps5-ip> [--world | --mission | --level] [--coop N] [--secs S] [--env NAME=VALUE]... [--tag T] [level ...]

Needs ma_put.elf listening on the console (port 9045) and ma_port.elf + mettlearms_gc.mst already in
/data/metalarms. For each level it writes /data/metalarms/args.txt, sends tools/ps5/ma_run.elf to the
ELF loader (port 9021), captures the payload's output to build-logs/ps5/sweep/<mode>-<level>.txt and
adds a line to build-logs/ps5/sweep/summary-<mode>.txt:
  level  result  [crash] [assertions] [vs x64: assertions the Windows x64 sweep log does not have]
The modes and level lists are the ones tools/run_level_sweep.py uses for the Windows builds.
"""
import os, re, socket, sys, time

R = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
LEVELS = """we01multi01 we02multi02 we03multi03 we04multi04 we05multi05 we06multi06 we07multi07 we08multi08
we09multi09 we10multi10 we11multi11 we12multi12 we13multi13 we14multi14 we15multi15 webccolis01 webccolis02
webccolis03 webccolis04 wecdsneak01 wecdsneak02 wecffacty01 wecrruins01 wecrruins02 wediinvas01 wedmmines01
wedmmines02 wedmmines03 wedttown_01 wemccity_01 wemccity_02 wemccity_03 wemccity_05 wermmorbot1 wermmorbot2
werrreactr1 werrreactr2 wesccorros1 weshhangr01 wesrrepair1 wessstatn01 wessstatn02 wewccomm_01 wewccomm_02
wewccomm_03 wewchold_01 wewhchase01 wewjjourn01 wewjjourn02 wewjjourn03 wewkrockt01 wewrresrch1 wewrresrch2
wewrresrch3 wewrresrch4 wewtrace_01 wewzzombi01""".split()

argv = sys.argv[1:]
HOST = argv.pop(0)
MODE = "world"
if argv and argv[0] in ("--mission", "--world", "--level"):
    MODE = argv.pop(0)[2:]
EXTRA = []
if "--coop" in argv:
    i = argv.index("--coop"); EXTRA = ["-coop", argv[i + 1]]; del argv[i:i + 2]
TAGARG = None
if "--tag" in argv:
    i = argv.index("--tag"); TAGARG = argv[i + 1]; del argv[i:i + 2]
ENV = []
while "--env" in argv:
    i = argv.index("--env"); ENV.append(argv[i + 1]); del argv[i:i + 2]
SECS = 25
if "--secs" in argv:
    i = argv.index("--secs"); SECS = int(argv[i + 1]); del argv[i:i + 2]
if MODE == "mission":
    LEVELS = [l for l in LEVELS if not re.match(r"we\d\dmulti", l)]
elif MODE == "level":
    LEVELS = [l for l in LEVELS if re.match(r"we\d\dmulti", l)]
if argv:
    LEVELS = argv
TAG = TAGARG or ( MODE + ("-coop" if EXTRA else "") )
OUT = os.path.join(R, "build-logs", "ps5", "sweep")
os.makedirs(OUT, exist_ok=True)
RUN_ELF = open(os.path.join(R, "build-logs", "ps5", "ma_run.elf"), "rb").read()
ASSERT_RE = re.compile(r"FANG ASSERTION FAILURE \*\*\* File: .*?([\w.]+) Line: (\d+)")


def put(remote, data):
    s = socket.create_connection((HOST, 9045), timeout=30)
    s.sendall(b"PUT %d %s\n" % (len(data), remote.encode()) + data)
    reply = s.makefile("rb").readline().decode().strip()
    s.close()
    if not reply.startswith("OK"):
        raise RuntimeError("ma_put: " + reply)


def run_payload(limit):
    buf = b""
    s = socket.create_connection((HOST, 9021), timeout=10)
    s.sendall(RUN_ELF)
    s.shutdown(socket.SHUT_WR)
    s.settimeout(2)
    t0 = last = time.time()
    while time.time() - t0 < limit:
        try:
            b = s.recv(65536)
            if not b:
                break
            buf += b
            last = time.time()
        except socket.timeout:
            if buf and time.time() - last > 20:
                break
    s.close()
    return buf.decode("utf-8", "replace")


def main():
    summary = os.path.join(OUT, f"summary-{TAG}.txt")
    lines = []
    seen = {}
    for lv in LEVELS:
        args = ENV + ["MA_PORT_VOCAB_CHECK=1", "-no-audio", "-save-dir", "/data/metalarms/saves-test", "-res", "640x480"]
        args += {"world": ["-world-only", lv], "mission": ["-mission", lv], "level": ["-level", lv]}[MODE] + EXTRA
        if MODE != "world":
            args += ["-exit-after", str(SECS)]
        put("/data/metalarms/args.txt", (" ".join(args) + "\n").encode())
        t0 = time.time()
        txt = run_payload(150 if MODE == "world" else SECS + 90)
        dt = time.time() - t0
        seen[lv] = seen.get(lv, 0) + 1          # a level named more than once gets -2, -3, ... logs
        name = f"{TAG}-{lv}.txt" if seen[lv] == 1 else f"{TAG}-{lv}-{seen[lv]}.txt"
        open(os.path.join(OUT, name), "w", encoding="utf-8").write(txt)
        crash = "*** CRASH" in txt
        if MODE == "world":
            res = "OK" if "World-only load completed" in txt else "FAIL" if "World-only load failed" in txt else "NOEND"
        else:
            res = "RAN" if "-exit-after" in txt and "reached" in txt and not crash else "STOP"
        asserts = sorted(set(ASSERT_RE.findall(txt)))
        x64log = os.path.join(R, "build-logs", "sweep", f"x64-{TAG}-{lv}.log")
        extra = []
        if os.path.exists(x64log):
            xa = set(ASSERT_RE.findall(open(x64log, encoding="utf-8", errors="replace").read()))
            extra = [a for a in asserts if a not in xa]
        notes = []
        if crash: notes.append("CRASH")
        if asserts: notes.append("asserts " + ",".join(f"{f}:{n}" for f, n in asserts))
        if extra: notes.append("NOT-ON-X64 " + ",".join(f"{f}:{n}" for f, n in extra))
        line = f"{lv:14s} {res:6s} {dt:6.1f}s  " + "; ".join(notes)
        print(line, flush=True)
        lines.append(line)
        open(summary, "w").write("\n".join(lines) + "\n")
        time.sleep(3)
    print("SWEEP DONE", flush=True)


if __name__ == "__main__":
    main()
