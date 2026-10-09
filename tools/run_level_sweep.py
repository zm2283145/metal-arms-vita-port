#!/usr/bin/env python3
"""run_level_sweep.py - load/play test for every level on the Win32 and x64 builds.

  --world (default) -world-only load of all 57 levels; --mission 25 s of each campaign mission;
  --level 25 s of each multiplayer map via -level; --coop N adds -coop N; trailing args pick levels.

Console-port branch. For each level, runs both builds (isolated save dir, no audio,
MA_PORT_ASSERTS=log, MA_PORT_VOCAB_CHECK=1) and writes build-logs/sweep/summary.txt:
  level  w32-result  x64-result  [notes: crash / assertions / x64-only vocab mismatches]
"""
import os, re, subprocess, sys
R = r"D:\Claude\Metal Arms\metal-arms-vita-port"
os.chdir(R)
LEVELS = """we01multi01 we02multi02 we03multi03 we04multi04 we05multi05 we06multi06 we07multi07 we08multi08
we09multi09 we10multi10 we11multi11 we12multi12 we13multi13 we14multi14 we15multi15 webccolis01 webccolis02
webccolis03 webccolis04 wecdsneak01 wecdsneak02 wecffacty01 wecrruins01 wecrruins02 wediinvas01 wedmmines01
wedmmines02 wedmmines03 wedttown_01 wemccity_01 wemccity_02 wemccity_03 wemccity_05 wermmorbot1 wermmorbot2
werrreactr1 werrreactr2 wesccorros1 weshhangr01 wesrrepair1 wessstatn01 wessstatn02 wewccomm_01 wewccomm_02
wewccomm_03 wewchold_01 wewhchase01 wewjjourn01 wewjjourn02 wewjjourn03 wewkrockt01 wewrresrch1 wewrresrch2
wewrresrch3 wewrresrch4 wewtrace_01 wewzzombi01""".split()
MODE = "world"
argv = sys.argv[1:]
if argv and argv[0] in ("--mission", "--world", "--level"):
    MODE = argv[0][2:]; argv = argv[1:]
if MODE == "mission":
    LEVELS = [l for l in LEVELS if not re.match(r"we\d\dmulti", l)]   # campaign worlds only
elif MODE == "level":
    LEVELS = [l for l in LEVELS if re.match(r"we\d\dmulti", l)]       # multiplayer maps (-level)
SECS = 25
EXTRA = []
if "--coop" in argv: i = argv.index("--coop"); EXTRA = ["-coop", argv[i + 1]]; del argv[i:i + 2]
TAG = MODE + ("-coop" if EXTRA else "")
if argv: LEVELS = argv
BUILDS = {"w32": r"build-base\Release\ma_port.exe", "x64": r"build-x64\Release\ma_port.exe"}
OUT = r"build-logs\sweep"; os.makedirs(OUT, exist_ok=True); os.makedirs(r"build-logs\saves-test", exist_ok=True)
env = dict(os.environ, MA_PORT_ASSERTS="log", MA_PORT_VOCAB_CHECK="1")

def run(build, level):
    log = rf"{OUT}\{build}-{TAG}-{level}.log"
    args = [os.path.join(R, BUILDS[build]), "-data", "gamedata/files", "-log", log, "-asset-log", rf"{OUT}\{build}-{level}-assets.txt",
            "-save-dir", r"build-logs\saves-test", "-no-audio", "-discord-app-id", "off", "-res", "640x480"] + {"world": ["-world-only", level], "mission": ["-mission", level], "level": ["-level", level]}[MODE] + EXTRA
    p = subprocess.Popen(args, env=env)
    try: code = p.wait(timeout=(90 if MODE == "world" else SECS))
    except subprocess.TimeoutExpired: p.kill(); p.wait(); code = "timeout" if MODE == "world" else "ran"
    txt = open(log, encoding="utf-8", errors="replace").read() if os.path.exists(log) else ""
    if MODE != "world": res = "RAN" if code == "ran" and "CRASH" not in txt else f"exit={code}"
    elif "World-only load completed" in txt: res = "OK"
    elif "World-only load failed" in txt: res = "FAIL"
    else: res = f"exit={code}"
    crash = "CRASH" in txt
    asserts = sorted(set(re.findall(r"FANG ASSERTION FAILURE \*\*\* File: .*?([\w.]+) Line: (\d+)", txt)))
    vocab = set(re.findall(r"VOCABCHECK: table '([^']+)' in '([^']+)': vocab walk ends at (\d+) bytes but the destination is (\d+)", txt))
    return res, crash, asserts, vocab

lines = []
for lv in LEVELS:
    r = {b: run(b, lv) for b in BUILDS}
    notes = []
    if r["x64"][1]: notes.append("x64 CRASH")
    xa = [a for a in r["x64"][2] if a not in r["w32"][2]]
    if xa: notes.append("x64-only asserts " + ", ".join(f"{f}:{n}" for f, n in xa))
    wv = {(t, f): (int(a), int(b)) for t, f, a, b in r["w32"][3]}
    xv = [(t, f, int(a), int(b)) for t, f, a, b in r["x64"][3] if (t, f) not in wv]
    if xv: notes.append("x64-only vocab " + "; ".join(f"{t}@{f} {a}/{b}" for t, f, a, b in sorted(xv)[:6]))
    line = f"{lv:14s} w32={r['w32'][0]:8s} x64={r['x64'][0]:8s} {' | '.join(notes)}"
    lines.append(line); print(line, flush=True)
    open(rf"{OUT}\summary-{TAG}.txt", "w").write("\n".join(lines) + "\n")
open(rf"{OUT}\summary-{TAG}.txt", "a").write("SWEEP DONE\n")
