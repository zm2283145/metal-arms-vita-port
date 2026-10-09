#!/usr/bin/env python3
"""ma_put.py - PC side of tools/ps5/ma_put.c: copy files to the PS5.

  ma_put.py <ps5-ip> <local-file> <remote-path> [<local-file> <remote-path> ...] [--quit]

Send ma_put.elf to the console's ELF loader first (it listens on port 9045).
"""
import os, socket, sys, time

def main():
    args = sys.argv[1:]
    quit_after = "--quit" in args
    args = [a for a in args if a != "--quit"]
    host, pairs = args[0], args[1:]
    s = socket.create_connection((host, 9045), timeout=30)
    f = s.makefile("rb")
    for local, remote in zip(pairs[0::2], pairs[1::2]):
        size = os.path.getsize(local)
        t0 = time.time()
        s.sendall(b"PUT %d %s\n" % (size, remote.encode()))
        with open(local, "rb") as fp:
            while True:
                chunk = fp.read(1 << 20)
                if not chunk: break
                s.sendall(chunk)
        reply = f.readline().decode().strip()
        dt = max(time.time() - t0, 0.001)
        print(f"{local} -> {remote}: {reply} ({size / dt / 1e6:.1f} MB/s)", flush=True)
        if not reply.startswith("OK"): sys.exit(1)
    if quit_after:
        s.sendall(b"QUIT\n")
        print(f.readline().decode().strip())
    s.close()

if __name__ == "__main__":
    main()
