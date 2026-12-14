#version 330 core
// Burrows: every building painted in the afternoon sun. Each face of a model
// says what it's made of in its texture coordinates (tools/make_buildings.py):
// thatch, stone, turf, plaster, glass, canvas... and this paints each, then
// lights it: a warm sun from the front left, a cool sky in the shade, darker
// where it meets the ground. Hard edges get a thin dark outline, as in a
// picture book; rounded things don't. The face with the symbol is the front
// door (or a sign), painted in the file's colour with the symbol in cream.
// Folders are gardens: a mown lawn, a flower border, a dry-stone wall.
// col.a: 255 a file, 128 a folder's garden, 254/127 those chosen, 253 being
// saved, 252 a drive not mounted, 251 a drive's meadow, 250 a gauge's empty
// part, 247 a villager carrying a copy (col is their pose then).
in vec3 wpos; in vec3 lpos; in vec3 vn; in vec4 col; flat in uint id; in vec3 sz; flat in int layer;
in vec2 suv; in float edge; in float hgt; in vec3 ln; uniform int mesh;
uniform sampler2DArray tiles; uniform uint hover; uniform uint focus; uniform float t; out vec4 o;
uniform vec3 eye; uniform vec2 fogd; float fog(vec3 w){ return clamp((length(w-eye)-fogd.x)/fogd.y, 0.0, 1.0); }

const vec3 SUN = vec3(-0.43, 0.80, 0.42);          // normalised below
const vec3 SUN_C = vec3(1.00, 0.93, 0.80);
const vec3 SKY_C = vec3(0.66, 0.74, 0.90);
const vec3 CREAM_C = vec3(0.97, 0.92, 0.78);

// ---- noise -----------------------------------------------------------------------
float h1(float n){ return fract(sin(n*91.345)*47453.5453); }
float h2(vec2 p){ return fract(sin(dot(p, vec2(127.1, 311.7)))*43758.5453); }
float h3(vec3 p){ return fract(sin(dot(p, vec3(127.1, 311.7, 74.7)))*43758.5453); }
float vn2(vec2 p){ vec2 i = floor(p), f = fract(p); f = f*f*(3.0-2.0*f);
  return mix(mix(h2(i), h2(i+vec2(1,0)), f.x), mix(h2(i+vec2(0,1)), h2(i+vec2(1,1)), f.x), f.y); }
float vn3(vec3 p){ vec3 i = floor(p), f = fract(p); f = f*f*(3.0-2.0*f);
  float a = mix(mix(h3(i), h3(i+vec3(1,0,0)), f.x), mix(h3(i+vec3(0,1,0)), h3(i+vec3(1,1,0)), f.x), f.y);
  float b = mix(mix(h3(i+vec3(0,0,1)), h3(i+vec3(1,0,1)), f.x), mix(h3(i+vec3(0,1,1)), h3(i+vec3(1,1,1)), f.x), f.y);
  return mix(a, b, f.z); }
// stones and cells: (distance to the nearest middle, to the next nearest, its id)
vec3 cells(vec2 p){
  vec2 i = floor(p), f = fract(p); float d1 = 9.0, d2 = 9.0, idn = 0.0;
  for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {
    vec2 g = vec2(x, y), c = g + 0.15 + 0.7*vec2(h2(i+g), h2(i+g+17.3)) - f;
    float d = dot(c, c);
    if (d < d1) { d2 = d1; d1 = d; idn = h2(i+g+5.1); } else if (d < d2) d2 = d;
  }
  return vec3(sqrt(d1), sqrt(d2), idn); }
float aa(float d, float w){ float px = fwidth(d); return 1.0 - smoothstep(w - px, w + px, d); }   // 1 inside d < w, smooth edge

// ---- light ------------------------------------------------------------------------
vec3 lit(vec3 alb, vec3 n, float ao){
  vec3 s = normalize(SUN);
  float d = max(dot(n, s), 0.0);
  float sky = 0.5 + 0.5*n.y;
  vec3 c = alb*(SKY_C*(0.36 + 0.22*sky)*ao + SUN_C*d*0.70*mix(0.75, 1.0, ao));
  c += alb*vec3(0.16, 0.20, 0.08)*(1.0 - sky)*0.6*ao;      // light thrown up off the grass
  return c;
}
vec3 spec(vec3 n, float k){ vec3 v = normalize(eye - wpos), hv = normalize(normalize(SUN) + v);
  return SUN_C*pow(max(dot(n, hv), 0.0), 40.0)*k; }

// a point on the face, in the world's units, in the model's frame: two coordinates across the face
vec2 across_face(vec3 L, vec3 n){
  vec3 a = abs(n);
  return a.y > 0.7 ? L.xz : a.x > a.z ? vec2(L.z, L.y) : vec2(L.x, L.y);
}

