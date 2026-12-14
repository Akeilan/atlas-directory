#!/usr/bin/env python3
"""Expedition's buildings: the models its files stand as, one .obj per shape
in ../meshes/, named in look.ini's [shapes]. Run again after changing one:

    python3 looks/expedition/tools/make_buildings.py

A model stands where a block would: x and z from -0.5 to 0.5, y from 0 up,
where 1 is the file's height (they rise above it: a pyramid is taller than a
block). Faces go anticlockwise seen from outside. The face that carries the
file's symbol has texture coordinates: 0..1 is the symbol's square, upright
as seen from the front (v = 0 at its top); the parts of the face outside the
square are outside 0..1. All original shapes, built from boxes, frusta,
prisms and columns. It also makes the carriers, who walk copies and moves
along the trails (meshes/carriers/, named in look.ini's [carriers])."""
import math, os, sys

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "meshes")


class Model:
    def __init__(self):
        self.v, self.vt, self.f = [], [], []

    def face(self, pts, uv=None):
        """a flat polygon; uv: the symbol's coordinates at each corner"""
        idx = []
        for p in pts:
            self.v.append(p)
            idx.append(len(self.v))
        if uv:
            t = []
            for q in uv:
                self.vt.append(q)
                t.append(len(self.vt))
            self.f.append(" ".join(f"{a}/{b}" for a, b in zip(idx, t)))
        else:
            self.f.append(" ".join(str(a) for a in idx))

    def frustum(self, x0, x1, z0, z1, y0, y1, inset=0.0, insetz=None, top=True, symbol=None):
        """a block whose top is pulled in by inset (each side): a box when 0.
        symbol: 'top' or 'front' puts the symbol there, as big as fits"""
        iz = inset if insetz is None else insetz
        b = [(x0, y0, z1), (x1, y0, z1), (x1, y0, z0), (x0, y0, z0)]          # front-left, front-right, back-right, back-left
        t = [(x0 + inset, y1, z1 - iz), (x1 - inset, y1, z1 - iz), (x1 - inset, y1, z0 + iz), (x0 + inset, y1, z0 + iz)]
        sides = [(0, 1), (1, 2), (2, 3), (3, 0)]                                 # front, right, back, left
        for k, (i, j) in enumerate(sides):
            pts = [b[i], b[j], t[j], t[i]]
            self.face(pts, square_on(pts) if symbol == "front" and k == 0 else None)
        if top:
            pts = [t[0], t[1], t[2], t[3]]
            self.face(pts, square_on(pts, top=True) if symbol == "top" else None)

    def pyramid(self, x0, x1, z0, z1, y0, apex, symbol=False):
        b = [(x0, y0, z1), (x1, y0, z1), (x1, y0, z0), (x0, y0, z0)]
        a = ((x0 + x1) / 2, apex, (z0 + z1) / 2)
        for k, (i, j) in enumerate([(0, 1), (1, 2), (2, 3), (3, 0)]):
            pts = [b[i], b[j], a]
            self.face(pts, square_on(pts) if symbol and k == 0 else None)

    def gable(self, x0, x1, z0, z1, y0, y1, symbol=False):
        """a pitched roof, its ridge running front to back: the triangle of its
        pediment faces you, carrying the symbol"""
        xm = (x0 + x1) / 2
        front = [(x0, y0, z1), (x1, y0, z1), (xm, y1, z1)]
        self.face(front, square_on(front) if symbol else None)
        self.face([(x1, y0, z0), (x0, y0, z0), (xm, y1, z0)])
        self.face([(x0, y0, z0), (x0, y0, z1), (xm, y1, z1), (xm, y1, z0)])
        self.face([(x1, y0, z1), (x1, y0, z0), (xm, y1, z0), (xm, y1, z1)])

    def column(self, x, z, r, y0, y1, sides=8):
        ring = [(x + r * math.cos(2 * math.pi * (k + 0.5) / sides), z - r * math.sin(2 * math.pi * (k + 0.5) / sides)) for k in range(sides)]
        for k in range(sides):
            (ax, az), (bx, bz) = ring[k], ring[(k + 1) % sides]
            self.face([(ax, y0, az), (bx, y0, bz), (bx, y1, bz), (ax, y1, az)])

    def write(self, path, about):
        with open(path, "w") as f:
            f.write(f"# Expedition: {about}. Made by tools/make_buildings.py.\n")
            for x, y, z in self.v:
                f.write(f"v {x:.4f} {y:.4f} {z:.4f}\n")
            for u, v in self.vt:
                f.write(f"vt {u:.4f} {v:.4f}\n")
            for face in self.f:
                f.write(f"f {face}\n")


