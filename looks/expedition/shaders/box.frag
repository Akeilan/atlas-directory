#version 330 core
// Expedition: every block a sketch on paper. Faces are the paper, tinted a
// little by the ink; edges are inked with a slightly unsteady hand; the sides
// away from the light are hatched in pencil. col.a: 255 a file, 128 a folder's
// platform, 254/127 chosen, 253 being saved, 252 a drive not mounted, 251 a
// drive's island, 250 a gauge's empty track.
in vec3 wpos; in vec3 lpos; in vec3 vn; in vec4 col; flat in uint id; in vec3 sz; flat in int layer;
in vec2 suv; in float edge; uniform int mesh;           // mesh > 0: one of the buildings, see box.vert
uniform sampler2DArray tiles; uniform uint hover; uniform uint focus; uniform float t; out vec4 o;
uniform vec3 eye; uniform vec2 fogd; float fog(vec3 w){ return clamp((length(w-eye)-fogd.x)/fogd.y, 0.0, 1.0); }
float h1(float n){ return fract(sin(n*91.345)*47453.5453); }
float noise(float x){ float i = floor(x), f = fract(x); return mix(h1(i), h1(i+1.0), f*f*(3.0-2.0*f)); }
// A building: its faces' outlines inked (edge: 0 on the outline), a waver in
// the line, hatching on the faces turned from the light, the symbol where the
// model put it (suv inside 0..1).
vec3 building(){
  float seed = float(id % 977u);
  float px = fwidth(edge);
  float wob = (noise(dot(wpos, vec3(9.1, 7.3, 8.7)) + seed) - 0.5)*0.9;
  float a255 = col.a*255.0;
  bool chosen = abs(a255-254.0) < 0.5;
  bool porter = abs(a255-247.0) < 0.5;                        // carrying a copy or a move: col is its pose, not a colour
  vec3 tint = porter ? L_ARC_TARGET : col.rgb;
  float w = (chosen ? 2.6 : 1.3) + wob;
  float line = 1.0 - smoothstep(w*px, (w + 1.0)*px, edge);
  vec3 ink = chosen ? L_CHOSEN : tint*0.75;
  float light = max(dot(vn, normalize(vec3(0.4,1.0,0.6))), 0.0);
  vec3 c = mix(L_BACKGROUND, tint, chosen ? 0.24 : porter ? 0.35 : 0.15);
  float g = dot(wpos, vec3(6.0, 6.0, 4.2));                   // pencil strokes, the same slant everywhere
  float hp = fwidth(g);
  float hatch = (1.0 - smoothstep(0.10, 0.10 + 1.5*hp, abs(fract(g) - 0.5))) * smoothstep(0.9, 0.3, light);
  c = mix(c, tint*0.75, hatch*0.5);
  c *= 0.74 + 0.26*light;                                     // sunlit faces paper-bright, the rest in shade
  if (layer >= 0 && all(greaterThanEqual(suv, vec2(0.0))) && all(lessThanEqual(suv, vec2(1.0)))) {
    vec3 pic = texture(tiles, vec3(suv, float(layer))).rgb;
    if (layer >= L_PREVIEWS) c = mix(c, tint*0.68, pic.g);   // the symbol, inked
    else c = mix(vec3(0.20,0.14,0.08), vec3(0.95,0.88,0.72), dot(pic, vec3(0.3, 0.59, 0.11)));   // a sepia print
  }
  c = mix(c, ink, line);
  if (id == hover) c = mix(c, tint*0.45, 0.18 + 0.3*line);
  return c;
}

