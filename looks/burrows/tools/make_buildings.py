#!/usr/bin/env python3
"""Burrows: the models its files stand as (../meshes/<name>.obj, named in
look.ini's [shapes]) and the villagers who carry copies and moves
(../meshes/carriers/). Run again after changing one:

    python3 looks/burrows/tools/make_buildings.py

A model stands where a block would: x and z from -0.5 to 0.5, y from 0 up,
where 1 is the file's height; the front, where the door is, faces +z.

What each face is made of (thatch, stone, glass...) is written in its
texture coordinates, so box.frag can paint it: u = -(100.05 + material +
0.9 * a), v = b, where a and b (0 to 1) say where on the part the point is,
for parts that need it (a window's panes, a door's planks, a sail's
lattice). The face that carries the file's symbol, its front door or a
sign, has ordinary coordinates instead: 0..1 across the symbol. Rounded
things carry their own normals (vn), so they're shaded smooth.

All original shapes: hill homes, a thatched cottage, a barn, a windmill, a
glasshouse, a village hall, a festival tent and a garden shed."""
import math, os

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "meshes")

# materials: the numbers box.frag (and box.vert) know them by
PLASTER, WOOD, THATCH, STONE, TURF, DOOR, WINDOW, TRIM, SLATE, PAINT = range(10)
CANVAS, LEAVES, GLASS, BRICK, IRON, SAIL, FLOWERS, FLAG, GOLD, DARK = range(10, 20)
SKIN, SHIRT, TROUSERS, HAIR, STRAW, SHINGLE, LOG, SOIL, CREAM, VALANCE = range(20, 30)
SAILWOOD, BARK, WICKER, BOOT, APPLE, CHEST, CAP = range(30, 37)
HILL, WATER, WOOL, ASHLAR = range(37, 41)

TAU = 2 * math.pi


def sub(a, b): return (a[0] - b[0], a[1] - b[1], a[2] - b[2])
def add(a, b): return (a[0] + b[0], a[1] + b[1], a[2] + b[2])
def mul(a, k): return (a[0] * k, a[1] * k, a[2] * k)
def dot(a, b): return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
def cross(a, b): return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
def norm(a):
    l = math.sqrt(dot(a, a))
    return (a[0] / l, a[1] / l, a[2] / l) if l > 1e-12 else (0.0, 1.0, 0.0)


def newell(pts):
    n = [0.0, 0.0, 0.0]
    for i, a in enumerate(pts):
        b = pts[(i + 1) % len(pts)]
        n[0] += (a[1] - b[1]) * (a[2] + b[2])
        n[1] += (a[2] - b[2]) * (a[0] + b[0])
        n[2] += (a[0] - b[0]) * (a[1] + b[1])
    return tuple(n)


def code(mat, a=0.0, b=0.0):
    """a material and where on the part, as texture coordinates"""
    a = min(max(a, 0.0), 1.0)
    return (-(100.05 + mat + 0.9 * a), b)