def square_on(pts, top=False):
    """texture coordinates putting the biggest square that fits on this face
    (on its lower part for a triangle), upright: u across it left to right,
    v from its top edge (0) down. For a top face, 'up' is towards the back."""
    p0, p1 = pts[0], pts[1]                          # the face's lower edge, left to right
    ex = [p1[i] - p0[i] for i in range(3)]
    L = math.sqrt(sum(c * c for c in ex))
    ex = [c / L for c in ex]
    n = cross(ex, [pts[-1][i] - p0[i] for i in range(3)])
    ey = cross(n, ex)                                # up the face
    ly = math.sqrt(sum(c * c for c in ey))
    ey = [c / ly for c in ey]
    loc = [(dot([q[i] - p0[i] for i in range(3)], ex), dot([q[i] - p0[i] for i in range(3)], ey)) for q in pts]
    H = max(y for _, y in loc)
    if len(pts) == 3:                                # a triangle: the square on its base
        s = L * H / (L + H)
    else:
        top_w = math.dist(pts[2], pts[3]) if len(pts) == 4 else L
        s = min(H, (L + top_w) / 2) * 0.86
    u0, v0 = (L - s) / 2, (H - s) / 2 if len(pts) != 3 else 0.0
    if len(pts) == 3:
        v0 = 0.16 * H
        s *= 0.82
        u0 = (L - s) / 2
    return [((x - u0) / s, 1 - (y - v0) / s) for x, y in loc]


def cross(a, b):
    return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


# ---- the buildings ---------------------------------------------------------------

def pyramid():                                   # pictures: a great pyramid on a low base
    m = Model()
    m.frustum(-0.5, 0.5, -0.5, 0.5, 0, 0.08)
    m.pyramid(-0.46, 0.46, -0.46, 0.46, 0.08, 1.55, symbol=True)
    return m, "a pyramid"


def step_pyramid():                              # video: stepped, a stair up the front, a shrine on top
    m = Model()
    tiers, y, half = 5, 0.0, 0.5
    for k in range(tiers):
        h = 0.2
        m.frustum(-half, half, -half, half, y, y + h, inset=0.03)
        y += h
        half -= 0.075
    zt = half + 0.075 - 0.03                     # the top tier's front edge
    m.face([(-0.11, 0, 0.5), (0.11, 0, 0.5), (0.11, y, zt), (-0.11, y, zt)])      # the stair
    m.face([(0.11, 0, 0.5), (0.11, 0, zt), (0.11, y, zt)])
    m.face([(-0.11, 0, zt), (-0.11, 0, 0.5), (-0.11, y, zt)])
    m.frustum(-half + 0.04, half - 0.04, -half + 0.04, half - 0.04, y, y + 0.3, symbol="top")   # the shrine
    return m, "a stepped pyramid with a shrine on top"


def obelisk():                                   # music: an obelisk on a broad plinth
    m = Model()
    m.frustum(-0.5, 0.5, -0.5, 0.5, 0, 0.12, inset=0.02)
    m.frustum(-0.42, 0.42, -0.42, 0.42, 0.12, 0.2)
    # the symbol on the plinth's front half, the obelisk behind it
    m.face([(-0.36, 0.2005, 0.40), (0.36, 0.2005, 0.40), (0.36, 0.2005, -0.05), (-0.36, 0.2005, -0.05)],
           square_on([(-0.36, 0.2005, 0.40), (0.36, 0.2005, 0.40), (0.36, 0.2005, -0.05), (-0.36, 0.2005, -0.05)], top=True))
    m.frustum(-0.11, 0.11, -0.33, -0.11, 0.2, 1.75, inset=0.035)
    m.pyramid(-0.075, 0.075, -0.295, -0.145, 1.75, 1.92)
    return m, "an obelisk on its plinth"