// ---- what things are made of ---------------------------------------------------------
vec3 wood(vec2 fp, float seed){                     // planks across fp.x, grain along fp.y
  float u = fp.x/0.07, k = floor(u), f = fract(u);
  float grain = vn2(vec2(k*7.1 + seed, fp.y*18.0)) * 0.6 + vn2(vec2(k*3.3, fp.y*60.0))*0.4;
  vec3 c = mix(vec3(0.50, 0.32, 0.18), vec3(0.64, 0.44, 0.26), h1(k + seed*3.1));
  c *= 0.84 + 0.24*grain;
  float gap = smoothstep(0.0, 0.07, f)*smoothstep(1.0, 0.93, f);
  return c*mix(0.62, 1.0, gap);
}
vec3 stone(vec2 fp, float sc){
  vec3 k = cells(fp*sc);
  float rim = k.y - k.x;
  vec3 c = k.z < 0.25 ? vec3(0.72, 0.69, 0.62) : k.z < 0.5 ? vec3(0.64, 0.60, 0.53) : k.z < 0.75 ? vec3(0.77, 0.73, 0.64) : vec3(0.67, 0.61, 0.50);
  c *= 0.86 + 0.16*vn2(fp*sc*3.0);
  c *= 0.80 + 0.2*smoothstep(0.0, 0.35, rim);
  return mix(vec3(0.40, 0.37, 0.32), c, smoothstep(0.04, 0.12, rim));
}
vec3 flower_col(float h){
  return h < 0.2 ? vec3(0.96, 0.58, 0.68) : h < 0.4 ? vec3(0.99, 0.85, 0.32) : h < 0.6 ? vec3(0.98, 0.97, 0.93)
       : h < 0.78 ? vec3(0.66, 0.50, 0.84) : h < 0.9 ? vec3(0.90, 0.28, 0.24) : vec3(0.97, 0.62, 0.26);
}
vec3 flowers(vec3 w, float sc){                     // a bed of flowers among leaves
  vec3 leaf = mix(vec3(0.20, 0.38, 0.15), vec3(0.36, 0.56, 0.22), vn3(w*sc*0.7));
  vec3 k = cells(w.xz*sc + w.y*sc*0.6);
  float f = aa(k.x, 0.3);
  vec3 fc = flower_col(k.z);
  fc = mix(fc, vec3(0.98, 0.84, 0.30), aa(k.x, 0.09)*step(0.4, k.z));   // a yellow heart
  return mix(leaf, fc, f*step(0.18, h1(k.z*31.0)));
}
vec3 grass_turf(vec3 w, vec3 n){
  float g = vn3(w*9.0)*0.6 + vn3(w*31.0)*0.4;
  vec3 c = mix(vec3(0.33, 0.55, 0.20), vec3(0.50, 0.71, 0.29), g);
  c = mix(c, vec3(0.60, 0.72, 0.33), smoothstep(0.6, 0.9, vn3(w*2.3))*0.5);
  vec3 k = cells(w.xz*26.0 + w.y*13.0);
  float fl = aa(k.x, 0.16)*step(0.9, k.z);
  c = mix(c, k.z > 0.96 ? vec3(0.99, 0.86, 0.32) : vec3(0.98, 0.97, 0.94), fl);
  return c;
}
vec3 shingles(vec2 ab, vec2 rows, vec3 a, vec3 b){  // ab: a up the slope, b along it
  float r = ab.x*rows.x, k = floor(r), f = fract(r);
  float u = ab.y*rows.y + 0.5*mod(k, 2.0), j = floor(u), g = fract(u);
  vec3 c = mix(a, b, h2(vec2(k, j)));
  c *= 0.88 + 0.12*vn2(vec2(ab.y*90.0, ab.x*20.0));
  c *= mix(0.62, 1.0, smoothstep(0.0, 0.25, f));             // the shadow under the row above
  c *= mix(0.78, 1.0, smoothstep(0.0, 0.06, g)*smoothstep(1.0, 0.94, g));
  return c;
}
vec3 kind_paint(vec3 k){ return mix(k, vec3(1.0), 0.06); }

// the meadow, as grid.frag paints it, for hills to rise out of seamlessly
float fbm_g(vec2 p){ return vn2(p)*0.55 + vn2(p*2.03 + 7.1)*0.3 + vn2(p*4.1 + 3.3)*0.15; }
vec3 meadow_g(vec2 p){
  float pw = max(length(fwidth(p)), 1e-4);
  float e = 1.5;
  float h0 = fbm_g(p*0.03), hx = fbm_g((p + vec2(e, 0.0))*0.03), hz = fbm_g((p + vec2(0.0, e))*0.03);
  vec3 n = normalize(vec3(-(hx - h0)*9.0/e, 1.0, -(hz - h0)*9.0/e));
  float sun = clamp(0.62 + 0.55*dot(n, normalize(vec3(-0.43, 0.80, 0.42))), 0.8, 1.12);
  float big = fbm_g(p*0.07 + 3.1);
  vec3 g = mix(vec3(0.33, 0.54, 0.20), vec3(0.47, 0.68, 0.27), smoothstep(0.32, 0.68, big));
  g = mix(g, vec3(0.62, 0.68, 0.32), smoothstep(0.6, 0.85, fbm_g(p*0.045 + 9.0))*0.55);
  float near = clamp(1.0 - pw*7.0, 0.0, 1.0), close = clamp(1.0 - pw*30.0, 0.0, 1.0);
  g *= 1.0 + (vn2(p*0.9) - 0.5)*0.12*near + (vn2(p*3.1) - 0.5)*0.1*near;
  float blades = vn2(p*vec2(36.0, 7.0) + vn2(p*2.5)*3.0);
  g *= 1.0 + (blades - 0.5)*0.24*close;
  // clover
  float cl = smoothstep(0.62, 0.7, vn2(p*1.7 + 40.0))*near;
  g = mix(g, vec3(0.27, 0.50, 0.20), cl*0.45);
  // daisies and buttercups
  vec2 q = p*1.9, c = floor(q), f = fract(q) - 0.5;
  float hh = h2(c);
  if (hh > 0.8) {
    vec2 off = (vec2(h2(c + 1.3), h2(c + 2.7)) - 0.5)*0.6;
    float r = length(f - off), w = fwidth(q.x)*1.2;
    float fade = clamp(1.0 - pw*14.0, 0.0, 1.0);
    vec3 fc = hh > 0.93 ? vec3(0.99, 0.86, 0.30) : hh > 0.9 ? vec3(0.92, 0.62, 0.78) : vec3(0.99, 0.98, 0.95);
    float petals = 1.0 - smoothstep(0.1 - w, 0.1 + w, r);
    g = mix(g, fc, petals*fade);
    g = mix(g, vec3(0.98, 0.78, 0.20), (1.0 - smoothstep(0.035 - w, 0.035 + w, r))*fade*step(hh, 0.93));
  }
  // far off (a pixel covers much ground): calmer and calmer, so the village stands out
  float calm = smoothstep(0.03, 0.35, pw);
  vec3 even = vec3(0.42, 0.62, 0.25)*(0.97 + 0.06*vn2(p*0.004));
  return mix(g*sun, even, calm*0.85);
}

