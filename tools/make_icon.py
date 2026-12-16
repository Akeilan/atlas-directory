"""make_icon.py [OUT]: Atlas's icon (default icons/atlas.svg).

Atlas icon: a crop circle drawn from Atlas's own Radial layout, seen from above.
The computer in the middle; its places on the first ring, a lane out to each;
each place's road out to a half-ring of its own, round it, and out to its
folders on the next ring; a thin outer ring. Standing crop in rows, the pattern
laid flat (lighter, with the swirl of the lay)."""
import math, sys
C = 64.0
def pt(r, a):            # angle 0 at the back (top), clockwise, as in radial.c
    return C + r * math.sin(a), C - r * math.cos(a)

def icon(field_hi, field_lo, row, lay, lay_line, rim, glow):
    o = []
    o.append(f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 128 128" width="128" height="128">
 <defs>
  <linearGradient id="bg" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="{field_hi}"/><stop offset="1" stop-color="{field_lo}"/></linearGradient>
  <linearGradient id="sheen" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#fff" stop-opacity=".14"/><stop offset=".5" stop-color="#fff" stop-opacity="0"/></linearGradient>
  <clipPath id="tile"><rect x="6" y="6" width="116" height="116" rx="28"/></clipPath>
  <filter id="glow" x="-20%" y="-20%" width="140%" height="140%"><feGaussianBlur stdDeviation="{glow}" result="b"/><feMerge><feMergeNode in="b"/><feMergeNode in="SourceGraphic"/></feMerge></filter>
 </defs>
 <rect x="6" y="6" width="116" height="116" rx="28" fill="url(#bg)"/>
 <g clip-path="url(#tile)" stroke="{row}" stroke-width="1.1" opacity=".55">''')
    for k in range(-130, 140, 5):                       # the crop's rows, slightly diagonal
        o.append(f'  <line x1="{k}" y1="0" x2="{k+40}" y2="128"/>')
    o.append(' </g>')
    lanes, discs, rings = [], [], []
    rings.append((53, 1.6))                              # the outer ring
    discs.append((C, C, 10.5))                           # the computer
    places = [0.0, 2*math.pi/3, 4*math.pi/3]
    kids = {0: [-0.42, 0, 0.42], 1: [-0.3, 0.3], 2: [-0.42, 0, 0.42]}
    for i, a in enumerate(places):
        x, y = pt(22, a); discs.append((x, y, 5.2))
        lanes.append(f'M{pt(10,a)[0]:.2f} {pt(10,a)[1]:.2f}L{x:.2f} {y:.2f}')
        ks = kids[i]; r_mid, r_kid = 31.5, 40
        mx, my = pt(r_mid, a)
        lanes.append(f'M{pt(22+5.2,a)[0]:.2f} {pt(22+5.2,a)[1]:.2f}L{mx:.2f} {my:.2f}')
        a0, a1 = a + ks[0], a + ks[-1]
        sx, sy = pt(r_mid, a0); ex, ey = pt(r_mid, a1)
        lanes.append(f'M{sx:.2f} {sy:.2f}A{r_mid} {r_mid} 0 0 1 {ex:.2f} {ey:.2f}')
        for d in ks:
            kx, ky = pt(r_kid, a + d); discs.append((kx, ky, 3.4))
            lanes.append(f'M{pt(r_mid,a+d)[0]:.2f} {pt(r_mid,a+d)[1]:.2f}L{kx:.2f} {ky:.2f}')
        for d in ks[::2]:                                # a grandchild ring's first dots
            gx, gy = pt(47.5, a + d); discs.append((gx, gy, 1.7))
            lanes.append(f'M{pt(40+3.4,a+d)[0]:.2f} {pt(40+3.4,a+d)[1]:.2f}L{gx:.2f} {gy:.2f}')
    o.append(f' <g filter="url(#glow)">')
    o.append(f'  <g fill="none" stroke="{lay}" stroke-linecap="round">')
    for r, w in rings: o.append(f'   <circle cx="{C}" cy="{C}" r="{r}" stroke-width="{w}"/>')
    o.append(f'   <path d="{" ".join(lanes)}" stroke-width="2.3"/>')
    o.append('  </g>')
    o.append(f'  <g fill="{lay}">')
    for x, y, r in discs: o.append(f'   <circle cx="{x:.2f}" cy="{y:.2f}" r="{r}"/>')
    o.append('  </g>')
    o.append(' </g>')
    o.append(f' <g fill="none" stroke="{lay_line}" stroke-width=".7" opacity=".6">')   # the lay's swirl
    for x, y, r in discs:
        if r >= 5:
            rr = r - 1.6
            while rr > 1: o.append(f'  <circle cx="{x:.2f}" cy="{y:.2f}" r="{rr:.2f}"/>'); rr -= 2.0
    o.append(' </g>')
    o.append(' <rect x="6" y="6" width="116" height="116" rx="28" fill="url(#sheen)"/>')
    o.append(f' <rect x="7" y="7" width="114" height="114" rx="27" fill="none" stroke="{rim}" stroke-opacity=".45" stroke-width="2"/>')
    o.append('</svg>')
    return '\n'.join(o) + '\n'

out = sys.argv[1] if len(sys.argv) > 1 else "icons/atlas.svg"
open(out, "w").write(icon("#2c2361", "#120e2c", "#3a2f7a", "#4fe3ff", "#0e2f45", "#4fe3ff", 2.2))