def stairs(m, x0, x1, zf, zb, height, n, symbol=False):
    """a flight of n steps up from the ground at zf to height at zb. symbol: laid
    across all the treads and risers as one square, like a mosaic on the stair"""
    dz, dy = (zf - zb) / n, height / n
    path = (zf - zb) + height                   # front bottom to back top, over the steps
    s = min(x1 - x0, path) * 0.88
    u0, p0 = (x0 + x1) / 2 - s / 2, (path - s) / 2

    def uv(pts):
        return [((x - u0) / s, 1 - ((zf - z) + y - p0) / s) for x, y, z in pts] if symbol else None

    for k in range(n):
        za, zc, ya, yc = zf - k * dz, zf - (k + 1) * dz, k * dy, (k + 1) * dy
        riser = [(x0, ya, za), (x1, ya, za), (x1, yc, za), (x0, yc, za)]
        tread = [(x0, yc, za), (x1, yc, za), (x1, yc, zc), (x0, yc, zc)]
        m.face(riser, uv(riser))
        m.face(tread, uv(tread))
        m.face([(x0, 0, zc), (x0, 0, za), (x0, yc, za), (x0, yc, zc)])            # the stair's sides
        m.face([(x1, 0, za), (x1, 0, zc), (x1, yc, zc), (x1, yc, za)])


def temple():                                    # documents: columns on a raised floor, a pitched roof, steps up the front
    m = Model()
    zb, zf, y = -0.5, 0.14, 0.3                  # the temple stands at the back; its steps come forward to 0.5
    for k, i in enumerate([0.0, 0.03, 0.06]):    # the floor it stands on, in three courses
        m.frustum(-0.5 + i, 0.5 - i, zb + i, zf, k * 0.1, k * 0.1 + 0.1)
    stairs(m, -0.4, 0.4, 0.5, zf, y, 3, symbol=True)
    xs = [-0.34, -0.115, 0.115, 0.34]
    for z in (0.05, -0.38):
        for x in xs:
            m.column(x, z, 0.045, y, y + 0.75)
    m.frustum(-0.25, 0.25, -0.3, -0.04, y, y + 0.75)                             # the inner room
    m.frustum(-0.42, 0.42, -0.45, 0.11, y + 0.75, y + 0.92)                      # the beam on the columns
    m.gable(-0.45, 0.45, -0.48, 0.14, y + 0.92, y + 1.3)
    return m, "a temple with columns, a pitched roof and steps up the front"


def ziggurat():                                  # code: broad terraces, a stair up the middle
    m = Model()
    y = 0.0
    for half, hz, h in [(0.5, 0.42, 0.32), (0.36, 0.3, 0.28), (0.24, 0.2, 0.26)]:
        m.frustum(-half, half, -hz, hz, y, y + h, inset=0.02, symbol="top" if half < 0.3 else None)
        y += h
    stair = [(-0.07, 0, 0.5), (0.07, 0, 0.5), (0.07, 0.6, 0.3), (-0.07, 0.6, 0.3)]
    m.face(stair)
    m.face([(0.07, 0, 0.5), (0.07, 0, 0.42), (0.07, 0.6, 0.3)])
    m.face([(-0.07, 0, 0.42), (-0.07, 0, 0.5), (-0.07, 0.6, 0.3)])
    return m, "a ziggurat"


def mastaba():                                   # archives: a tomb, low with sloping walls
    m = Model()
    m.frustum(-0.5, 0.5, -0.44, 0.44, 0, 0.75, inset=0.17, insetz=0.15, symbol="top")
    m.frustum(-0.1, 0.1, 0.3, 0.46, 0, 0.42)                                      # the false door's frame
    m.frustum(-0.14, 0.14, 0.27, 0.43, 0.42, 0.5)                                 # and its lintel
    return m, "a mastaba, a tomb"


def pylon():                                     # programs: a gateway between two sloping towers
    m = Model()
    for x0, x1 in ((-0.5, -0.1), (0.1, 0.5)):
        m.frustum(x0, x1, -0.22, 0.22, 0, 1.25, inset=0.05, insetz=0.03, symbol="front")
        m.frustum(x0 + 0.03, x1 - 0.03, -0.2, 0.2, 1.25, 1.33)                    # the cornice
    m.frustum(-0.12, 0.12, -0.16, 0.16, 0.8, 1.0)                                 # the lintel over the gate
    m.frustum(-0.5, 0.5, -0.5, -0.22, 0, 0.18)                                    # the court behind
    return m, "a pylon gateway"


# ---- the carriers: who walks a copy or a move along the trails ([carriers] in
# look.ini, in ../meshes/carriers/). They face +z, the way they walk; below
# the hips (y < 0.35) is legs, which box.vert swings; no symbol.