class Model:
    def __init__(self):
        self.v, self.vt, self.vn, self.f = [], [], [], []

    def face(self, pts, mat=None, ab=None, uv=None, nrm=None, out=None):
        """a flat, convex polygon. mat: its material, ab: where each corner is on
        the part (0..1 each way); or uv: the symbol's coordinates at each corner.
        nrm: each corner's normal, for a smooth surface. out: which way is
        outside, if the corners' order doesn't say (they're turned to match)."""
        n = newell(pts)
        if dot(n, n) < 1e-14:
            return
        hint = out or (tuple(sum(c[i] for c in nrm) for i in range(3)) if nrm else None)
        pts = list(pts)
        ab = list(ab) if ab else None
        uv = list(uv) if uv else None
        nrm = list(nrm) if nrm else None
        if hint and dot(n, hint) < 0:
            pts.reverse()
            if ab: ab.reverse()
            if uv: uv.reverse()
            if nrm: nrm.reverse()
        ids = []
        for k, p in enumerate(pts):
            self.v.append(p)
            vi = len(self.v)
            if uv:
                self.vt.append(uv[k])
            else:
                a, b = ab[k] if ab else (0.0, 0.0)
                u, v = code(mat, a, b)
                self.vt.append((u, v + 10.0 if nrm else v))
            ti = len(self.vt)
            if nrm:
                self.vn.append(norm(nrm[k]))
                ids.append(f"{vi}/{ti}/{len(self.vn)}")
            else:
                ids.append(f"{vi}/{ti}")
        self.f.append(" ".join(ids))

    # ---- shapes ---------------------------------------------------------------

    def box(self, x0, x1, y0, y1, z0, z1, mat, sides="fblrt", mats=None):
        """a box; sides: which faces (front +z, back, left, right, top); mats:
        another material for some of them"""
        mats = mats or {}
        F = {
            "f": ([(x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)], (0, 0, 1)),
            "b": ([(x1, y0, z0), (x0, y0, z0), (x0, y1, z0), (x1, y1, z0)], (0, 0, -1)),
            "l": ([(x0, y0, z0), (x0, y0, z1), (x0, y1, z1), (x0, y1, z0)], (-1, 0, 0)),
            "r": ([(x1, y0, z1), (x1, y0, z0), (x1, y1, z0), (x1, y1, z1)], (1, 0, 0)),
            "t": ([(x0, y1, z1), (x1, y1, z1), (x1, y1, z0), (x0, y1, z0)], (0, 1, 0)),
        }
        for s in sides:
            pts, o = F[s]
            m = mats.get(s, mat)
            ab = [(0, 0), (1, 0), (1, 1), (0, 1)]
            self.face(pts, m, ab=ab, out=o)

    def lathe(self, cx, cz, prof, seg, mat, sx=1.0, sz=1.0, a0=0.0, a1=TAU, stripes=False):
        """a surface of revolution round (cx, cz), smooth: prof is (r, y) from
        the bottom up. sx, sz stretch it into an ellipse. The material's a runs
        up the profile (0..1), its b round it (0..1)."""
        rings = []
        for i, (r, y) in enumerate(prof):
            pa = prof[max(i - 1, 0)]
            pb = prof[min(i + 1, len(prof) - 1)]
            dr, dy = pb[0] - pa[0], pb[1] - pa[1]
            nr, ny = dy, -dr                                   # outward, for a profile going up
            l = math.hypot(nr, ny) or 1.0
            nr, ny = nr / l, ny / l
            ring = []
            for j in range(seg + 1):
                th = a0 + (a1 - a0) * j / seg
                s, c = math.sin(th), math.cos(th)
                p = (cx + r * sx * s, y, cz + r * sz * c)
                n = norm((nr * s / sx, ny, nr * c / sz)) if r > 1e-6 or ny < 0.99 else (0, 1, 0)
                ring.append((p, n, j / seg, i / max(len(prof) - 1, 1)))
            rings.append(ring)
        for i in range(len(rings) - 1):
            A, B = rings[i], rings[i + 1]
            for j in range(seg):
                q = [A[j], A[j + 1], B[j + 1], B[j]]
                if prof[i + 1][0] < 1e-6:
                    q = [A[j], A[j + 1], B[j]]
                if prof[i][0] < 1e-6:
                    q = [A[j], B[j + 1], B[j]]
                ab = [(ia, t) for _, _, t, ia in q]
                self.face([p for p, _, _, _ in q], mat, ab=ab, nrm=[n for _, n, _, _ in q])

    def cap(self, cx, cz, r, y, seg, mat, sx=1.0, sz=1.0):
        """a flat round top"""
        pts = [(cx + r * sx * math.sin(TAU * j / seg), y, cz + r * sz * math.cos(TAU * j / seg)) for j in range(seg)]
        self.face(pts, mat, out=(0, 1, 0))

    def disc(self, c, u, v, r, seg, mat=None, symbol=False, rv=None):
        """a flat round thing at c, in the plane of u (across) and v (up); its
        front faces u x v. Its material's a, b (or the symbol's u, v) run
        across it."""
        rv = rv or r
        pts, ab, uv = [], [], []
        for j in range(seg):
            t = TAU * j / seg
            cu, cv = math.cos(t), math.sin(t)
            pts.append(add(c, add(mul(u, r * cu), mul(v, rv * cv))))
            ab.append((0.5 + 0.5 * cu, 0.5 + 0.5 * cv))
            uv.append((0.5 + 0.5 * cu, 0.5 - 0.5 * cv))
        if symbol:
            self.face(pts, uv=uv, out=cross(u, v))
        else:
            self.face(pts, mat, ab=ab, out=cross(u, v))

    def annulus(self, c, u, v, r0, r1, seg, mat):
        """a flat ring, its front facing u x v"""
        o = cross(u, v)
        for j in range(seg):
            t0, t1 = TAU * j / seg, TAU * (j + 1) / seg
            p = lambda r, t: add(c, add(mul(u, r * math.cos(t)), mul(v, r * math.sin(t))))
            self.face([p(r0, t0), p(r1, t0), p(r1, t1), p(r0, t1)], mat, out=o)

    def arch(self, cx, y0, z, w, h, mat=None, symbol=None, seg=10, inset=0.0):
        """an arched opening (a door, a window) on a wall facing +z: w across,
        h to the top of its arch. symbol: (top, s), the symbol's square, s
        across, its top edge at height top above y0."""
        r = w / 2
        spring = y0 + h - r
        pts = [(cx - r, y0, z), (cx + r, y0, z)]
        for k in range(seg + 1):
            t = math.pi * k / seg
            pts.append((cx + r * math.cos(t), spring + r * math.sin(t), z))
        if symbol:
            top, s = symbol
            uv = [((x - (cx - s / 2)) / s, ((y0 + top) - y) / s) for x, y, _ in pts]
            self.face(pts, uv=uv, out=(0, 0, 1))
        else:
            ab = [((x - cx + r) / w, (y - y0) / h) for x, y, _ in pts]
            self.face(pts, mat, ab=ab, out=(0, 0, 1))

    def rect(self, x0, x1, y0, y1, z, mat=None, symbol=False, out=(0, 0, 1)):
        """a flat rectangle on a wall facing +z"""
        pts = [(x0, y0, z), (x1, y0, z), (x1, y1, z), (x0, y1, z)]
        if symbol:
            self.face(pts, uv=[(0, 1), (1, 1), (1, 0), (0, 0)], out=out)
        else:
            self.face(pts, mat, ab=[(0, 0), (1, 0), (1, 1), (0, 1)], out=out)

    def blob(self, cx, cz, r, y0, h, mat, seg=9, rings=4, sq=1.0):
        """a rounded clump (a bush, a heap), sitting on y0: r across, h high"""
        prof = []
        for i in range(rings + 1):
            t = (math.pi / 2) * i / rings
            prof.append((r * math.cos(t) ** 0.8 if i < rings else 0.0, y0 + h * math.sin(t)))
        prof[0] = (r * 0.92, y0)
        self.lathe(cx, cz, prof, seg, mat, sz=sq)

    def sphere(self, cx, cy, cz, r, mat, seg=8, rings=5, sy=1.0, top_only=False):
        prof = []
        lo = 0 if top_only else -rings
        for i in range(lo, rings + 1):
            t = (math.pi / 2) * i / rings
            prof.append((r * math.cos(t) if abs(i) < rings else 0.0, cy + r * sy * math.sin(t)))
        self.lathe(cx, cz, prof, seg, mat)

    def cylinder_z(self, cx, cy, z0, z1, r, mat, seg=7, end_mat=None, ends=True):
        """a log or a rod lying along z, with its ends"""
        ring = [(cx + r * math.cos(TAU * j / seg), cy + r * math.sin(TAU * j / seg)) for j in range(seg)]
        for j in range(seg):
            (ax, ay), (bx, by) = ring[j], ring[(j + 1) % seg]
            na = (math.cos(TAU * j / seg), math.sin(TAU * j / seg), 0)
            nb = (math.cos(TAU * (j + 1) / seg), math.sin(TAU * (j + 1) / seg), 0)
            if na[1] < -0.6 and nb[1] < -0.6:
                continue                                       # its underside: never seen
            self.face([(ax, ay, z1), (bx, by, z1), (bx, by, z0), (ax, ay, z0)], mat, nrm=[na, nb, nb, na])
        if ends:
            em = end_mat if end_mat is not None else mat
            for z, o in ((z1, 1), (z0, -1)):
                pts = [(x, y, z) for x, y in ring]
                ab = [(0.5 + 0.5 * math.cos(TAU * j / seg), 0.5 + 0.5 * math.sin(TAU * j / seg)) for j in range(seg)]
                self.face(pts, em, ab=ab, out=(0, 0, o))

    def post(self, x, z, y0, y1, r, mat):
        """a square post"""
        self.box(x - r, x + r, y0, y1, z - r, z + r, mat)

    def beam(self, a, b, r, mat):
        """a square rod from a to b (round its axis, any way)"""
        d = norm(sub(b, a))
        up = (0, 1, 0) if abs(d[1]) < 0.9 else (1, 0, 0)
        s1 = norm(cross(d, up))
        s2 = norm(cross(s1, d))
        c = [add(add(mul(s1, r * i), mul(s2, r * j)), (0, 0, 0)) for i, j in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
        for k in range(4):
            p0, p1 = c[k], c[(k + 1) % 4]
            o = norm(add(p0, p1))
            if o[1] < -0.6:
                continue
            self.face([add(a, p0), add(a, p1), add(b, p1), add(b, p0)], mat, out=o)
        self.face([add(b, p) for p in c], mat, out=d)

    def fence(self, x0, x1, z, h, mat, step=0.07, w=0.022):
        """a picket fence along x at z: pickets with pointed tops, two rails"""
        n = max(int(round((x1 - x0) / step)), 1)
        for k in range(n + 1):
            x = x0 + (x1 - x0) * k / n
            pts = [(x - w, 0, z), (x + w, 0, z), (x + w, h * 0.85, z), (x, h, z), (x - w, h * 0.85, z)]
            self.face(pts, mat, out=(0, 0, 1))
            self.face([(x + w, 0, z), (x + w, 0, z - 0.012), (x + w, h * 0.85, z - 0.012), (x + w, h * 0.85, z)], mat, out=(1, 0, 0))
            self.face([(x - w, 0, z - 0.012), (x - w, 0, z), (x - w, h * 0.85, z), (x - w, h * 0.85, z - 0.012)], mat, out=(-1, 0, 0))
        for yy in (h * 0.3, h * 0.65):
            self.box(x0, x1, yy - 0.012, yy + 0.012, z - 0.03, z - 0.012, mat, sides="ft")

    def roof_loaf(self, x0, x1, zf, zb, y0, H, thick, mat, seg=10, p=1.6, q=0.85):
        """a thatched roof, its ridge along x: a thick rounded shell from the
        front eave (zf) over the ridge to the back eave (zb). Returns the height
        of its underside at a given z, for the walls under it."""
        zm, half = (zf + zb) / 2, (zf - zb) / 2
        def y_of(s): return y0 + H * max(1 - abs(s) ** p, 0.0) ** q
        ss = [1 - 2 * k / seg for k in range(seg + 1)]           # front eave (1) to back eave (-1)
        ss = [math.copysign(abs(s) ** 0.8, s) for s in ss]       # closer together at the ridge
        outer = [(zm + half * s, y_of(s)) for s in ss]
        inner = [(z, y - thick) for z, y in outer]
        # the outer surface, smooth across
        nrm = []
        for i in range(len(outer)):
            a, b = outer[max(i - 1, 0)], outer[min(i + 1, len(outer) - 1)]
            dz, dy = b[0] - a[0], b[1] - a[1]
            nrm.append(norm((0.0, -dz, dy)))                    # rotate the tangent: out and up
        for i in range(len(outer) - 1):
            (za, ya), (zb_, yb) = outer[i], outer[i + 1]
            na, nb = nrm[i], nrm[i + 1]
            if na[1] < 0: na = mul(na, -1)
            if nb[1] < 0: nb = mul(nb, -1)
            self.face([(x0, ya, za), (x1, ya, za), (x1, yb, zb_), (x0, yb, zb_)], mat,
                      ab=[(0, 0), (1, 0), (1, 1), (0, 1)], nrm=[na, na, nb, nb])
        # its thickness at either end, and along the eaves
        for x, o in ((x1, 1), (x0, -1)):
            for i in range(len(outer) - 1):
                self.face([(x, outer[i][1], outer[i][0]), (x, outer[i + 1][1], outer[i + 1][0]),
                           (x, inner[i + 1][1], inner[i + 1][0]), (x, inner[i][1], inner[i][0])], mat, out=(o, 0, 0))
        for k, o in ((0, 1), (len(outer) - 1, -1)):
            z, y = outer[k]
            self.face([(x0, y, z), (x1, y, z), (x1, y - thick, z), (x0, y - thick, z)], mat, out=(0, 0, o))
        def under(z):
            s = (z - zm) / half
            return y_of(max(min(s, 1.0), -1.0)) - thick
        return under

    def roof_dome(self, xm, zm, hx, hz, y0, H, thick, mat, e=3.5, p=2.0, q=0.72, nu=40, nv=9):
        """a thatched roof rounded at every side, like a loaf of bread: hx by hz
        round (xm, zm), its eaves at y0 all round, H high in the middle; e: how
        square its plan (2 an ellipse, more squarer). Its eaves are thick deep.
        Returns the height of its underside at (x, z), for the walls under it."""
        def r_of(x, z):
            return (abs((x - xm) / hx) ** e + abs((z - zm) / hz) ** e) ** (1 / e)
        def y_of(r):
            return y0 + H * max(1 - min(r, 1.0) ** p, 0.0) ** q
        def at(t, r):
            c, s = math.cos(t), math.sin(t)
            dx = math.copysign(abs(c) ** (2 / e), c)
            dz = math.copysign(abs(s) ** (2 / e), s)
            return (xm + hx * r * dx, y_of(r), zm + hz * r * dz)
        def nrm_at(x, z):
            h = 1e-3
            yx = (y_of(min(r_of(x + h, z), 0.985)) - y_of(min(r_of(x - h, z), 0.985))) / (2 * h)
            yz = (y_of(min(r_of(x, z + h), 0.985)) - y_of(min(r_of(x, z - h), 0.985))) / (2 * h)
            return norm((-yx, 1.0, -yz))
        rs = [math.sin(math.pi / 2 * k / nv) for k in range(nv + 1)]     # closer together at the eaves
        ts = [2 * math.pi * k / nu for k in range(nu)]
        ring = [[at(t, r) for t in ts] for r in rs]
        nr = [[nrm_at(pt[0], pt[2]) for pt in row] for row in ring]
        for i in range(nv):
            for j in range(nu):
                k = (j + 1) % nu
                if i == 0:
                    self.face([ring[0][0], ring[1][j], ring[1][k]], mat, nrm=[nr[0][0], nr[1][j], nr[1][k]])
                else:
                    self.face([ring[i][j], ring[i + 1][j], ring[i + 1][k], ring[i][k]], mat,
                              nrm=[nr[i][j], nr[i + 1][j], nr[i + 1][k], nr[i][k]])
        # the eaves' thickness, all round, and the underside just inside them
        for j in range(nu):
            k = (j + 1) % nu
            a, b = ring[nv][j], ring[nv][k]
            oa = norm((a[0] - xm, 0.0, a[2] - zm)); ob = norm((b[0] - xm, 0.0, b[2] - zm))
            self.face([a, b, (b[0], b[1] - thick, b[2]), (a[0], a[1] - thick, a[2])], mat, nrm=[oa, ob, ob, oa])
            ia, ib = at(ts[j], 0.86), at(ts[k], 0.86)
            self.face([(a[0], a[1] - thick, a[2]), (b[0], b[1] - thick, b[2]),
                       (ib[0], y0 - thick, ib[2]), (ia[0], y0 - thick, ia[2])], mat, out=(0, -1, 0))
        def under(x, z):
            return y_of(r_of(x, z)) - thick
        return under

    def write(self, path, about):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write(f"# Burrows: {about}. Made by tools/make_buildings.py.\n")
            # inside its square (Atlas stretches it to the file's): scaled evenly if a
            # bush or a post pokes out, nothing below the ground
            ext = max(max(abs(x), abs(z)) for x, y, z in self.v)
            k = min(1.0, 0.4995 / ext)
            for x, y, z in self.v:
                f.write(f"v {x * k:.4f} {max(y * k, 0.0):.4f} {z * k:.4f}\n")
            for u, v in self.vt:
                f.write(f"vt {u:.4f} {v:.4f}\n")
            for x, y, z in self.vn:
                f.write(f"vn {x:.4f} {y:.4f} {z:.4f}\n")
            for face in self.f:
                f.write(f"f {face}\n")
        return len(self.f)


# ---- the buildings ------------------------------------------------------------------

def stepping_stones(m, z0, z1, x=0.0, n=3):
    for k in range(n):
        z = z0 + (z1 - z0) * (k + 0.5) / n
        dx = 0.025 * (1 if k % 2 else -1)
        m.disc((x + dx, 0.006, z), (1, 0, 0), (0, 0, -1), 0.06, 8, STONE, rv=0.045)


def window(m, cx, cy, z, w, h, frame=WOOD, sill=True):
    """a square window on a wall facing +z: its frame, the glass, a sill"""
    f = 0.022
    m.rect(cx - w / 2 - f, cx + w / 2 + f, cy - h / 2 - f, cy + h / 2 + f, z + 0.003, frame)
    m.rect(cx - w / 2, cx + w / 2, cy - h / 2, cy + h / 2, z + 0.006, WINDOW)
    if sill:
        m.box(cx - w / 2 - f - 0.01, cx + w / 2 + f + 0.01, cy - h / 2 - f - 0.018, cy - h / 2 - f, z, z + 0.035, frame, sides="flrt")


def burrow():
    """a home dug into a grassy hill: a round door in a stone front, round
    windows either side, a chimney poking out of the turf, a garden gate"""
    m = Model()
    rx, rz, ry, cz, zf = 0.5, 0.4, 0.74, -0.1, 0.17
    P = 0.7
    def f_of(t): return math.cos(t) ** P
    cut = (zf - cz) / rz                                       # rings wider than this are cut by the front
    ts = [ (math.pi / 2) * i / 9 for i in range(10)]
    tstar = math.acos(cut ** (1 / P))                          # where the front's top meets the hill
    ts = sorted(set(ts + [tstar]))
    seg = 18
    rings = []
    for t in ts:
        f = f_of(t) if t < math.pi / 2 - 1e-9 else 0.0
        y = ry * math.sin(t)
        c = cut / f if f > 1e-9 else 2.0
        a = math.acos(min(c, 1.0)) if c < 1 else 0.0
        ring = []
        for j in range(seg + 1):
            th = a + (TAU - 2 * a) * j / seg
            s, co = math.sin(th), math.cos(th)
            p = (rx * f * s, y, cz + rz * f * co)
            # the normal: the two directions along the surface, crossed
            fp = -P * math.cos(t) ** (P - 1) * math.sin(t) if f > 1e-9 else -1.0
            dth = (rx * f * co, 0.0, -rz * f * s)
            dt = (rx * fp * s, ry * math.cos(t), rz * fp * co)
            n = norm(cross(dt, dth)) if f > 1e-6 else (0.0, 1.0, 0.0)
            if n[1] < -0.01 or dot(n, (p[0], 0, p[2] - cz)) < -1e-6 and f > 1e-6:
                n = mul(n, -1)
            ring.append((p, n))
        rings.append((ring, a, y, f))
    for i in range(len(rings) - 1):
        A, B = rings[i][0], rings[i + 1][0]
        for j in range(seg):
            q = [A[j], A[j + 1], B[j + 1], B[j]]
            if rings[i + 1][3] < 1e-9:
                q = [A[j], A[j + 1], B[j]]
            m.face([p for p, _ in q], TURF, nrm=[n for _, n in q])
    # the stone front: the hill's cut edge, left side down to right side up
    left = [(rx * f * math.sin(TAU - a), y, zf) for ring, a, y, f in rings if a > 0]
    right = [(rx * f * math.sin(a), y, zf) for ring, a, y, f in rings if a > 0]
    top = [r for r in rings if r[1] == 0 and r[3] > 0]
    front = right + [(0.0, ry * math.sin(tstar), zf)] + list(reversed(left))
    m.face(front, STONE, out=(0, 0, 1))
    # the round door, its frame, its step
    dr, dy = 0.19, 0.2
    m.annulus((0, dy, zf + 0.004), (1, 0, 0), (0, 1, 0), dr, dr + 0.04, 18, WOOD)
    m.disc((0, dy, zf + 0.008), (1, 0, 0), (0, 1, 0), dr, 20, symbol=True)
    m.box(-0.16, 0.16, 0.0, 0.025, zf, zf + 0.07, STONE, sides="flrt")
    # round windows
    for x in (-0.262, 0.262):
        m.annulus((x, 0.235, zf + 0.004), (1, 0, 0), (0, 1, 0), 0.058, 0.082, 12, WOOD)
        m.disc((x, 0.235, zf + 0.007), (1, 0, 0), (0, 1, 0), 0.058, 12, WINDOW)
    # the chimney, out of the turf at the back
    m.lathe(0.21, -0.24, [(0.055, 0.52), (0.055, 0.86), (0.07, 0.87), (0.07, 0.91)], 7, STONE)
    m.cap(0.21, -0.24, 0.07, 0.91, 7, DARK)
    # the garden: stepping stones to the door, flower beds, a gate in a low fence
    stepping_stones(m, zf + 0.08, 0.47, n=3)
    m.blob(-0.32, 0.31, 0.11, 0.0, 0.08, FLOWERS, seg=8, rings=3, sq=0.6)
    m.blob(0.32, 0.31, 0.11, 0.0, 0.08, FLOWERS, seg=8, rings=3, sq=0.6)
    m.fence(-0.49, -0.1, 0.48, 0.13, TRIM)
    m.fence(0.1, 0.49, 0.48, 0.13, TRIM)
    m.blob(-0.38, -0.36, 0.12, 0.0, 0.2, LEAVES)
    m.blob(0.41, -0.05, 0.09, 0.0, 0.15, LEAVES, seg=8)
    return m


def cottage():
    """a whitewashed cottage under a deep thatch: timber posts, the door in
    the middle, a window either side with flower boxes, a brick chimney, a
    front garden behind a picket fence"""
    m = Model()
    X0, X1, Zb, Zf = -0.37, 0.37, -0.27, 0.22
    under = m.roof_dome(0.0, -0.0275, 0.47, 0.33, 0.43, 0.40, 0.07, THATCH)
    yc = min(under(X0, Zf), under(X1, Zf))                  # the eaves' underside at the corners
    # the walls, up into the thatch: in strips, each following its underside
    xs = [X0 + (X1 - X0) * k / 12 for k in range(13)]
    for z, o in ((Zf, 1), (Zb, -1)):
        for a, b in zip(xs, xs[1:]):
            m.face([(a, 0, z), (b, 0, z), (b, under(b, z), z), (a, under(a, z), z)], PLASTER, ab=[(0, 0), (1, 0), (1, 1), (0, 1)], out=(0, 0, o))
    zs = [Zf - (Zf - Zb) * k / 10 for k in range(11)]
    for x, o in ((X1, 1), (X0, -1)):
        for a, b in zip(zs, zs[1:]):
            m.face([(x, 0, a), (x, 0, b), (x, under(x, b), b), (x, under(x, a), a)], PLASTER, out=(o, 0, 0))
        m.box(x - 0.015, x + 0.015, 0, 0.06, Zb, Zf, STONE, sides="lrt")
    # a stone plinth, timber posts and the beam under the eaves
    m.box(X0, X1, 0, 0.06, Zf, Zf + 0.012, STONE, sides="ft")
    for x in (X0 + 0.018, X1 - 0.018):
        m.box(x - 0.02, x + 0.02, 0.06, yc, Zf, Zf + 0.012, WOOD, sides="flr")
    m.box(X0, X1, yc - 0.035, yc - 0.005, Zf, Zf + 0.014, WOOD, sides="ft")
    # the door, in the middle; windows either side
    m.arch(0, 0.0, Zf + 0.005, 0.3, 0.41, WOOD)
    m.arch(0, 0.0, Zf + 0.009, 0.25, 0.385, symbol=(0.33, 0.23))
    for x in (-0.235, 0.235):
        window(m, x, 0.27, Zf + 0.012, 0.13, 0.13)
        m.box(x - 0.09, x + 0.09, 0.15, 0.19, Zf + 0.012, Zf + 0.06, WOOD, sides="flr", mats={})
        m.blob(x, Zf + 0.036, 0.085, 0.19, 0.045, FLOWERS, seg=8, rings=2, sq=0.3)
    # a window in each gable
    for x, o in ((X1 + 0.004, 1), (X0 - 0.004, -1)):
        m.face([(x, 0.2, -0.1), (x, 0.2, 0.04), (x, 0.33, 0.04), (x, 0.33, -0.1)], WINDOW, ab=[(0, 0), (1, 0), (1, 1), (0, 1)], out=(o, 0, 0))
    # the chimney, through the thatch at the right
    m.box(0.2, 0.31, 0.6, 1.1, -0.15, -0.04, BRICK)
    m.box(0.19, 0.32, 1.1, 1.13, -0.16, -0.03, BRICK)
    m.lathe(0.255, -0.095, [(0.03, 1.13), (0.03, 1.19)], 6, BRICK)
    # the garden
    stepping_stones(m, Zf + 0.07, 0.46, n=3)
    m.blob(-0.39, 0.37, 0.1, 0.0, 0.17, LEAVES, seg=8)
    m.blob(0.39, 0.37, 0.1, 0.0, 0.15, LEAVES, seg=8)
    m.blob(-0.2, 0.33, 0.07, 0.0, 0.06, FLOWERS, seg=7, rings=2)
    m.blob(0.2, 0.33, 0.07, 0.0, 0.06, FLOWERS, seg=7, rings=2)
    m.fence(-0.49, -0.1, 0.485, 0.12, TRIM)
    m.fence(0.1, 0.49, 0.485, 0.12, TRIM)
    return m


def barn():
    """a barn in the file's colour: white trim, a gambrel roof, the big doors
    with their cross braces, the symbol on a round plaque under the eaves"""
    m = Model()
    X0, X1, Z0, Z1, H = -0.36, 0.36, -0.42, 0.24, 0.44
    m.box(X0, X1, 0, H, Z0, Z1, PAINT, sides="fblr")
    # the gambrel roof: steep low slopes, gentle high ones, ridge front to back
    prof = [(-0.42, H - 0.03), (-0.29, H + 0.25), (0.0, H + 0.43), (0.29, H + 0.25), (0.42, H - 0.03)]
    zs0, zs1 = Z0 - 0.05, Z1 + 0.05
    for i in range(len(prof) - 1):
        (xa, ya), (xb, yb) = prof[i], prof[i + 1]
        o = norm((-(yb - ya), xb - xa, 0))
        if o[1] < 0: o = mul(o, -1)
        m.face([(xa, ya, zs1), (xb, yb, zs1), (xb, yb, zs0), (xa, ya, zs0)], SHINGLE, ab=[(0, 0), (1, 0), (1, 1), (0, 1)], out=o)
        for z, oz in ((zs1, 1), (zs0, -1)):
            m.face([(xa, ya, z), (xb, yb, z), (xb, yb - 0.035, z), (xa, ya - 0.035, z)], TRIM, out=(0, 0, oz))
    # the gable walls under it, front and back
    gab = [(X0, H), (-0.29 * 0.86, H + 0.22), (0.0, H + 0.39), (0.29 * 0.86, H + 0.22), (X1, H)]
    for z, o in ((Z1, 1), (Z0, -1)):
        m.face([(x, y, z) for x, y in gab], PAINT, out=(0, 0, o))
    # white trim: the corners, the doors' frame and braces
    for x in (X0, X1):
        for z in (Z0, Z1):
            m.box(x - 0.018, x + 0.018, 0, H, z - 0.018, z + 0.018, TRIM, sides="fblrt")
    m.rect(-0.2, 0.2, 0.0, 0.36, Z1 + 0.003, TRIM)
    m.rect(-0.18, 0.18, 0.0, 0.34, Z1 + 0.006, DOOR)
    for (xa, xb) in ((-0.18, 0.0), (0.0, 0.18)):
        m.beam((xa + 0.02, 0.02, Z1 + 0.012), (xb - 0.02, 0.32, Z1 + 0.012), 0.012, TRIM)
        m.beam((xb - 0.02, 0.02, Z1 + 0.012), (xa + 0.02, 0.32, Z1 + 0.012), 0.012, TRIM)
    m.rect(-0.004, 0.004, 0.0, 0.34, Z1 + 0.014, TRIM)
    # the plaque, with the symbol
    m.annulus((0, 0.6, Z1 + 0.005), (1, 0, 0), (0, 1, 0), 0.115, 0.145, 18, TRIM)
    m.disc((0, 0.6, Z1 + 0.008), (1, 0, 0), (0, 1, 0), 0.118, 20, symbol=True)
    # windows down the side
    for z in (-0.28, -0.08):
        for x, o in ((X1 + 0.005, 1), (X0 - 0.005, -1)):
            m.face([(x, 0.2, z - 0.06), (x, 0.2, z + 0.06), (x, 0.32, z + 0.06), (x, 0.32, z - 0.06)], WINDOW, ab=[(0, 0), (1, 0), (1, 1), (0, 1)], out=(o, 0, 0))
    # hay bales by the door, a trough
    m.box(0.25, 0.46, 0.0, 0.1, 0.33, 0.46, STRAW)
    m.box(0.3, 0.44, 0.1, 0.19, 0.36, 0.45, STRAW)
    m.box(-0.47, -0.27, 0.0, 0.07, 0.36, 0.47, WOOD, sides="fblr")
    m.box(-0.46, -0.28, 0.0, 0.06, 0.37, 0.46, SOIL, sides="t")
    m.blob(-0.42, -0.45, 0.08, 0.0, 0.14, LEAVES, seg=7)
    return m


def windmill():
    """a whitewashed windmill: its sails turn (box.vert), a shingled cap, a
    porch with the door, sacks of flour"""
    m = Model()
    cz = -0.06
    m.lathe(0, cz, [(0.3, 0.0), (0.27, 0.35), (0.235, 0.7), (0.21, 0.92)], 12, PLASTER)
    m.lathe(0, cz, [(0.235, 0.9), (0.235, 0.95)], 12, WOOD)
    m.lathe(0, cz, [(0.235, 0.95), (0.2, 1.06), (0.12, 1.15), (0.0, 1.19)], 12, SHINGLE)
    m.lathe(0, cz, [(0.3, 0.0), (0.305, 0.06)], 12, STONE)
    # the porch and the door, with the symbol
    m.box(-0.13, 0.13, 0.0, 0.36, 0.14, 0.27, WOOD, sides="lr")
    m.face([(-0.15, 0.36, 0.29), (0.15, 0.36, 0.29), (0.0, 0.46, 0.29)], WOOD, out=(0, 0, 1))
    m.face([(-0.15, 0.36, 0.29), (0.0, 0.46, 0.29), (0.0, 0.46, 0.1), (-0.15, 0.36, 0.1)], SHINGLE, out=(-0.5, 1, 0))
    m.face([(0.15, 0.36, 0.29), (0.15, 0.36, 0.1), (0.0, 0.46, 0.1), (0.0, 0.46, 0.29)], SHINGLE, out=(0.5, 1, 0))
    m.rect(-0.13, 0.13, 0.0, 0.36, 0.27, WOOD)
    m.arch(0, 0.0, 0.274, 0.21, 0.33, symbol=(0.3, 0.2))
    # a little window up the tower
    zw = cz + 0.24
    m.face([(-0.05, 0.56, zw), (0.05, 0.56, zw), (0.05, 0.68, zw - 0.006), (-0.05, 0.68, zw - 0.006)], WINDOW, ab=[(0, 0), (1, 0), (1, 1), (0, 1)], out=(0, 0, 1))
    # the hub, and four sails round it: a stock, the lattice beside it
    hy, hz = 1.0, 0.2
    m.cylinder_z(0, hy, cz + 0.15, hz + 0.03, 0.035, IRON, seg=8)
    for k in range(4):
        a = TAU * k / 4 + math.pi / 4
        d = (math.cos(a), math.sin(a), 0)
        s = (-d[1], d[0], 0)
        p0 = (0.04 * d[0], hy + 0.04 * d[1], hz + 0.035)
        p1 = (0.5 * d[0], hy + 0.5 * d[1], hz + 0.035)
        m.beam(p0, p1, 0.012, SAILWOOD)
        c = [add((0, hy, hz + 0.03), add(mul(d, r), mul(s, w))) for r, w in ((0.1, 0.015), (0.48, 0.015), (0.48, 0.13), (0.1, 0.13))]
        m.face(c, SAIL, ab=[(0, 0), (1, 0), (1, 1), (0, 1)], out=(0, 0, 1))
    # sacks by the door, a bush
    m.blob(0.25, 0.3, 0.07, 0.0, 0.14, CREAM, seg=7, rings=3)
    m.blob(0.36, 0.25, 0.06, 0.0, 0.12, CREAM, seg=7, rings=3)
    m.blob(-0.32, 0.3, 0.1, 0.0, 0.16, LEAVES, seg=8)
    m.blob(0.38, -0.38, 0.09, 0.0, 0.14, LEAVES, seg=7)
    return m


def glasshouse():
    """a glasshouse on a brick base, plants inside (box.frag), its door in the
    file's colour, pots by the door, a water butt"""
    m = Model()
    X0, X1, Z0, Z1 = -0.42, 0.42, -0.3, 0.24
    m.box(X0, X1, 0, 0.1, Z0, Z1, BRICK, sides="fblr")
    m.box(X0, X1, 0.1, 0.42, Z0, Z1, GLASS, sides="fblr")
    zm = (Z0 + Z1) / 2
    m.face([(X0, 0.42, Z1), (X1, 0.42, Z1), (X1, 0.7, zm), (X0, 0.7, zm)], GLASS, out=(0, 1, 1))
    m.face([(X1, 0.42, Z0), (X0, 0.42, Z0), (X0, 0.7, zm), (X1, 0.7, zm)], GLASS, out=(0, 1, -1))
    for x, o in ((X1, 1), (X0, -1)):
        m.face([(x, 0.42, Z1), (x, 0.7, zm), (x, 0.42, Z0)], GLASS, out=(o, 0, 0))
    m.box(X0 - 0.01, X1 + 0.01, 0.69, 0.725, zm - 0.015, zm + 0.015, TRIM)
    m.box(X0 - 0.005, X1 + 0.005, 0.1, 0.12, Z0 - 0.005, Z1 + 0.005, TRIM, sides="fblrt")
    for x in (X0, X1):
        for z in (Z0, Z1):
            m.box(x - 0.012, x + 0.012, 0.1, 0.42, z - 0.012, z + 0.012, TRIM, sides="fblr")
    # the door
    m.rect(-0.125, 0.125, 0.0, 0.4, Z1 + 0.004, TRIM)
    m.rect(-0.105, 0.105, 0.0, 0.38, Z1 + 0.008, symbol=False, mat=DOOR)
    m.rect(-0.105, 0.105, 0.1, 0.31, Z1 + 0.011, symbol=True)
    # pots of herbs, a water butt
    for x in (-0.3, 0.3):
        m.lathe(x, 0.37, [(0.045, 0.0), (0.06, 0.08)], 8, BRICK)
        m.cap(x, 0.37, 0.06, 0.08, 8, SOIL)
        m.blob(x, 0.37, 0.065, 0.07, 0.1, LEAVES, seg=7, rings=3)
    m.lathe(0.42, -0.4, [(0.07, 0.0), (0.078, 0.09), (0.07, 0.18)], 9, WOOD)
    m.cap(0.42, -0.4, 0.07, 0.18, 9, DARK)
    m.blob(-0.42, -0.4, 0.08, 0.0, 0.13, LEAVES, seg=7)
    return m


def hall():
    """a village hall: a slate roof, a bell in a little turret on the ridge,
    the symbol in a round window over the double doors, a lamp by the path"""
    m = Model()
    X0, X1, Z0, Z1, H = -0.32, 0.32, -0.38, 0.2, 0.46
    m.box(X0, X1, 0, H, Z0, Z1, PLASTER, sides="blr")
    gab = [(X0, 0), (X1, 0), (X1, H), (0, H + 0.33), (X0, H)]
    m.face([(x, y, Z1) for x, y in gab], PLASTER, out=(0, 0, 1))
    m.face([(x, y, Z0) for x, y in gab], PLASTER, out=(0, 0, -1))
    m.box(X0 - 0.01, X1 + 0.01, 0, 0.07, Z0 - 0.01, Z1 + 0.01, STONE, sides="fblrt")
    # the roof: two slopes, ridge front to back, overhanging
    ze0, ze1 = Z0 - 0.06, Z1 + 0.06
    for sgn in (-1, 1):
        a, b = (sgn * 0.41, H - 0.06), (0.0, H + 0.37)
        o = norm((sgn * (b[1] - a[1]), abs(b[0] - a[0]), 0))
        m.face([(a[0], a[1], ze1), (b[0], b[1], ze1), (b[0], b[1], ze0), (a[0], a[1], ze0)], SLATE, ab=[(0, 0), (1, 0), (1, 1), (0, 1)], out=o)
        for z, oz in ((ze1, 1), (ze0, -1)):
            m.face([(a[0], a[1], z), (b[0], b[1], z), (b[0], b[1] - 0.04, z), (a[0], a[1] - 0.04, z)], WOOD, out=(0, 0, oz))
    # the bell turret on the ridge, near the front
    tz, ty = 0.02, H + 0.3
    for x in (-0.06, 0.06):
        for z in (tz - 0.06, tz + 0.06):
            m.post(x, z, ty, ty + 0.16, 0.012, TRIM)
    m.box(-0.07, 0.07, ty, ty + 0.03, tz - 0.07, tz + 0.07, TRIM, sides="fblrt")
    m.lathe(0, tz, [(0.03, ty + 0.05), (0.045, ty + 0.1), (0.022, ty + 0.14), (0.0, ty + 0.145)], 8, GOLD)
    apex = (0, ty + 0.29, tz)
    sq = [(-0.085, ty + 0.16, tz + 0.085), (0.085, ty + 0.16, tz + 0.085), (0.085, ty + 0.16, tz - 0.085), (-0.085, ty + 0.16, tz - 0.085)]
    for k in range(4):
        a, b = sq[k], sq[(k + 1) % 4]
        mid = mul(add(a, b), 0.5)
        m.face([a, b, apex], SLATE, out=norm((mid[0], 0.6, mid[2] - tz)))
    m.lathe(0, tz, [(0.008, ty + 0.29), (0.008, ty + 0.35)], 5, IRON)
    # the double doors, the round window over them with the symbol
    m.arch(0, 0.0, Z1 + 0.004, 0.27, 0.37, WOOD)
    m.arch(0, 0.0, Z1 + 0.008, 0.23, 0.35, DOOR)
    m.rect(-0.004, 0.004, 0.0, 0.33, Z1 + 0.012, IRON)
    m.annulus((0, 0.575, Z1 + 0.004), (1, 0, 0), (0, 1, 0), 0.105, 0.135, 18, TRIM)
    m.disc((0, 0.575, Z1 + 0.008), (1, 0, 0), (0, 1, 0), 0.107, 20, symbol=True)
    # tall windows down the sides
    for z in (-0.26, -0.06):
        for x, o in ((X1 + 0.005, 1), (X0 - 0.005, -1)):
            pts = [(x, 0.14, z - 0.05), (x, 0.14, z + 0.05), (x, 0.3, z + 0.05)] + \
                  [(x, 0.3 + 0.05 * math.sin(math.pi * k / 6), z + 0.05 * math.cos(math.pi * k / 6)) for k in range(1, 6)] + [(x, 0.3, z - 0.05)]
            ab = [(0.5 + (p[2] - z) / 0.1, (p[1] - 0.14) / 0.21) for p in pts]
            m.face(pts, WINDOW, ab=ab, out=(o, 0, 0))
    # a lamp post by the path, flowers, a bench
    m.post(0.34, 0.36, 0.0, 0.42, 0.014, IRON)
    m.box(0.31, 0.37, 0.42, 0.5, 0.33, 0.39, WINDOW, sides="fblr")
    m.face([(0.3, 0.5, 0.4), (0.38, 0.5, 0.4), (0.34, 0.55, 0.36)], IRON, out=(0, 0.5, 1))
    m.face([(0.38, 0.5, 0.4), (0.38, 0.5, 0.32), (0.34, 0.55, 0.36)], IRON, out=(1, 0.5, 0))
    m.face([(0.3, 0.5, 0.32), (0.3, 0.5, 0.4), (0.34, 0.55, 0.36)], IRON, out=(-1, 0.5, 0))
    m.box(-0.42, -0.22, 0.09, 0.115, 0.33, 0.41, WOOD, sides="flrt")
    m.box(-0.42, -0.22, 0.115, 0.2, 0.395, 0.41, WOOD, sides="ft")
    for x in (-0.41, -0.23):
        m.box(x - 0.01, x + 0.01, 0, 0.09, 0.34, 0.4, IRON, sides="flr")
    m.blob(0.22, 0.3, 0.07, 0.0, 0.06, FLOWERS, seg=7, rings=2)
    m.blob(-0.42, -0.44, 0.07, 0.0, 0.13, LEAVES, seg=7)
    return m


def tent():
    """a festival tent striped in the file's colour, a scalloped valance, a
    pennant flying from the top, the symbol on a board on its easel out front"""
    m = Model()
    cz, R = -0.08, 0.4
    m.lathe(0, cz, [(R, 0.0), (R, 0.3)], 16, CANVAS, stripes=True)
    prof = [(R + 0.03, 0.3)] + [(R * (1 - k / 6) ** 1.25 + 0.03 * (1 - k / 6), 0.3 + 0.6 * (k / 6) ** 0.85) for k in range(1, 7)]
    prof[-1] = (0.0, 0.92)
    m.lathe(0, cz, prof, 16, CANVAS, stripes=True)
    # the valance: a band round the roof's edge, scalloped (box.frag)
    m.lathe(0, cz, [(R + 0.032, 0.22), (R + 0.032, 0.305)], 32, VALANCE, stripes=True)
    # the doorway: a dark triangle on the canvas, its flaps tied back
    n = 6
    for k in range(n):
        xa, xb = -0.11 + 0.22 * k / n, -0.11 + 0.22 * (k + 1) / n
        za, zb = cz + math.sqrt(R * R - xa * xa) + 0.004, cz + math.sqrt(R * R - xb * xb) + 0.004
        ha, hb = 0.29 * (1 - abs(xa) / 0.11), 0.29 * (1 - abs(xb) / 0.11)
        m.face([(xa, 0, za), (xb, 0, zb), (xb, hb, zb), (xa, ha, za)], DARK, out=(0, 0, 1))
    # the pole and the pennant
    m.lathe(0, cz, [(0.012, 0.9), (0.012, 1.15)], 5, IRON)
    m.sphere(0, 1.16, cz, 0.022, GOLD, seg=6, rings=2)
    m.face([(0.012, 1.13, cz), (0.012, 1.03, cz), (0.2, 1.085, cz)], FLAG, ab=[(0, 1), (0, 0), (1, 0.5)], out=(0, 0, 1))
    # the easel and its board, the symbol on it
    bx, bz = -0.3, 0.42
    tilt = 0.06
    m.face([(bx - 0.14, 0.1, bz), (bx + 0.14, 0.1, bz), (bx + 0.14, 0.38, bz - tilt), (bx - 0.14, 0.38, bz - tilt)], WOOD, out=(0, 0.2, 1))
    m.face([(bx - 0.12, 0.12, bz + 0.004), (bx + 0.12, 0.12, bz + 0.004), (bx + 0.12, 0.36, bz - tilt + 0.004), (bx - 0.12, 0.36, bz - tilt + 0.004)],
           uv=[(0, 1), (1, 1), (1, 0), (0, 0)], out=(0, 0.2, 1))
    for x in (bx - 0.12, bx + 0.12):
        m.beam((x, 0.0, bz + 0.02), (x, 0.4, bz - tilt - 0.005), 0.01, WOOD)
    m.beam((bx, 0.0, bz - 0.12), (bx, 0.4, bz - tilt - 0.01), 0.01, WOOD)
    # lanterns either side of the door, and bushes
    for x in (-0.16, 0.16):
        z = cz + math.sqrt(R * R - x * x) + 0.05
        m.post(x, z, 0.0, 0.3, 0.01, WOOD)
        m.box(x - 0.025, x + 0.025, 0.3, 0.36, z - 0.025, z + 0.025, WINDOW, sides="fblrt")
    m.blob(0.38, 0.38, 0.09, 0.0, 0.15, LEAVES, seg=8)
    m.blob(0.4, -0.42, 0.08, 0.0, 0.12, LEAVES, seg=7)
    return m


def shed():
    """a plank shed with a lean-to roof, the door in the file's colour, a
    window, firewood stacked against its side, a water butt"""
    m = Model()
    X0, X1, Z0, Z1 = -0.33, 0.2, -0.3, 0.16
    yf, yb = 0.5, 0.38
    m.box(X0, X1, 0, yf, Z1 - 0.001, Z1, WOOD, sides="f")
    m.box(X0, X1, 0, yb, Z0, Z0 + 0.001, WOOD, sides="b")
    for x, o in ((X1, 1), (X0, -1)):
        m.face([(x, 0, Z1), (x, yf, Z1), (x, yb, Z0), (x, 0, Z0)], WOOD, out=(o, 0, 0))
    # the roof: one slope, overhanging, its edge
    r = [(X0 - 0.05, yf + 0.03, Z1 + 0.08), (X1 + 0.05, yf + 0.03, Z1 + 0.08), (X1 + 0.05, yb + 0.03, Z0 - 0.06), (X0 - 0.05, yb + 0.03, Z0 - 0.06)]
    m.face(r, SHINGLE, ab=[(0, 0), (0, 1), (1, 1), (1, 0)], out=(0, 1, 0.3))
    m.face([r[0], r[1], add(r[1], (0, -0.035, 0)), add(r[0], (0, -0.035, 0))], WOOD, out=(0, 0, 1))
    m.face([r[1], r[2], add(r[2], (0, -0.035, 0)), add(r[1], (0, -0.035, 0))], WOOD, out=(1, 0, 0))
    m.face([r[3], r[0], add(r[0], (0, -0.035, 0)), add(r[3], (0, -0.035, 0))], WOOD, out=(-1, 0, 0))
    # the door, with the symbol; a window
    m.rect(-0.25, 0.0, 0.0, 0.43, Z1 + 0.003, TRIM)
    m.rect(-0.23, -0.02, 0.0, 0.41, Z1 + 0.006, DOOR)
    m.rect(-0.23, -0.02, 0.12, 0.33, Z1 + 0.009, symbol=True)
    window(m, 0.1, 0.3, Z1 + 0.003, 0.11, 0.11)
    # firewood against the side, its log ends showing
    for row, n in ((0, 3), (1, 2), (2, 1)):
        for k in range(n):
            x = 0.27 + 0.085 * k + 0.0425 * row
            m.cylinder_z(x, 0.04 + 0.072 * row, -0.26, 0.12, 0.042, BARK, seg=7, end_mat=LOG)
    # a water butt, a bush, flowers, stepping stones to the door
    m.lathe(-0.42, -0.38, [(0.065, 0.0), (0.072, 0.09), (0.065, 0.17)], 9, WOOD)
    m.cap(-0.42, -0.38, 0.065, 0.17, 9, DARK)
    m.blob(0.36, 0.36, 0.1, 0.0, 0.15, LEAVES, seg=8)
    m.blob(-0.38, 0.3, 0.08, 0.0, 0.06, FLOWERS, seg=7, rings=2)
    stepping_stones(m, Z1 + 0.07, 0.46, x=-0.125, n=3)
    return m


# ---- the villagers who carry copies and moves -----------------------------------------
# They face +z and stand from y = 0 to about 1. box.vert swings what's below the
# hips (y < 0.35) from the hip, each leg opposite the other, and a figure at the
# back (z < -0.15) out of step with the one in front.

def villager(m, ox, oz, s=1.0, lean=0.0, hat="straw"):
    """a villager at (ox, oz), s their size: boots, legs, a smock, arms, a
    round head, hair, a hat"""
    def P(x, y, z):
        # leaning forward from the hips
        if y > 0.35 * s and lean:
            d = y - 0.35 * s
            z += d * lean
        return (ox + x, y, oz + z)
    hip = 0.35 * s
    for x in (-0.055 * s, 0.055 * s):
        m.box(ox + x - 0.035 * s, ox + x + 0.035 * s, 0.0, 0.05 * s, oz - 0.04 * s, oz + 0.06 * s, BOOT)
        m.box(ox + x - 0.032 * s, ox + x + 0.032 * s, 0.05 * s, hip - 0.01 * s, oz - 0.03 * s, oz + 0.03 * s, TROUSERS, sides="fblr")
    # the smock: a rounded body, from the hips up
    body = [(0.105, 0.34), (0.125, 0.42), (0.12, 0.55), (0.1, 0.64), (0.05, 0.67)]
    mm = Model()
    mm.lathe(0, 0, [(r * s, y * s) for r, y in body], 9, SHIRT, sz=0.8)
    _merge(m, mm, lambda p: P(p[0], p[1], p[2]))
    # arms, hanging forward a little
    for sx in (-1, 1):
        a = P(sx * 0.125 * s, 0.62 * s, 0.0)
        b = P(sx * 0.14 * s, 0.42 * s, 0.05 * s)
        m.beam(a, b, 0.028 * s, SHIRT)
        m.sphere(b[0], b[1] - 0.01 * s, b[2], 0.032 * s, SKIN, seg=6, rings=2)
    hx, hy, hz = P(0, 0.76 * s, 0.0)
    m.sphere(hx, hy, hz, 0.095 * s, SKIN, seg=9, rings=3)
    m.sphere(hx, hy + 0.012 * s, hz - 0.012 * s, 0.1 * s, HAIR, seg=9, rings=3, top_only=True)
    if hat == "straw":
        m.lathe(hx, hz, [(0.17 * s, hy + 0.06 * s), (0.08 * s, hy + 0.08 * s), (0.075 * s, hy + 0.15 * s)], 10, STRAW)
        m.cap(hx, hz, 0.075 * s, hy + 0.15 * s, 10, STRAW)
    elif hat == "cap":
        m.lathe(hx, hz, [(0.105 * s, hy + 0.03 * s), (0.1 * s, hy + 0.1 * s)], 10, CAP)
        m.cap(hx, hz, 0.1 * s, hy + 0.1 * s, 10, CAP)
        m.face([(hx - 0.07 * s, hy + 0.04 * s, hz + 0.09 * s), (hx + 0.07 * s, hy + 0.04 * s, hz + 0.09 * s),
                (hx + 0.07 * s, hy + 0.05 * s, hz + 0.17 * s), (hx - 0.07 * s, hy + 0.05 * s, hz + 0.17 * s)], CAP, out=(0, 1, 0))
    return P


def _merge(m, other, f):
    """add another model's faces to m, each corner moved by f"""
    vo, to, no = len(m.v), len(m.vt), len(m.vn)
    m.v += [f(p) for p in other.v]
    m.vt += other.vt
    m.vn += other.vn
    for face in other.f:
        parts = []
        for c in face.split():
            ids = c.split("/")
            v = int(ids[0]) + vo
            t = int(ids[1]) + to if len(ids) > 1 and ids[1] else ""
            n = int(ids[2]) + no if len(ids) > 2 else None
            parts.append(f"{v}/{t}/{n}" if n is not None else f"{v}/{t}")
        m.f.append(" ".join(parts))


def carrier_copy():
    """a villager with a laden basket on their back"""
    m = Model()
    P = villager(m, 0, 0.04, 1.0)
    m.lathe(0, -0.15, [(0.1, 0.42), (0.115, 0.6), (0.12, 0.7)], 10, WICKER)
    m.cap(0, -0.15, 0.12, 0.7, 10, DARK)
    m.sphere(-0.03, 0.72, -0.15, 0.06, CREAM, seg=7, rings=3)
    m.sphere(0.05, 0.71, -0.13, 0.035, APPLE, seg=6, rings=2)
    m.sphere(0.03, 0.72, -0.2, 0.035, APPLE, seg=6, rings=2)
    for x in (-0.08, 0.08):
        m.beam((x, 0.64, 0.0), (x, 0.66, -0.07), 0.008, WOOD)
    return m


def carrier_move():
    """two villagers bearing a chest between them on poles"""
    m = Model()
    villager(m, 0, 0.3, 0.78)
    villager(m, 0, -0.3, 0.78, hat="cap")
    for x in (-0.13, 0.13):
        m.beam((x, 0.42, 0.42), (x, 0.42, -0.42), 0.013, WOOD)
    m.box(-0.12, 0.12, 0.38, 0.55, -0.15, 0.15, CHEST)
    m.box(-0.125, 0.125, 0.55, 0.6, -0.155, 0.155, CHEST)
    for z in (-0.09, 0.09):
        m.box(-0.126, 0.126, 0.38, 0.605, z - 0.012, z + 0.012, IRON, sides="lrt")
    return m


def carrier_download():
    """a runner with the post: a satchel, a parcel under the arm, a cap"""
    m = Model()
    P = villager(m, 0, 0.0, 1.0, lean=0.35, hat="cap")
    a = P(0.13, 0.5, 0.02)
    m.box(a[0], a[0] + 0.07, a[1] - 0.12, a[1] + 0.02, a[2] - 0.08, a[2] + 0.08, WICKER)
    b = P(-0.16, 0.5, 0.06)
    m.box(b[0] - 0.05, b[0] + 0.03, b[1] - 0.05, b[1] + 0.06, b[2] - 0.07, b[2] + 0.07, CREAM)
    m.beam(P(-0.1, 0.65, 0.04), P(0.12, 0.48, 0.03), 0.01, WOOD)
    return m


# ---- scenery: scattered over the meadow by Atlas, never on anything ----------------------

def trunk(m, h, r0, r1, lean=(0.0, 0.0)):
    """a trunk flaring into its roots"""
    m.lathe(lean[0] * 0, 0, [(r0 * 1.5, 0.0), (r0 * 1.1, 0.05), (r0, 0.12), (r1, h)], 7, BARK)


def canopy(m, balls, seg=9, rings=3):
    for cx, cy, cz, r, sy in balls:
        m.sphere(cx, cy, cz, r, LEAVES, seg=seg, rings=rings, sy=sy)


def oak():
    """a broad, bushy oak: a short stout trunk, boughs, a wide crown of leafy clumps"""
    m = Model()
    trunk(m, 0.46, 0.095, 0.065)
    m.beam((0.0, 0.32, 0.0), (-0.22, 0.5, 0.06), 0.03, BARK)
    m.beam((0.0, 0.36, 0.0), (0.22, 0.52, -0.06), 0.028, BARK)
    m.beam((0.0, 0.38, 0.0), (0.04, 0.52, 0.22), 0.026, BARK)
    canopy(m, [(0.0, 0.70, 0.0, 0.33, 0.8), (-0.25, 0.56, 0.07, 0.22, 0.8), (0.25, 0.58, -0.06, 0.23, 0.8),
               (0.05, 0.57, 0.26, 0.21, 0.8), (-0.06, 0.60, -0.25, 0.21, 0.8), (0.18, 0.62, 0.18, 0.19, 0.8),
               (-0.2, 0.64, -0.14, 0.19, 0.8), (0.02, 0.90, 0.03, 0.22, 0.8), (-0.13, 0.82, 0.12, 0.17, 0.8)])
    return m


def appletree():
    """a little apple tree, round as a ball, red apples in its leaves"""
    m = Model()
    trunk(m, 0.34, 0.06, 0.045)
    canopy(m, [(0.0, 0.56, 0.0, 0.29, 0.9), (-0.15, 0.55, 0.08, 0.18, 0.9), (0.15, 0.57, -0.06, 0.19, 0.9)], seg=10)
    rnd = [0.13, 0.71, 0.42, 0.93, 0.27, 0.58, 0.84, 0.06, 0.49, 0.36, 0.77, 0.19]
    for k, f in enumerate(rnd):
        a = TAU * (k / len(rnd) + 0.05 * f)
        el = -0.35 + 0.8 * rnd[(k + 5) % len(rnd)]
        r = 0.27
        r = 0.29
        x, y, z = r * math.cos(el) * math.sin(a), 0.56 + r * 0.9 * math.sin(el), r * math.cos(el) * math.cos(a)
        m.sphere(x * 1.02, y, z * 1.02, 0.03, APPLE, seg=5, rings=2)
    return m


def bush():
    """a round bush in three clumps"""
    m = Model()
    m.blob(0.0, 0.0, 0.34, 0.0, 0.52, LEAVES, seg=10, rings=4)
    m.blob(-0.24, 0.12, 0.22, 0.0, 0.34, LEAVES, seg=8, rings=3)
    m.blob(0.25, -0.1, 0.22, 0.0, 0.32, LEAVES, seg=8, rings=3)
    return m


def hill():
    """a rolling hill: low, long, smooth, grassed like the meadow it rises from"""
    m = Model()
    prof = []
    for i in range(12):
        r = 0.5 * (1 - i / 11)
        prof.append((r, 0.13 * (1 + math.cos(math.pi * r / 0.5)) / 2))
    m.lathe(0.0, 0.0, prof, 30, HILL, sz=0.66)
    return m


def rocks():
    """a few boulders, half sunk"""
    m = Model()
    for cx, cz, r, sy in ((0.0, 0.0, 0.3, 0.75), (-0.27, 0.18, 0.18, 0.7), (0.24, 0.2, 0.14, 0.8), (0.2, -0.24, 0.12, 0.7)):
        m.sphere(cx, r * 0.15, cz, r, STONE, seg=7, rings=3, sy=sy)
    return m


def pond():
    """a pond: still water in a ring of stones, lily pads, reeds at one end"""
    m = Model()
    m.lathe(0.0, 0.0, [(0.43, 0.012), (0.3, 0.012), (0.0, 0.012)], 24, WATER, sz=0.72)
    for k in range(20):
        a = TAU * k / 20
        r = 0.045 + 0.02 * ((k * 7) % 5) / 4
        m.sphere(0.45 * math.sin(a), 0.0, 0.45 * 0.72 * math.cos(a), r, STONE, seg=5, rings=2, sy=0.7)
    for x, z, r in ((0.1, 0.05, 0.045), (0.16, -0.06, 0.035), (-0.05, 0.12, 0.04), (0.02, -0.1, 0.03)):
        m.lathe(x, z, [(r, 0.016), (0.0, 0.016)], 7, LEAVES)
    for k in range(9):
        x = -0.36 + 0.05 * ((k * 3) % 4)
        z = -0.12 + 0.03 * k
        m.beam((x, 0.0, z), (x + 0.01 * (k % 3 - 1), 0.14 + 0.03 * (k % 3), z), 0.006, LEAVES)
    return m


def sheep():
    """a sheep, woolly, grazing"""
    m = Model()
    for x in (-0.11, 0.11):
        for z in (-0.18, 0.16):
            m.post(x, z, 0.0, 0.26, 0.03, DARK)
    m.lathe(0.0, 0.0, [(0.0001, 0.18), (0.2, 0.22), (0.26, 0.34), (0.24, 0.46), (0.15, 0.53), (0.0, 0.55)], 10, WOOL, sz=1.45)
    m.sphere(0.0, 0.36, 0.38, 0.09, DARK, seg=7, rings=3, sy=1.25)
    for x in (-0.07, 0.07):
        m.beam((0.0, 0.41, 0.36), (x * 2.0, 0.42, 0.33), 0.018, DARK)
    m.sphere(0.0, 0.48, 0.3, 0.08, WOOL, seg=6, rings=2)
    return m


def bridge():
    """a humpbacked stone bridge: its lane along z, up over an arch and down;
    the lane under it runs along x, through the arch. Parapets either side."""
    m = Model()
    Hd, Ha, A, P, T = 0.62, 0.38, 0.25, 0.5, 0.2           # deck top, arch top, arch half-width, half-width, parapet
    N = 24
    zs = [-0.5 + k / N for k in range(N + 1)]
    def deck(z):                                          # the lane's height along the bridge
        return Hd * math.cos(math.pi * z) ** 0.7 if abs(z) < 0.5 else 0.0
    def arch(z):                                          # the arch's underside
        return Ha * math.sqrt(max(1 - (z / A) ** 2, 0.0)) if abs(z) < A else 0.0
    W = 0.4                                               # the lane's half-width, inside the parapets
    for a, b in zip(zs, zs[1:]):
        # the lane over it: flagstones
        m.face([(-W, deck(a), a), (W, deck(a), a), (W, deck(b), b), (-W, deck(b), b)], ASHLAR, out=(0, 1, 0))
        # each side's wall, down to the ground or the arch, and the parapet on it
        for x, o in ((P, 1), (-P, -1)):
            m.face([(x, arch(a), a), (x, arch(b), b), (x, deck(b) + T, b), (x, deck(a) + T, a)], ASHLAR, out=(o, 0, 0))
            xi = W * o
            m.face([(xi, deck(a), a), (xi, deck(b), b), (xi, deck(b) + T, b), (xi, deck(a) + T, a)], ASHLAR, out=(-o, 0, 0))
            m.face([(xi, deck(a) + T, a), (x, deck(a) + T, a), (x, deck(b) + T, b), (xi, deck(b) + T, b)], ASHLAR, out=(0, 1, 0))
        # the arch's underside, the width of the bridge
        if abs(a) < A and abs(b) < A or (abs(a) <= A and abs(b) <= A):
            m.face([(-P, arch(a), a), (P, arch(a), a), (P, arch(b), b), (-P, arch(b), b)], ASHLAR, out=(0, -1, 0))
    # the parapets' ends
    for z, o in ((-0.5, -1), (0.5, 1)):
        for x0, x1 in ((W, P), (-P, -W)):
            m.face([(x0, 0, z), (x1, 0, z), (x1, T, z), (x0, T, z)], ASHLAR, out=(0, 0, o))
    return m


SCENERY = [
    ("oak", oak, "an oak"),
    ("appletree", appletree, "an apple tree"),
    ("bush", bush, "a bush"),
    ("hill", hill, "a rolling hill"),
    ("rocks", rocks, "boulders"),
    ("pond", pond, "a pond"),
    ("sheep", sheep, "a sheep"),
    ("bridge", bridge, "a stone bridge where two lanes cross"),
]

BUILDINGS = [
    ("burrow", burrow, "a home dug into a grassy hill"),
    ("cottage", cottage, "a thatched cottage"),
    ("barn", barn, "a barn"),
    ("windmill", windmill, "a windmill"),
    ("glasshouse", glasshouse, "a glasshouse"),
    ("hall", hall, "a village hall with its bell"),
    ("tent", tent, "a festival tent"),
    ("shed", shed, "a garden shed"),
]
CARRIERS = [
    ("basket", carrier_copy, "a villager carrying a basket"),
    ("chest", carrier_move, "two villagers bearing a chest"),
    ("post", carrier_download, "a runner with the post"),
]

if __name__ == "__main__":
    for name, make, about in BUILDINGS:
        m = make()
        n = m.write(os.path.join(OUT, name + ".obj"), about)
        print(f"{name}: {n} faces, {len(m.v)} corners")
    for name, make, about in CARRIERS:
        m = make()
        n = m.write(os.path.join(OUT, "carriers", name + ".obj"), about)
        print(f"carriers/{name}: {n} faces")
    for name, make, about in SCENERY:
        m = make()
        n = m.write(os.path.join(OUT, "scenery", name + ".obj"), about)
        print(f"scenery/{name}: {n} faces")
