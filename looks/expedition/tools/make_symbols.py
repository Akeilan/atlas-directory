#!/usr/bin/env python3
"""Expedition's symbols: drawn as if by hand in a field notebook, one svg per
shape in ../symbols/. Atlas draws each in 100 x 100, white on black, and inks
it in the file kind's colour. Run again after changing a drawing:

    python3 looks/expedition/tools/make_symbols.py

Original drawings; the unsteady hand is a small, fixed wobble (the same every
run), so the files only change when a drawing does."""
import math, os, sys

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "symbols")
W = 7.0          # pen width
WOBBLE = 1.6     # how far the hand wanders off the line


class Pen:
    def __init__(self, name):
        self.seed = sum(ord(c) * (i + 1) for i, c in enumerate(name)) % 997
        self.parts = []
        self.k = 0

    def _shake(self, pts, closed=False):
        """the points every ~4 units along the path, each nudged across it a little"""
        if closed:
            pts = pts + [pts[0]]
        out = []
        self.k += 1
        phase = self.seed * 0.37 + self.k * 2.3        # each stroke its own
        run = 0.0                                       # how far along the stroke
        for (x0, y0), (x1, y1) in zip(pts, pts[1:]):
            L = math.hypot(x1 - x0, y1 - y0)
            n = max(1, int(L / 3))
            nx, ny = (-(y1 - y0) / L, (x1 - x0) / L) if L else (0, 0)
            for i in range(n):
                t = i / n
                u = run + L * t
                # slow drift, the pen wandering off the line and back: no ripples
                d = WOBBLE * (math.sin(u * 0.07 + phase) * 0.7 + math.sin(u * 0.19 + phase * 1.3) * 0.3)
                out.append((x0 + (x1 - x0) * t + nx * d, y0 + (y1 - y0) * t + ny * d))
            run += L
        out.append(pts[-1])
        return out

    @staticmethod
    def _d(pts, closed):
        s = "M" + " L".join(f"{x:.1f},{y:.1f}" for x, y in pts)
        return s + (" Z" if closed else "")

    def line(self, *pts, closed=False):
        self.parts.append(f'<path d="{self._d(self._shake(list(pts), closed), closed)}" fill="none"/>')

    def fill(self, *pts):
        self.parts.append(f'<path d="{self._d(self._shake(list(pts), True), True)}" fill="#fff"/>')

    def arc(self, cx, cy, r, a0=0, a1=360, ry=None, closed=False):
        ry = r if ry is None else ry
        n = max(8, int(abs(a1 - a0) / 8))
        pts = [(cx + r * math.cos(math.radians(a0 + (a1 - a0) * i / n)),
                cy + ry * math.sin(math.radians(a0 + (a1 - a0) * i / n))) for i in range(n + 1)]
        if abs(a1 - a0) >= 360:
            pts = pts[:-1]
            closed = True
        self.line(*pts, closed=closed)

    def dot(self, x, y, r):
        self.parts.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="{r:.1f}" fill="#fff"/>')

    def svg(self):
        return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 100 100">'
                f'<g stroke="#fff" stroke-width="{W}" stroke-linecap="round" stroke-linejoin="round">'
                + "".join(self.parts) + "</g></svg>\n")


def file(p):                                   # a page with a turned-down corner
    p.line((22, 8), (62, 8), (80, 26), (80, 92), (22, 92), closed=True)
    p.line((62, 8), (62, 26), (80, 26))

def text(p):                                   # a letter, sealed
    p.line((8, 24), (92, 24), (92, 80), (8, 80), closed=True)
    p.line((8, 24), (50, 56), (92, 24))
    p.dot(50, 58, 7)

def code(p):                                   # a cipher: brackets and a stroke
    p.line((30, 22), (6, 50), (30, 78))
    p.line((70, 22), (94, 50), (70, 78))
    p.line((58, 14), (42, 86))