struct Surf { vec3 alb; float emit; float shine; bool hard; };

Surf material(float m, vec2 ab, vec3 L, vec3 n, vec3 kind, float seed){
  Surf s; s.emit = 0.0; s.shine = 0.0; s.hard = true;
  vec2 fp = across_face(L, n);
  if (m < 0.5) {                                                    // plaster, whitewashed
    s.alb = vec3(0.94, 0.90, 0.81)*(0.94 + 0.08*vn2(fp*14.0 + seed));
    s.alb = mix(s.alb, vec3(0.74, 0.66, 0.52), smoothstep(0.14, 0.0, hgt)*0.45);
  } else if (m < 1.5) { s.alb = wood(abs(n.y) > 0.7 ? fp : fp, seed);
  } else if (m < 2.5) {                                             // thatch: layers of straw
    float row = fract(L.y*11.0 + vn2(vec2(L.x*5.0, L.z*5.0))*0.35);
    float strand = vn2(vec2((L.x + L.z)*150.0, L.y*4.0))*0.6 + vn2(vec2((L.x + L.z)*55.0, L.y*2.0))*0.4;
    vec3 c = mix(vec3(0.74, 0.58, 0.32), vec3(0.88, 0.73, 0.43), vn2(vec2(L.x*5.0, L.y*4.0 + L.z*5.0)));
    c *= 0.88 + 0.2*strand;
    c *= mix(0.62, 1.04, smoothstep(0.0, 0.5, row));                // each layer's lip, and the shadow under it
    c = mix(c, vec3(0.48, 0.52, 0.27), smoothstep(0.75, 0.95, vn2(vec2(L.x*5.0, L.z*5.0) + seed))*0.25);
    s.alb = c; s.hard = false;
  } else if (m < 3.5) { s.alb = stone(fp, 16.0);
  } else if (m < 4.5) { s.alb = grass_turf(L + seed, n); s.hard = false;
  } else if (m < 5.5) {                                             // a painted door: planks, hinges, a knob
    vec3 c = kind_paint(kind);
    float f = fract(ab.x*4.0);
    c *= mix(0.72, 1.0, smoothstep(0.0, 0.06, f)*smoothstep(1.0, 0.94, f));
    c *= 0.93 + 0.07*vn2(vec2(ab.x*4.0, ab.y*30.0));
    float hinge = (aa(abs(ab.y - 0.22), 0.03) + aa(abs(ab.y - 0.78), 0.03))*step(ab.x, 0.38);
    c = mix(c, vec3(0.16, 0.14, 0.13), hinge);
    float knob = aa(length(ab - vec2(0.84, 0.48)), 0.045);
    c = mix(c, vec3(0.86, 0.68, 0.28), knob);
    s.alb = c;
  } else if (m < 6.5) {                                             // a window, lamplit inside
    vec2 q = ab - 0.5;
    vec3 glow = mix(vec3(1.0, 0.88, 0.56), vec3(0.95, 0.66, 0.30), clamp(length(q)*1.7, 0.0, 1.0));
    float bar = max(aa(abs(q.x), 0.035), aa(abs(q.y), 0.035));
    float frame = max(1.0 - smoothstep(0.43, 0.46, max(abs(q.x), abs(q.y))), 0.0);
    frame = max(step(0.46, length(q)) * step(max(abs(q.x), abs(q.y)), 0.49), 1.0 - frame);
    float shine = smoothstep(0.08, 0.0, abs(q.x + q.y - 0.18))*0.35;
    vec3 c = glow + shine;
    c = mix(c, vec3(0.30, 0.20, 0.12), max(bar, frame));
    s.alb = c; s.emit = 0.85*(1.0 - max(bar, frame));
  } else if (m < 7.5) { s.alb = vec3(0.95, 0.94, 0.89)*(0.96 + 0.04*vn2(fp*20.0));
  } else if (m < 8.5) { s.alb = shingles(ab, vec2(9.0, 16.0), vec3(0.37, 0.41, 0.50), vec3(0.47, 0.50, 0.58));
  } else if (m < 9.5) {                                             // painted boards, in the file's colour
    float u = (abs(n.x) > abs(n.z) ? L.z : L.x)/0.06, k = floor(u), f = fract(u);
    vec3 c = kind_paint(kind)*(0.9 + 0.12*h1(k + seed));
    c *= 0.92 + 0.1*vn2(vec2(k*5.0, L.y*40.0));
    c *= mix(0.7, 1.0, smoothstep(0.0, 0.08, f)*smoothstep(1.0, 0.92, f));
    c = mix(c, c*0.75, smoothstep(0.12, 0.0, hgt)*0.6);
    s.alb = c;
  } else if (m < 10.5) {                                            // canvas, striped
    float st = fract(ab.y*14.0);
    vec3 c = st < 0.5 ? kind_paint(kind) : vec3(0.96, 0.92, 0.82);
    c *= 0.9 + 0.12*cos(ab.y*14.0*6.2831853);
    s.alb = c; s.hard = false;
  } else if (m < 11.5) {                                            // leaves, in clumps; some in blossom
    vec3 w = wpos;
    float g = vn3(w*16.0)*0.55 + vn3(w*44.0)*0.45;
    vec3 c = mix(vec3(0.17, 0.36, 0.14), vec3(0.42, 0.65, 0.25), smoothstep(0.25, 0.8, g));
    c *= 0.9 + 0.25*max(n.y, 0.0);
    if (h1(seed*7.0) > 0.55) {
      vec3 k = cells(w.xz*38.0 + w.y*25.0);
      c = mix(c, flower_col(h1(seed*3.0)), aa(k.x, 0.14)*step(0.55, k.z));
    }
    s.alb = c; s.hard = false;
  } else if (m < 12.5) {                                            // glass: panes in white frames, plants inside
    vec3 c = mix(vec3(0.42, 0.62, 0.62), vec3(0.62, 0.80, 0.80), smoothstep(0.1, 0.6, lpos.y));
    float leaf = vn3(L*vec3(14.0, 16.0, 14.0) + seed)*0.65 + vn3(L*40.0)*0.35;
    float plants = smoothstep(0.45, 0.6, leaf)*smoothstep(0.5, 0.25, lpos.y);
    c = mix(c, mix(vec3(0.22, 0.42, 0.20), vec3(0.42, 0.62, 0.28), leaf), plants*0.85);
    vec3 k = cells(fp*24.0);
    c = mix(c, vec3(0.92, 0.36, 0.30), aa(k.x, 0.18)*step(0.82, k.z)*plants);        // tomatoes
    float refl = smoothstep(0.1, 0.0, abs(fract((fp.x + fp.y)*1.6) - 0.5) - 0.1)*0.22;
    c += refl*vec3(0.9, 1.0, 1.0);
    vec2 g = vec2(fp.x/0.14, fp.y/0.16);
    float fr = max(aa(0.5 - abs(fract(g.x) - 0.5), 0.04), aa(0.5 - abs(fract(g.y) - 0.5), 0.035));
    c = mix(c, vec3(0.95, 0.94, 0.90), fr);
    s.alb = c; s.emit = 0.15*(1.0 - fr); s.shine = 0.8;
  } else if (m < 13.5) {                                            // bricks
    vec2 b = vec2(fp.x/0.06, L.y/0.03);
    float r = floor(b.y); b.x += 0.5*mod(r, 2.0);
    vec2 f = fract(b);
    vec3 c = mix(vec3(0.62, 0.30, 0.20), vec3(0.74, 0.40, 0.26), h2(floor(b)));
    float mortar = max(aa(min(f.x, 1.0 - f.x), 0.06), aa(min(f.y, 1.0 - f.y), 0.1));
    s.alb = mix(c, vec3(0.80, 0.74, 0.64), mortar);
  } else if (m < 14.5) { s.alb = vec3(0.20, 0.19, 0.18); s.shine = 0.5;
  } else if (m < 15.5) {                                            // a sail: cloth on a lattice
    vec3 c = vec3(0.93, 0.89, 0.79)*(0.94 + 0.08*vn2(ab*30.0));
    float lat = max(aa(abs(fract(ab.x*5.0) - 0.5) - 0.5 + 0.05, 0.0), 0.0);
    lat = max(aa(0.5 - abs(fract(ab.x*5.0) - 0.5), 0.05), aa(0.5 - abs(fract(ab.y*2.0) - 0.5), 0.07));
    s.alb = mix(c, vec3(0.45, 0.31, 0.19), lat);
  } else if (m < 16.5) { s.alb = flowers(wpos, 30.0); s.hard = false;
  } else if (m < 17.5) { s.alb = kind_paint(kind)*1.05; s.hard = false;
  } else if (m < 18.5) { s.alb = vec3(0.88, 0.68, 0.27); s.shine = 0.9; s.hard = false;
  } else if (m < 19.5) { s.alb = vec3(0.13, 0.09, 0.07);
  } else if (m < 20.5) {                                            // skin
    float h = h1(seed*13.0);
    s.alb = h < 0.33 ? vec3(0.95, 0.78, 0.64) : h < 0.66 ? vec3(0.84, 0.62, 0.46) : vec3(0.58, 0.40, 0.28); s.hard = false;
  } else if (m < 21.5) {                                            // a smock, each villager their own
    float h = h1(seed*5.0);
    s.alb = h < 0.2 ? vec3(0.78, 0.40, 0.28) : h < 0.4 ? vec3(0.46, 0.62, 0.40) : h < 0.6 ? vec3(0.88, 0.70, 0.34)
          : h < 0.8 ? vec3(0.42, 0.54, 0.74) : vec3(0.70, 0.50, 0.70);
    s.hard = false;
  } else if (m < 22.5) { s.alb = vec3(0.42, 0.32, 0.22);
  } else if (m < 23.5) {
    float h = h1(seed*11.0);
    s.alb = h < 0.3 ? vec3(0.36, 0.22, 0.12) : h < 0.55 ? vec3(0.66, 0.36, 0.18) : h < 0.8 ? vec3(0.86, 0.70, 0.42) : vec3(0.16, 0.12, 0.10);
    s.hard = false;
  } else if (m < 24.5) {                                            // straw: a hat, a bale
    vec3 c = vec3(0.90, 0.78, 0.48)*(0.88 + 0.16*vn2(vec2((fp.x + fp.y)*80.0, fp.y*6.0)));
    s.alb = c*mix(0.8, 1.0, smoothstep(0.0, 0.2, fract(L.y*20.0))); s.hard = n.y < 0.9;
  } else if (m < 25.5) { s.alb = shingles(ab, vec2(10.0, 18.0), vec3(0.46, 0.31, 0.20), vec3(0.58, 0.40, 0.26));
  } else if (m < 26.5) {                                            // a log's end: its rings, its bark
    float r = length(ab - 0.5)*2.0;
    vec3 c = mix(vec3(0.86, 0.70, 0.46), vec3(0.74, 0.56, 0.34), 0.5 + 0.5*sin(r*28.0));
    s.alb = mix(c, vec3(0.34, 0.23, 0.15), smoothstep(0.78, 0.86, r)); s.hard = false;
  } else if (m < 27.5) { s.alb = vec3(0.34, 0.25, 0.16)*(0.85 + 0.2*vn2(fp*40.0));
  } else if (m < 28.5) { s.alb = vec3(0.93, 0.88, 0.75)*(0.92 + 0.08*vn2(fp*30.0)); s.hard = false;
  } else if (m < 29.5) {                                            // the valance: scallops, round their edge
    float k = fract(ab.y*28.0), drop = 1.0 - ab.x;
    float lim = 0.4 + 0.6*sqrt(max(1.0 - (2.0*k - 1.0)*(2.0*k - 1.0), 0.0));
    if (drop > lim) discard;
    vec3 c = mod(floor(ab.y*28.0), 2.0) < 0.5 ? kind_paint(kind) : vec3(0.96, 0.92, 0.82);
    s.alb = mix(c, vec3(0.88, 0.68, 0.27), smoothstep(lim - 0.12, lim - 0.06, drop)); s.hard = false;
  } else if (m < 30.5) { s.alb = wood(fp, seed);
  } else if (m < 31.5) {                                            // bark, along the log
    s.alb = vec3(0.36, 0.25, 0.16)*(0.75 + 0.4*vn2(vec2((wpos.x + wpos.y)*45.0, wpos.z*5.0))); s.hard = false;
  } else if (m < 32.5) {                                            // wicker
    vec2 w = vec2(atan(L.x, L.z + 0.15)*6.0, L.y*40.0);
    float c = step(0.5, fract(w.x))*step(0.5, fract(w.y)) + step(fract(w.x), 0.5)*step(fract(w.y), 0.5);
    s.alb = mix(vec3(0.62, 0.45, 0.25), vec3(0.78, 0.60, 0.35), c); s.hard = false;
  } else if (m < 33.5) { s.alb = vec3(0.25, 0.17, 0.11);
  } else if (m < 34.5) { s.alb = vec3(0.84, 0.18, 0.14); s.shine = 0.7; s.hard = false;
  } else if (m < 35.5) { s.alb = wood(fp*1.4, seed)*0.82;
  } else if (m < 36.5) { s.alb = vec3(0.26, 0.34, 0.55); s.hard = false;
  } else if (m < 37.5) {                                            // a hill: the meadow itself, shaded by its slope
    vec3 up = lit(vec3(1.0), vec3(0.0, 1.0, 0.0), 1.0), here = lit(vec3(1.0), n, 1.0);
    vec3 sh = mix(vec3(1.0), clamp(here/up, 0.75, 1.2), 0.55);
    s.alb = meadow_g(wpos.xz)*sh*(1.0 + 0.10*smoothstep(0.3, 1.0, lpos.y/0.13));   // a little brighter on the crest
    s.emit = 1.0; s.hard = false;
  } else if (m < 38.5) {                                            // still water: the sky in it, ripples, shallows
    vec3 v = normalize(eye - wpos);
    float fr = 0.12 + 0.88*pow(1.0 - max(v.y, 0.0), 4.0);
    vec2 q = wpos.xz*3.0;
    float rip = vn2(q + vec2(t*0.3, 0.0))*0.5 + vn2(q*2.3 - vec2(0.0, t*0.4))*0.5;
    vec3 deep = mix(vec3(0.16, 0.34, 0.38), vec3(0.30, 0.52, 0.50), smoothstep(0.5, 0.0, ab.x));
    vec3 c = mix(deep, L_BACKGROUND*1.08, fr*0.8);
    c += vec3(0.9, 0.95, 0.9)*smoothstep(0.78, 0.9, rip)*0.12;
    s.alb = c; s.emit = 1.0; s.shine = 1.0; s.hard = false;
  } else if (m < 39.5) {                                            // wool: curly, cream
    float curl = vn3(L*70.0 + seed)*0.6 + vn3(L*150.0)*0.4;
    s.alb = vec3(0.93, 0.90, 0.82)*(0.82 + 0.25*curl); s.hard = false;
  } else {                                                          // dressed stone in courses: a bridge
    vec2 q = vec2(fp.x/0.34, L.y/0.15);
    q.x += 0.5*mod(floor(q.y), 2.0);
    vec2 f = fract(q), k = floor(q);
    vec3 c = mix(vec3(0.70, 0.66, 0.58), vec3(0.80, 0.76, 0.66), h2(k))*(0.92 + 0.1*vn2(fp*20.0));
    float mortar = max(aa(min(f.x, 1.0 - f.x), 0.05), aa(min(f.y, 1.0 - f.y), 0.09));
    c = mix(c, vec3(0.86, 0.82, 0.72), mortar*0.7);
    c *= mix(0.85, 1.0, smoothstep(0.0, 0.25, min(f.y, 1.0 - f.y)));
    c = mix(c, vec3(0.36, 0.48, 0.22), smoothstep(0.15, 0.0, L.y)*0.5*vn2(fp*6.0));   // moss low down
    s.alb = c;
  }
  return s;
}

