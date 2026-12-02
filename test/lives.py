#!/usr/bin/env python3
"""lives.py PICTURE.png KIT -- the lives in reserve in a picture of the
console's screen (256 x 192, a snap of test/run.sh's model) during a game:
the little Q*berts down the left side, counted. 3 lives show 2 of them.
"title" for the blue screen the game shows between games (its title,
instructions and "push one player start"): no game is on.

KIT is the starter kit's folder, for its tools/png256.py, which reads the
picture.
"""
import os
import sys

sys.path.insert(0, os.path.join(sys.argv[2], "tools"))
import png256  # noqa: E402

# they sit at x 44-50 from y 60, 12 lines apart: the part of the screen
# left of the pyramid, below the player's box
X0, X1, Y0, Y1 = 40, 56, 50, 126

w, h, rows = png256.read(sys.argv[1])
blue = sum(1 for r in rows for p in r if p == (84, 85, 237))
if blue * 2 > w * h:                    # (two thirds of it is that blue)
    print("title")
    sys.exit()
lit = [any(rows[y][x] != (0, 0, 0) for x in range(X0, X1)) for y in range(Y0, Y1)]
print(sum(1 for i, on in enumerate(lit) if on and (i == 0 or not lit[i - 1])))
