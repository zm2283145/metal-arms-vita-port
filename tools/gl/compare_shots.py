#!/usr/bin/env python3
"""compare_shots.py - compare two builds' screenshots (port/compat -shots output, shot_NNN.bmp).

  compare_shots.py <dir-a> <dir-b> <out.png> <n,n,...>

Prints the mean absolute difference per channel for each shot and writes a grid: a | b | difference x4.
Capture both runs with MA_PORT_FIXED_FPS=60 and the same -shot-every so shot N is the same moment.
Needs Pillow.
"""
import sys
from PIL import Image, ImageChops, ImageStat, ImageDraw

a_dir, b_dir, out = sys.argv[1], sys.argv[2], sys.argv[3]
rows = []
for i in [int(x) for x in sys.argv[4].split(",")]:
    a = Image.open(f"{a_dir}/shot_{i:03d}.bmp").convert("RGB")
    b = Image.open(f"{b_dir}/shot_{i:03d}.bmp").convert("RGB")
    d = ImageChops.difference(a, b)
    print(f"shot {i:03d}: mean abs diff per channel {[round(x, 2) for x in ImageStat.Stat(d).mean]}")
    row = Image.new("RGB", (a.width * 3, a.height))
    row.paste(a, (0, 0)); row.paste(b, (a.width, 0)); row.paste(d.point(lambda v: min(255, v * 4)), (a.width * 2, 0))
    ImageDraw.Draw(row).text((4, 4), f"#{i}  a | b | diff x4", fill=(255, 255, 0))
    rows.append(row)
grid = Image.new("RGB", (rows[0].width, sum(r.height for r in rows)))
y = 0
for r in rows:
    grid.paste(r, (0, y)); y += r.height
grid.save(out)