// ---- a building ---------------------------------------------------------------------
vec3 building(){
  vec3 N = normalize(gl_FrontFacing ? vn : -vn);
  vec3 LN = normalize(gl_FrontFacing ? ln : -ln);
  vec3 L = (lpos - vec3(0.5, 0.0, 0.5))*sz;
  float a255 = col.a*255.0;
  bool porter = abs(a255 - 247.0) < 0.5;
  bool chosen = abs(a255 - 254.0) < 0.5;
  vec3 kind = porter ? vec3(0.5) : col.rgb;
  bool scenery = abs(a255 - 246.0) < 0.5;                         // a tree, a hill...: its own seed in its colour
  float seed = scenery ? floor(col.r*255.0) + floor(col.g*255.0)*0.37 : float(id % 977u);
  Surf s;
  bool soft = suv.y > 5.0;
  if (suv.x > -50.0) {                                             // the front door (or a sign): the symbol on it
    vec3 c = kind_paint(kind);
    float f = fract(suv.x*4.0 + 0.5);
    c *= mix(0.8, 1.0, smoothstep(0.0, 0.05, f)*smoothstep(1.0, 0.95, f));
    c *= 0.94 + 0.06*vn2(suv*vec2(4.0, 40.0));
    if (layer >= 0 && all(greaterThanEqual(suv, vec2(0.0))) && all(lessThanEqual(suv, vec2(1.0)))) {
      vec3 pic = texture(tiles, vec3(suv, float(layer))).rgb;
      if (layer >= L_PREVIEWS) c = mix(c, CREAM_C, smoothstep(0.25, 0.75, pic.g));
      else c = pic*vec3(1.02, 0.98, 0.90);                         // a picture: hung on the door, as it is
    }
    s.alb = c; s.emit = 0.0; s.shine = 0.1; s.hard = true;
  } else {
    float k = -suv.x - 100.0, m = floor(k);
    vec2 ab = vec2((fract(k) - 0.05)/0.9, soft ? suv.y - 10.0 : suv.y);
    s = material(m, ab, L, LN, kind, seed);
    if (soft) s.hard = false;
  }
  float ao = mix(0.55, 1.0, smoothstep(0.0, 0.2, hgt));
  if (scenery) ao = mix(0.62, 1.0, smoothstep(0.0, 0.5, hgt));
  vec3 c = lit(s.alb, N, ao)*(1.0 - s.emit) + s.alb*s.emit + spec(N, s.shine)*0.35;
  float px = fwidth(edge);
  if (s.hard) c = mix(c, c*0.45, (1.0 - smoothstep(0.4*px, 1.4*px, edge))*0.85);   // a picture book's outline
  if (id == hover && !porter) c = c*1.08 + vec3(0.05, 0.04, 0.0);
  if (chosen) {
    c = mix(c, L_CHOSEN, 0.22);
    c = mix(c, L_CHOSEN*1.1, 1.0 - smoothstep(1.2*px, 2.6*px, edge));
  }
  if (abs(a255 - 253.0) < 0.5) c = mix(c, L_SAVING, 0.25 + 0.2*sin(t*3.2));
  return c;
}

