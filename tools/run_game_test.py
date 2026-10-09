"""run_game.py EXE TAG SECS [extra args...] - run ma_port with an isolated save dir, kill after SECS."""
import subprocess, sys, os
R = r"D:\Claude\Metal Arms\metal-arms-vita-port"
os.chdir(R)
exe, tag, secs = sys.argv[1], sys.argv[2], int(sys.argv[3])
extra = sys.argv[4:]
os.makedirs(r"build-logs\runs\shots-" + tag, exist_ok=True)
os.makedirs(r"build-logs\saves-test", exist_ok=True)
args = [exe, "-data", "gamedata/files", "-log", rf"build-logs\runs\{tag}.log",
        "-asset-log", rf"build-logs\runs\{tag}-assets.txt", "-save-dir", r"build-logs\saves-test",
        "-no-audio", "-discord-app-id", "off", "-res", "1280x720", "-shots", rf"build-logs\runs\shots-{tag}"] + extra
env = dict(os.environ, MA_PORT_ASSERTS=os.environ.get('MA_PORT_ASSERTS', 'log'), MA_PORT_VOCAB_CHECK=os.environ.get('MA_PORT_VOCAB_CHECK', '1'))
p = subprocess.Popen(args, env=env)
try:
    code = p.wait(timeout=secs)
except subprocess.TimeoutExpired:
    p.kill(); p.wait(); code = f"killed-after-{secs}s"
with open(r"build-logs\runs\results.txt", "a") as f:
    f.write(f"{tag} exit={code}\n")