// A folder's dig (col.a 249, with sink in look.ini): its walls, seen from inside.
// Bands of soil, darker going down, a few stones, the rim and the corners inked.
vec3 pit(){
  vec3 n = -vn;                                                // the walls face in
  float light = max(dot(n, normalize(vec3(0.4,1.0,0.6))), 0.0) + 0.25;
  vec3 a = abs(vn);
  float along = a.x > 0.5 ? lpos.z*sz.z : lpos.x*sz.x, across = a.x > 0.5 ? sz.z : sz.x;
  float down = (1.0 - lpos.y)*sz.y;                            // from the rim
  float seed = float(id % 977u);
  float band = noise(down*11.0 + noise(along*0.8 + seed)*1.6);
  vec3 soil = mix(vec3(0.70,0.56,0.38), vec3(0.50,0.37,0.24), smoothstep(0.0, 1.0, down/max(sz.y, 0.01)));
  vec3 c = mix(L_BACKGROUND, soil, 0.55 + 0.3*band);
  float stone = step(0.93, h1(floor(along*9.0) + floor(down*9.0)*37.0 + seed));
  c = mix(c, soil*0.55, stone*0.6);
  float g = (along + down)*9.0, hp = fwidth(g);                // pencil strokes, down the shaded walls
  c = mix(c, soil*0.6, (1.0 - smoothstep(0.1, 0.1 + 1.5*hp, abs(fract(g) - 0.5)))*smoothstep(0.9, 0.3, light)*0.5);
  c *= 0.8 + 0.2*min(light, 1.0);
  float e = min(down, min(along, across - along));             // to the rim, or a corner
  e += (noise(along*3.0 + down*3.0 + seed) - 0.5)*0.02;
  float px = fwidth(e);
  c = mix(c, vec3(0.24,0.17,0.10), 1.0 - smoothstep(0.022, 0.022 + 1.2*px, e));
  if (id == hover) c *= 0.93;
  return c;
}

// The network's dig (col.a 248, with network = underground in look.ini): terraces
// of earth stepping down to the rock its places stand on, the inmost with the
// tunnel's mouth facing the computer; and the shaft by the computer, boarded.
vec3 dig(){
  float what = floor(col.r*255.0 + 0.5);
  vec3 a = abs(vn);
  float seed = col.g*97.0 + col.b*13.0;
  if (vn.y < -0.5) {                                           // a floor: trodden earth
    vec2 g = wpos.xz;
    float n = noise(g.x*1.7 + noise(g.y*1.3)*2.0);
    vec3 c = mix(vec3(0.60,0.47,0.31), vec3(0.52,0.40,0.26), n);
    if (what > 0.5 && what < 1.5) c *= 0.45;                   // the shaft's bottom: dark
    float h = (g.x - g.y)*5.0, hp = fwidth(h);
    c = mix(c, c*0.75, (1.0 - smoothstep(0.1, 0.1 + 1.5*hp, abs(fract(h) - 0.5)))*0.35);
    return c;
  }
  float along = a.x > 0.5 ? lpos.z*sz.z : lpos.x*sz.x, len = a.x > 0.5 ? sz.z : sz.x;
  float up = lpos.y*sz.y, down = (1.0 - lpos.y)*sz.y;
  float light = max(dot(-vn, normalize(vec3(0.4,1.0,0.6))), 0.0) + 0.25;
  vec3 c;
  if (what > 0.5 && what < 1.5) {                              // the shaft: boards, and a post at each corner
    float b = fract(up*3.2), bp = fwidth(up*3.2);
    c = mix(vec3(0.55,0.40,0.24), vec3(0.47,0.33,0.19), noise(along*2.0 + floor(up*3.2)*7.1));
    c = mix(c, vec3(0.25,0.17,0.10), 1.0 - smoothstep(0.04, 0.04 + 1.5*bp, min(b, 1.0 - b)));
    float post = min(along, len - along);
    c = mix(c, vec3(0.36,0.25,0.14), 1.0 - smoothstep(0.16, 0.16 + fwidth(post), post));
    c *= mix(0.35, 1.0, smoothstep(0.0, sz.y, up));            // darker going down
  } else {                                                     // a terrace's wall: bands of soil
    float band = noise(wpos.y*4.0 + noise(along*0.6 + seed)*1.6);
    vec3 soil = mix(vec3(0.70,0.56,0.38), vec3(0.47,0.35,0.22), smoothstep(0.0, 9.0, -wpos.y));
    c = mix(L_BACKGROUND, soil, 0.6 + 0.3*band);
    float stone = step(0.94, h1(floor(along*5.0) + floor(wpos.y*5.0)*37.0 + seed));
    c = mix(c, soil*0.55, stone*0.6);
    float g = (along + wpos.y)*6.0, hp = fwidth(g);
    c = mix(c, soil*0.6, (1.0 - smoothstep(0.1, 0.1 + 1.5*hp, abs(fract(g) - 0.5)))*smoothstep(0.9, 0.3, light)*0.5);
  }
  c *= 0.8 + 0.2*min(light, 1.0);
  if (what > 1.5) {                                            // the tunnel's mouth, in the wall facing the computer
    float w = what - 2.0;
    bool here = (w < 0.5 && vn.x < -0.5) || (w > 0.5 && w < 1.5 && vn.x > 0.5) ||
                (w > 1.5 && w < 2.5 && vn.z < -0.5) || (w > 2.5 && vn.z > 0.5);
    if (here) {
      float dx = along - col.g*len, r = 0.75;
      float top = 0.9 + sqrt(max(r*r - dx*dx, 0.0));
      float inside = step(abs(dx), r) * step(up, top);
      float e = min(r - abs(dx), top - up);                    // to the arch's edge
      vec3 dark = mix(vec3(0.10,0.07,0.04), vec3(0.22,0.15,0.09), smoothstep(0.0, 1.6, up));
      c = mix(c, dark, inside);
      c = mix(c, vec3(0.20,0.13,0.07), (1.0 - smoothstep(0.04, 0.04 + 1.5*fwidth(e), abs(e)))*step(up, top + 0.1));
    }
  }
  float e = min(down, min(along, len - along));                // the rim, and the corners, inked
  e += (noise(along*3.0 + down*3.0 + seed) - 0.5)*0.03;
  c = mix(c, vec3(0.24,0.17,0.10), 1.0 - smoothstep(0.03, 0.03 + 1.2*fwidth(e), e));
  return c;
}