// ---- blocks: gardens, meadows, crates ----------------------------------------------------
vec3 garden_top(vec2 uv, vec2 ext, bool hot){
  vec2 e2 = min(uv, ext - uv);
  float e = min(e2.x, e2.y);
  vec3 lawn = L_PLATFORM*(0.95 + 0.07*vn2(uv*3.0) + 0.05*vn2(uv*17.0));
  float stripe = step(0.5, fract(uv.x/1.1));
  lawn *= 0.96 + 0.06*stripe;
  if (hot) lawn *= 1.06;
  vec3 c = lawn;
  float bed = 0.34;
  if (e < bed) c = flowers(vec3(wpos.x, 0.0, wpos.z), 18.0)*0.95;        // a flower border
  c = mix(c, stone(uv, 9.0)*0.95, step(e, 0.09));                         // edged with stone
  c = mix(c, lawn*0.8, (1.0 - smoothstep(bed, bed + 0.04, e))*step(bed - 0.02, e)*0.6);
  return c;
}
vec3 wall(vec2 uv, vec2 ext){                       // a dry-stone wall, turf along its top
  vec3 c = stone(uv, 7.0);
  float lip = ext.y - uv.y;
  float hang = 0.05 + 0.04*vn2(vec2(uv.x*9.0, 1.0));
  return mix(c, mix(vec3(0.30, 0.52, 0.19), vec3(0.44, 0.65, 0.26), vn2(uv*30.0)), step(lip, hang));
}
vec3 bank(vec2 uv, vec2 ext){                       // a meadow's edge: earth in layers, roots, stones, turf on top
  float depth = ext.y - uv.y;
  float band = vn2(vec2(uv.x*0.7, depth*5.0 + vn2(uv*0.8)*2.0));
  vec3 c = mix(vec3(0.52, 0.38, 0.24), vec3(0.40, 0.28, 0.17), band);
  vec3 k = cells(uv*5.0);
  c = mix(c, stone(uv, 5.0)*0.9, aa(k.x, 0.18)*step(0.7, k.z));
  float hang = 0.12 + 0.07*vn2(vec2(uv.x*6.0, 0.0)) + 0.04*vn2(vec2(uv.x*23.0, 0.0));
  c = mix(c, mix(vec3(0.30, 0.52, 0.19), vec3(0.45, 0.66, 0.27), vn2(uv*24.0)), step(depth, hang));
  return c;
}
vec3 meadow_top(vec2 p){
  vec3 g = mix(L_ISLAND*0.9, L_ISLAND*1.12, vn2(p*0.3))*(0.94 + 0.08*vn2(p*4.0));
  vec3 k = cells(p*2.2);
  float f = aa(k.x, 0.1)*step(0.8, k.z)*clamp(1.0 - length(fwidth(p))*12.0, 0.0, 1.0);
  return mix(g, flower_col(h1(k.z*97.0)), f);
}