def shell(p):                                  # a typewriter, a sheet in it
    p.line((32, 10), (68, 10), (68, 46))
    p.line((32, 10), (32, 46))
    p.line((12, 46), (88, 46), (94, 84), (6, 84), closed=True)
    for x in (24, 38, 52, 66, 80):
        p.dot(x - (x - 50) * 0.04, 66, 3.5)

def data(p):                                   # braces round a pair of dots
    for k in (0, 1):
        m, x = (-1, 100) if k else (1, 0)
        p.line((x + m * 34, 10), (x + m * 20, 14), (x + m * 22, 40), (x + m * 8, 50),
               (x + m * 22, 60), (x + m * 20, 86), (x + m * 34, 90))
    p.dot(50, 34, 6); p.dot(50, 66, 6)

def table(p):                                  # a ledger page
    p.line((6, 12), (94, 12), (94, 88), (6, 88), closed=True)
    for y in (31, 50, 69):
        p.line((6, y), (94, y))
    p.line((34, 12), (34, 88))

def slides(p):                                 # a lantern-slide screen on its stand
    p.line((8, 8), (92, 8), (92, 60), (8, 60), closed=True)
    p.line((50, 60), (50, 76))
    p.line((50, 76), (28, 94)); p.line((50, 76), (72, 94)); p.line((50, 76), (50, 94))

def book(p):                                   # a journal, open
    p.line((50, 24), (34, 16), (6, 18), (6, 80), (34, 78), (50, 88))
    p.line((50, 24), (66, 16), (94, 18), (94, 80), (66, 78), (50, 88))
    p.line((50, 24), (50, 88))
    for y in (34, 48, 62):
        p.line((16, y), (40, y + 2)); p.line((60, y + 2), (84, y))

def picture(p):                                # a box camera
    p.line((8, 30), (92, 30), (92, 86), (8, 86), closed=True)
    p.line((16, 30), (16, 18), (36, 18), (36, 30))
    p.line((70, 30), (70, 22), (82, 22))
    p.arc(52, 58, 17)
    p.dot(52, 58, 6)

def video(p):                                  # a reel of film
    p.arc(50, 50, 42)
    for k in range(5):
        a = math.radians(90 + k * 72)
        p.arc(50 + 22 * math.cos(a), 50 - 22 * math.sin(a), 8)
    p.dot(50, 50, 5)

def music(p):                                  # a gramophone: its box, the record, the horn
    p.line((6, 70), (58, 70), (58, 94), (6, 94), closed=True)
    p.arc(32, 64, 22, 180, 360, ry=5)
    p.line((40, 62), (44, 52))
    p.line((44, 52), (62, 14))
    p.line((44, 52), (90, 40))
    p.arc(78, 25, 16, 0, 360, ry=13)

def archive(p):                                # a packing crate
    p.line((8, 18), (92, 18), (92, 88), (8, 88), closed=True)
    p.line((8, 41), (92, 41)); p.line((8, 64), (92, 64))
    p.line((8, 88), (92, 18))

def disc(p):                                   # a gramophone record
    p.arc(50, 50, 43)
    p.arc(50, 50, 30, 200, 330)
    p.arc(50, 50, 30, 20, 150)
    p.arc(50, 50, 12)
    p.dot(50, 50, 3.5)

def program(p):                                # a cog from the engine room
    p.arc(50, 50, 26)
    for k in range(8):
        a = math.radians(k * 45 + 10)
        p.line((50 + 26 * math.cos(a), 50 + 26 * math.sin(a)), (50 + 42 * math.cos(a), 50 + 42 * math.sin(a)))
    p.dot(50, 50, 8)

def link(p):                                   # a luggage tag on its string
    p.line((40, 34), (90, 34), (90, 86), (40, 86), (24, 60), closed=True)
    p.dot(40, 60, 5)
    p.line((40, 60), (24, 44), (14, 26), (20, 12))