// A folder's floor, when it's a dig: string pegged out in metre squares, as an
// excavator would, over the trodden earth.
vec3 strings(vec3 c, vec2 uv, vec2 ext){
  vec2 g = uv - 0.5*mod(ext, 1.0);                             // squares centred on the floor
  vec2 f = abs(fract(g) - 0.5), fw = fwidth(g);
  float lx = 1.0 - smoothstep(0.0, 1.2*fw.x, 0.5 - f.x), lz = 1.0 - smoothstep(0.0, 1.2*fw.y, 0.5 - f.y);
  vec3 cord = vec3(0.62,0.20,0.12);
  c = mix(c, cord, 0.75*max(lx, lz));
  vec2 near = abs(fract(g + 0.5) - 0.5);                       // a peg where they cross
  float peg = 1.0 - smoothstep(0.035, 0.035 + fwidth(near.x)*1.5, length(near));
  return mix(c, vec3(0.22,0.15,0.09), peg);
}

void main(){
  if (mesh > 0) { o = vec4(mix(building(), L_BACKGROUND, fog(wpos)), 1.0); return; }
  if (abs(col.a*255.0 - 249.0) < 0.5) { o = vec4(mix(pit(), L_BACKGROUND, fog(wpos)), 1.0); return; }
  if (abs(col.a*255.0 - 248.0) < 0.5) { o = vec4(mix(dig(), L_BACKGROUND, fog(wpos)), 1.0); return; }
  bool platform = col.a < 0.75;
  vec3 a = abs(vn);
  vec2 uv = a.x > 0.5 ? lpos.zy*sz.zy : a.y > 0.5 ? lpos.xz*sz.xz : lpos.xy*sz.xy;
  vec2 ext = a.x > 0.5 ? sz.zy : a.y > 0.5 ? sz.xz : sz.xy;
  vec2 e2 = min(uv, ext-uv);
  float seed = float(id % 977u);
  // the hand wavers: each edge's distance is pushed in and out a little along it
  e2.x += (noise(uv.y*3.1 + seed) - 0.5)*0.035;
  e2.y += (noise(uv.x*3.1 + seed*1.7) - 0.5)*0.035;
  float edge = min(e2.x, e2.y);
  float px = fwidth(edge);
  float w = platform ? 0.035 : 0.028;
  float line = 1.0 - smoothstep(w, w + 1.2*px, edge);
  vec3 ink = col.rgb*0.75;
  float light = max(dot(vn, normalize(vec3(0.4,1.0,0.6))), 0.0);
  vec3 paper = platform ? L_PLATFORM : mix(L_BACKGROUND, col.rgb, 0.10);
  // hatching on the faces turned from the light
  float hatch = 0.0;
  if (vn.y < 0.5) {
    float k = fract((uv.x + uv.y)*7.0);
    float hp = fwidth((uv.x + uv.y)*7.0);
    hatch = (1.0 - smoothstep(0.10, 0.10 + 1.5*hp, abs(k - 0.5))) * (1.0 - light)*0.55;
  }
  vec3 c = mix(paper, ink, hatch*0.6);
  c *= 0.93 + 0.07*light;
  if (platform && vn.y > 0.5 && L_SINK > 0.0 && wpos.y < -0.05) c = strings(c, uv, ext);   // only where it is sunk: not the desk, not the desktop
  vec3 pic = texture(tiles, vec3(lpos.xz, float(max(layer, 0)))).rgb;
  bool symbol = layer >= L_PREVIEWS;
  if (symbol && vn.y > 0.5) c = mix(c, ink*0.9, pic.g);                       // the symbol, inked
  else if (layer >= 0 && vn.y > 0.5) {                                        // a picture: a sepia print
    float g = dot(pic, vec3(0.3, 0.59, 0.11));
    c = mix(vec3(0.20,0.14,0.08), vec3(0.95,0.88,0.72), g);
  }
  c = mix(c, ink, line);
  float a255 = col.a*255.0;
  bool chosen = abs(a255-254.0) < 0.5 || abs(a255-127.0) < 0.5;
  if (chosen) {                                                               // ringed in red pencil
    float ring = 1.0 - smoothstep(w*2.2, w*2.2 + 1.2*px, edge);
    c = mix(mix(c, L_CHOSEN, 0.18), L_CHOSEN, ring);
  }
  if (id == hover) c = mix(c, ink*0.6, 0.25*line + 0.10);                     // a firmer line under the pointer
  if (id == focus && platform) c -= L_FOCUS;
  if (abs(a255-253.0) < 0.5) {                                                // a file about to be saved: green ink, breathing
    float p = 0.6 + 0.4*sin(t*3.2);
    c = mix(mix(L_BACKGROUND, L_SAVING, 0.25*p), L_SAVING, line); }
  if (abs(a255-251.0) < 0.5) {                                                // a drive's island: a card, its edge dashed
    float dash = step(0.4, fract((uv.x + uv.y)*0.9));
    c = mix(L_ISLAND*(0.94 + 0.06*light), ink, line*dash*0.8) - (id == hover ? vec3(0.04) : vec3(0.0));
    if (vn.y < 0.5 && wpos.y < -1.0) {                                        // underground: the rock the network's on
      float crack = noise(wpos.y*2.5 + noise((wpos.x + wpos.z)*0.9)*2.0);
      vec3 rock = mix(vec3(0.66,0.58,0.46), vec3(0.52,0.45,0.35), crack);
      float k = fract(wpos.y*1.4 + noise((wpos.x + wpos.z)*1.3)*0.4), kp = fwidth(wpos.y*1.4);
      rock = mix(rock, vec3(0.30,0.22,0.14), (1.0 - smoothstep(0.03, 0.03 + 1.5*kp, min(k, 1.0 - k)))*0.7);
      rock = mix(rock, rock*0.7, hatch*1.4);
      c = mix(rock*(0.8 + 0.2*light), ink, line*0.9);
    } }
  if (abs(a255-250.0) < 0.5) c = mix(L_BACKGROUND, col.rgb, 0.12 + 0.6*line); // a gauge's empty track
  if (abs(a255-252.0) < 0.5) {                                                // a base not mounted: a pencilled outline
    float dash = step(0.45, fract((uv.x + uv.y)*1.4));
    float l = line*dash;
    if (l < 0.15) discard; c = mix(L_BACKGROUND, ink, 0.7*l);
    if (id == hover) c *= 0.8; }
  o = vec4(mix(c, L_BACKGROUND, fog(wpos)), 1.0); }