void main(){
  if (mesh > 0) { o = vec4(mix(building(), L_BACKGROUND, fog(wpos)), 1.0); return; }
  float a255 = col.a*255.0;
  bool platform = col.a < 0.75;
  vec3 a = abs(vn);
  vec2 uv = a.x > 0.5 ? lpos.zy*sz.zy : a.y > 0.5 ? lpos.xz*sz.xz : lpos.xy*sz.xy;
  vec2 ext = a.x > 0.5 ? sz.zy : a.y > 0.5 ? sz.xz : sz.xy;
  vec2 e2 = min(uv, ext - uv);
  float e = min(e2.x, e2.y), px = fwidth(e);
  float seed = float(id % 977u);
  float ao = vn.y > 0.5 ? 1.0 : mix(0.7, 1.0, smoothstep(0.0, 0.3, hgt));
  vec3 alb;
  float emit = 0.0;
  bool hard = true;
  if (platform && id == 0xfffffffdu && sz.x > 2.5*sz.z) {           // the computer's round town square, cobbled
    if (vn.y > 0.5) {
      float R = sz.z, r = R*(1.0 - lpos.z), ang = lpos.x*6.2831853;
      float rim = R - 0.42;
      vec3 c;
      if (r > rim) {                                                 // kerb stones round its edge
        float k = ang*R/0.7, f = fract(k), g = (r - rim)/0.42;
        c = mix(vec3(0.62, 0.58, 0.52), vec3(0.74, 0.70, 0.62), h1(floor(k)));
        c *= mix(0.55, 1.0, smoothstep(0.0, 0.08, f)*smoothstep(1.0, 0.92, f)*smoothstep(0.0, 0.1, g)*smoothstep(1.0, 0.9, g));
      } else {                                                       // cobbles in rings, a rosette in the middle
        float ring = floor(r/0.3), fr = fract(r/0.3);
        float n = max(floor(6.2831853*max(ring, 0.5)*0.3/0.34), 4.0);
        float k = ang/6.2831853*n + h1(ring)*7.0, f = fract(k);
        float id2 = floor(k) + ring*31.0;
        vec3 a1 = vec3(0.66, 0.62, 0.56), a2 = vec3(0.56, 0.52, 0.47);
        if (mod(ring, 4.0) == 2.0) { a1 = vec3(0.72, 0.58, 0.44); a2 = vec3(0.62, 0.48, 0.36); }   // a warm band now and then
        c = mix(a1, a2, h1(id2))*(0.9 + 0.12*vn2(wpos.xz*9.0));
        float m = smoothstep(0.0, 0.12, fr)*smoothstep(1.0, 0.88, fr)*smoothstep(0.0, 0.1, f)*smoothstep(1.0, 0.9, f);
        c *= mix(0.5, 1.0, m);
        c = mix(c, vec3(0.32, 0.45, 0.20), (1.0 - m)*0.35*step(0.6, vn2(wpos.xz*2.3)));   // moss between some
      }
      alb = c;
    } else alb = stone(uv, 7.0);
    hard = false;
  } else if (platform) {                                             // a folder's garden
    alb = vn.y > 0.5 ? garden_top(uv, ext, id == hover) : wall(uv, ext);
    hard = vn.y < 0.5;
  } else if (abs(a255 - 251.0) < 0.5) {                              // a drive's meadow
    alb = vn.y > 0.5 ? meadow_top(wpos.xz) : bank(uv, ext);
    if (vn.y > 0.5) {                                                // the common's verge: long grass and wildflowers
      float wob = e + 0.12*vn2(wpos.xz*1.7);
      vec3 k = cells(wpos.xz*6.0);
      vec3 verge = mix(vec3(0.27, 0.46, 0.16), vec3(0.38, 0.58, 0.22), vn2(wpos.xz*9.0));
      verge = mix(verge, flower_col(h1(k.z*53.0)), aa(k.x, 0.16)*step(0.55, k.z));
      alb = mix(alb, verge, 1.0 - smoothstep(0.42, 0.5, wob));
      alb *= mix(0.72, 1.0, smoothstep(0.0, 0.1, e));                // its edge
    }
    hard = false;
  } else if (abs(a255 - 250.0) < 0.5) {                              // a gauge's empty part: bare earth in rows
    alb = vn.y > 0.5 ? mix(vec3(0.40, 0.29, 0.18), vec3(0.50, 0.37, 0.24), smoothstep(0.2, 0.8, abs(fract(uv.y*6.0) - 0.5)*2.0))
                     : wood(uv, seed)*0.75;
    hard = vn.y < 0.5;
  } else if (abs(a255 - 252.0) < 0.5) {                              // a drive not mounted: chalked out
    float dash = step(0.45, fract((uv.x + uv.y)*1.4));
    float l = (1.0 - smoothstep(0.05, 0.05 + 1.5*px, e))*dash;
    if (l < 0.15) discard;
    o = vec4(mix(vec3(0.97, 0.95, 0.88), L_BACKGROUND, fog(wpos)), 1.0); return;
  } else if (abs(a255 - 249.0) < 0.5 || abs(a255 - 248.0) < 0.5) {   // (digs: Burrows doesn't sink)
    alb = vec3(0.45, 0.33, 0.21)*(0.9 + 0.15*vn2(uv*6.0));
  } else if (id == 0xfffffffdu) {                                     // the computer: the village notice board
    alb = wood(uv, 3.0)*0.9;
    if (a.z > 0.5) {
      vec2 g = uv/vec2(0.55, 0.5), c0 = floor(g), f = fract(g) - 0.5;
      float paper = step(abs(f.x), 0.36 + 0.06*h2(c0))*step(abs(f.y), 0.34 + 0.08*h2(c0 + 3.0))*step(0.25, h2(c0 + 7.0));
      float inside = step(0.18, e);
      vec3 pc = mix(vec3(0.97, 0.94, 0.85), vec3(0.95, 0.86, 0.70), h2(c0 + 1.0));
      float lines = step(0.5, fract(f.y*9.0))*step(abs(f.x), 0.28)*0.15;
      alb = mix(alb, pc*(1.0 - lines), paper*inside);
      alb = mix(alb, vec3(0.80, 0.20, 0.16), aa(length(f - vec2(0.0, 0.3)), 0.035)*paper*inside);
    }
  } else if (id >= 0xff000000u && id < 0xfffffff0u && (id - 0xff000000u) % 8u == 1u) {   // a gauge, as full as the drive: a bed of greens
    bool full = col.r > col.g*1.6;                                   // (in the alert colour: nearly full: tomatoes, ripe)
    if (vn.y > 0.5) {                                                // rows of cabbages on dark earth
      vec2 g = uv*vec2(2.6, 3.0), c0 = floor(g), f = fract(g) - 0.5;
      f += (vec2(h2(c0), h2(c0 + 4.0)) - 0.5)*0.15;
      float r = length(f), head = aa(r, 0.36 + 0.06*h2(c0 + 9.0));
      float leaf = 0.75 + 0.35*vn2(vec2(atan(f.y, f.x)*2.5, r*10.0) + c0*3.0);
      vec3 cab = mix(vec3(0.30, 0.52, 0.22), vec3(0.62, 0.80, 0.42), (1.0 - r*2.2))*leaf;
      vec3 soil = vec3(0.30, 0.21, 0.13)*(0.85 + 0.2*vn2(uv*12.0));
      alb = mix(soil, cab, head);
      if (full) alb = mix(alb, vec3(0.88, 0.24, 0.18), aa(length(f - vec2(0.18, -0.1)), 0.1)*head);
      hard = false;
    } else alb = wood(uv.x > uv.y ? uv : uv.yx, seed)*0.8;
  } else {                                                           // a crate, its symbol painted on top
    vec3 w = wood(vn.y > 0.5 ? uv : uv.yx, seed);
    alb = mix(w, vec3(0.62, 0.45, 0.27), 0.25);
    float fr = 1.0 - smoothstep(0.06, 0.06 + px, e);
    alb = mix(alb, vec3(0.42, 0.28, 0.16), fr);
    if (vn.y > 0.5 && layer >= 0) {
      vec3 pic = texture(tiles, vec3(lpos.xz, float(layer))).rgb;
      if (layer >= L_PREVIEWS) {                                     // a painted plaque, its symbol in cream
        vec2 q = abs(lpos.xz - 0.5);
        float plaque = 1.0 - smoothstep(0.40, 0.40 + px/max(ext.x, 0.01), max(q.x, q.y));
        alb = mix(alb, kind_paint(col.rgb)*0.9, plaque);
        alb = mix(alb, vec3(0.97, 0.92, 0.80), smoothstep(0.25, 0.75, pic.g)*plaque);
      } else alb = pic;
    }
    if (a255 > 252.5 && vn.y < 0.5) alb = mix(alb, col.rgb, 0.45);     // a file's crate: stained its colour
  }
  vec3 c = lit(alb, normalize(vn), ao) + alb*emit;
  if (hard) c = mix(c, c*0.55, (1.0 - smoothstep(0.4*px, 1.4*px, e))*0.8);
  bool chosen = abs(a255 - 254.0) < 0.5 || abs(a255 - 127.0) < 0.5;
  if (chosen) {                                                      // ringed in gold
    float ring = 1.0 - smoothstep(0.12, 0.12 + 1.5*px, e);
    c = mix(mix(c, L_CHOSEN, 0.15), L_CHOSEN, ring);
  }
  if (id == hover && !platform) c *= 1.08;
  if (id == focus && platform && vn.y > 0.5) c = mix(c, vec3(1.0, 0.90, 0.55), (1.0 - smoothstep(0.035, 0.035 + 1.5*px, e))*0.9);
  if (abs(a255 - 253.0) < 0.5) c = mix(c, L_SAVING, 0.3 + 0.2*sin(t*3.2));
  if (abs(a255 - 250.0) < 0.5) c = mix(c, col.rgb, 0.1);
  o = vec4(mix(c, L_BACKGROUND, fog(wpos)), 1.0);
}