def eject(p):                                  # take it out: an arrow over a bar
    p.fill((50, 12), (90, 56), (10, 56))
    p.fill((10, 70), (90, 70), (90, 86), (10, 86))

def lock(p):                                   # a padlock
    p.arc(50, 42, 22, 180, 360)
    p.line((28, 42), (28, 48)); p.line((72, 42), (72, 48))
    p.line((14, 48), (86, 48), (86, 92), (14, 92), closed=True)
    p.dot(50, 66, 6); p.line((50, 68), (50, 80))

def readonly(p):                               # under seal: a wax seal, crossed
    pts = [(50 + (38 + 4 * math.sin(k * 1.9)) * math.cos(math.radians(k * 24)),
            50 + (38 + 4 * math.sin(k * 1.9)) * math.sin(math.radians(k * 24))) for k in range(15)]
    p.line(*pts, closed=True)
    p.line((34, 34), (66, 66)); p.line((66, 34), (34, 66))

def bin(p):                                    # a wicker basket
    p.line((14, 24), (86, 24), (76, 92), (24, 92), closed=True)
    for k in range(1, 5):
        x = 14 + k * 14.4
        p.line((x, 24), (24 + k * 10.4, 92))
    p.line((17, 47), (83, 47)); p.line((20, 70), (80, 70))

def binfull(p):                                # the basket, with crumpled pages on top
    p.line((14, 40), (86, 40), (78, 94), (22, 94), closed=True)
    for k in range(1, 4):
        p.line((14 + k * 18, 40), (22 + k * 14, 94))
    p.line((18, 66), (82, 66))
    p.arc(36, 26, 13)
    p.arc(64, 22, 13)
    p.line((30, 22), (40, 28), (34, 32))

def computer(p):                               # a wireless set
    p.line((14, 92), (14, 44), (20, 22), (34, 10), (50, 6), (66, 10), (80, 22), (86, 44), (86, 92), closed=True)
    p.arc(50, 42, 18)
    p.line((36, 42), (64, 42)); p.line((40, 33), (60, 33)); p.line((40, 51), (60, 51))
    p.dot(34, 78, 5); p.dot(66, 78, 5)

def home(p):                                   # a compass rose
    p.arc(50, 50, 42)
    p.fill((50, 12), (57, 43), (50, 50), (43, 43))
    p.line((50, 50), (57, 57), (50, 88), (43, 57), closed=True)
    p.line((12, 50), (43, 43)); p.line((12, 50), (43, 57))
    p.line((88, 50), (57, 43)); p.line((88, 50), (57, 57))

def network(p):                                # a wireless mast, sending
    p.line((36, 92), (50, 22), (64, 92))
    p.line((42, 64), (58, 64)); p.line((45, 46), (55, 46)); p.line((39, 80), (61, 80))
    p.dot(50, 18, 5)
    p.arc(50, 18, 16, 200, 250); p.arc(50, 18, 16, 290, 340)
    p.arc(50, 18, 30, 205, 245); p.arc(50, 18, 30, 295, 335)

def drive(p):                                  # a steamer trunk
    p.line((6, 30), (94, 30), (94, 88), (6, 88), closed=True)
    p.line((6, 46), (94, 46))
    p.line((28, 30), (28, 88)); p.line((72, 30), (72, 88))
    p.line((40, 30), (42, 20), (58, 20), (60, 30))
    p.dot(50, 46, 5)


SHAPES = ["file", "text", "code", "shell", "data", "table", "slides", "book", "picture", "video", "music",
          "archive", "disc", "program", "link", "eject", "lock", "readonly", "bin", "binfull", "computer",
          "home", "network", "drive"]          # "font" stays Atlas's own "Aa", in the look's symbol font

if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    for name in SHAPES:
        p = Pen(name)
        globals()[name](p)
        with open(os.path.join(OUT, name + ".svg"), "w") as f:
            f.write(p.svg())
    print(f"{len(SHAPES)} symbols in {os.path.normpath(OUT)}", file=sys.stderr)