def figure(m, z, arms_up=False):
    """a bearer standing at z: legs, a tunic, a head (and arms up to a load)"""
    for x0, x1 in ((-0.09, -0.02), (0.02, 0.09)):
        m.frustum(x0, x1, z - 0.04, z + 0.04, 0.0, 0.37)
    m.frustum(-0.15, 0.15, z - 0.08, z + 0.08, 0.36, 0.64, inset=0.03)
    m.frustum(-0.03, 0.03, z - 0.03, z + 0.03, 0.62, 0.67)
    m.frustum(-0.06, 0.06, z - 0.06, z + 0.06, 0.66, 0.79, inset=0.01)
    if arms_up:
        for x0, x1 in ((-0.19, -0.13), (0.13, 0.19)):
            m.frustum(x0, x1, z - 0.03, z + 0.03, 0.5, 0.86)


def porter():
    m = Model()
    figure(m, 0.0, arms_up=True)
    m.frustum(-0.15, 0.15, -0.11, 0.11, 0.82, 0.97)               # the crate on the head
    m.frustum(-0.16, 0.16, -0.12, 0.12, 0.97, 1.0)                # and its lid
    return m, "a porter, a crate on the head: a copy"


def bearers():
    m = Model()
    figure(m, 0.3)
    figure(m, -0.3)
    m.frustum(0.08, 0.12, -0.48, 0.48, 0.64, 0.68)                # the pole, on their right shoulders
    for z in (-0.1, 0.1):
        m.frustum(0.09, 0.11, z - 0.01, z + 0.01, 0.57, 0.65)    # the ropes
    m.frustum(-0.16, 0.16, -0.14, 0.14, 0.38, 0.58)               # the crate slung between them
    return m, "two bearers, a crate slung from a pole between them: a move"


def leaning(m, x0, x1, z0, z1, y0, y1, dz):
    """a box whose top is pushed forward by dz: a body leaning into a run"""
    b = [(x0, y0, z1), (x1, y0, z1), (x1, y0, z0), (x0, y0, z0)]
    t = [(x0, y1, z1 + dz), (x1, y1, z1 + dz), (x1, y1, z0 + dz), (x0, y1, z0 + dz)]
    for i, j in [(0, 1), (1, 2), (2, 3), (3, 0)]:
        m.face([b[i], b[j], t[j], t[i]])
    m.face([t[0], t[1], t[2], t[3]])


def runner():
    m = Model()
    for x0, x1 in ((-0.09, -0.02), (0.02, 0.09)):
        m.frustum(x0, x1, -0.04, 0.04, 0.0, 0.37)
    leaning(m, -0.14, 0.14, -0.08, 0.08, 0.36, 0.66, 0.1)       # the body, leaning in
    leaning(m, -0.03, 0.03, 0.06, 0.12, 0.64, 0.7, 0.02)         # the neck
    m.frustum(-0.06, 0.06, 0.08, 0.2, 0.69, 0.82, inset=0.01)    # the head, forward
    leaning(m, -0.11, 0.11, -0.17, -0.07, 0.42, 0.62, 0.06)      # the satchel on the back
    m.frustum(0.14, 0.24, -0.02, 0.14, 0.46, 0.57)               # the parcel under the arm
    m.frustum(0.17, 0.21, -0.03, 0.15, 0.57, 0.59)               # its string
    return m, "a runner, a satchel on the back and a parcel under the arm: a download"


CARRIERS = {"porter": porter, "bearers": bearers, "runner": runner}

SHAPES = {"pyramid": pyramid, "step-pyramid": step_pyramid, "obelisk": obelisk, "temple": temple,
          "ziggurat": ziggurat, "mastaba": mastaba, "pylon": pylon}

if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    for name, make in SHAPES.items():
        m, about = make()
        m.write(os.path.join(OUT, name + ".obj"), about)
    print(f"{len(SHAPES)} buildings in {os.path.normpath(OUT)}", file=sys.stderr)
    os.makedirs(os.path.join(OUT, "carriers"), exist_ok=True)
    for name, make in CARRIERS.items():
        m, about = make()
        m.write(os.path.join(OUT, "carriers", name + ".obj"), about)
    print(f"{len(CARRIERS)} carriers in {os.path.normpath(os.path.join(OUT, 'carriers'))}", file=sys.stderr)
