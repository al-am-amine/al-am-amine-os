"""Emit a sendevent script that drags one finger through the given points (for UI tests).
usage: gesture.py OUT.sh x1,y1 x2,y2 ..."""
import sys
E = "sendevent /dev/input/event2"
pts = [tuple(map(int, p.split(","))) for p in sys.argv[2:]]
out = [f"{E} 3 47 0;{E} 3 57 77;{E} 3 53 {pts[0][0]};{E} 3 54 {pts[0][1]};{E} 3 48 10;{E} 0 0 0;sleep 0.03"]
for (ax, ay), (bx, by) in zip(pts, pts[1:]):
    for k in range(1, 9):
        x, y = ax + (bx - ax) * k // 8, ay + (by - ay) * k // 8
        out.append(f"{E} 3 53 {x};{E} 3 54 {y};{E} 0 0 0;sleep 0.02")
out.append(f"{E} 3 57 -1;{E} 0 0 0")
open(sys.argv[1], "w", newline="\n").write("\n".join(out) + "\n")
