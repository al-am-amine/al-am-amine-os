"""Emit a sendevent script that types text on the AL-AM-AMINE keyboard the way
two thumbs do: alternating fingers, each pressed before the previous lifts.
usage: typer.py OUT.sh "text" [overlap]   ('\\n' = Enter, lowercase + space + '.' + ',')"""
import sys

E = "sendevent /dev/input/event2"
ROWS = ["qwertyuiop", "asdfghjkl", "zxcvbnm"]
TOP = 800 - 312 + 12


def pos(ch):
    if ch == " ":
        return 192, TOP + 3 * 72 + 36
    if ch == "\n":
        return 444, TOP + 3 * 72 + 36
    if ch == ",":
        return 96, TOP + 3 * 72 + 36
    if ch == ".":
        return 384, TOP + 3 * 72 + 36
    for r, row in enumerate(ROWS):
        i = row.find(ch)
        if i < 0:
            continue
        y = TOP + r * 72 + 36
        if r == 0:
            return i * 48 + 24, y
        if r == 1:
            return 24 + i * 48 + 24, y
        return 72 + i * 48 + 24, y
    raise SystemExit("no key for %r" % ch)


text = sys.argv[2].replace("\\n", "\n")
overlap = len(sys.argv) > 3 and sys.argv[3] == "overlap"
out, tid, prev = [], 100, None
for k, ch in enumerate(text):
    x, y = pos(ch)
    slot = k % 2 if overlap else 0
    tid += 1
    out.append(f"{E} 3 47 {slot};{E} 3 57 {tid};{E} 3 53 {x};{E} 3 54 {y};{E} 3 48 8;{E} 0 0 0")
    if overlap and prev is not None:  # the other thumb lifts after this one lands
        out.append(f"{E} 3 47 {prev};{E} 3 57 -1;{E} 0 0 0")
    if not overlap:
        out.append(f"sleep 0.03;{E} 3 57 -1;{E} 0 0 0")
    prev = slot
    out.append("sleep 0.05")
if overlap and prev is not None:
    out.append(f"{E} 3 47 {prev};{E} 3 57 -1;{E} 0 0 0;{E} 3 47 0")
open(sys.argv[1], "w", newline="\n").write("\n".join(out) + "\n")
