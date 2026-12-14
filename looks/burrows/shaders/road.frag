#version 330 core
// Burrows: the lanes, trodden earth through the meadow: the grass creeps in
// at the edges, two worn ruts, a green crown between them, pebbles. Drawn on
// a strip along each road (road_width in look.ini): along is how far along,
// across how far from the middle, in the world's units. A copy's route is a
// trail of little lanterns down the lane: lit as far as it's got, unlit ahead.
in vec3 wpos; in float along; in float across; out vec4 o;
uniform vec3 eye; uniform vec2 fogd; float fog(vec3 w){ return clamp((length(w-eye)-fogd.x)/fogd.y, 0.0, 1.0); }
uniform vec3 col;
uniform vec3 span;                // a copy's route: walked from span.x to span.y, done up to span.z; roads: all of it
uniform vec3 col2;
const float HALF = 0.65;          // half of road_width
float h2(vec2 p){ return fract(sin(dot(p, vec2(127.1, 311.7)))*43758.5453); }
float vn2(vec2 p){ vec2 i = floor(p), f = fract(p); f = f*f*(3.0-2.0*f);
  return mix(mix(h2(i), h2(i+vec2(1,0)), f.x), mix(h2(i+vec2(0,1)), h2(i+vec2(1,1)), f.x), f.y); }
void main(){
  if (span.z > -1e29) {                                        // a route: lanterns along the lane
    if (along < span.x || along > span.y) discard;
    float k = along/0.55, f = fract(k) - 0.5;
    float r = length(vec2(f*0.55, across));
    float w = fwidth(r)*1.2;
    float lamp = 1.0 - smoothstep(0.085 - w, 0.085 + w, r);
    float halo = (1.0 - smoothstep(0.0, 0.24, r))*0.5;
    bool done = along < span.z;
    if (lamp < 0.02 && (!done || halo < 0.02)) discard;
    vec3 c = done ? mix(vec3(1.0, 0.86, 0.45), col, 0.35) : vec3(0.46, 0.36, 0.24);
    vec3 under = vec3(0.66, 0.53, 0.36);
    vec3 cc = mix(mix(under, vec3(1.0, 0.9, 0.6), done ? halo : 0.0), c, lamp);
    o = vec4(mix(cc, mix(L_BACKGROUND, vec3(0.42, 0.62, 0.25), 0.32), fog(wpos)), 1.0); return;
  }
  float side = across < 0.0 ? -1.0 : 1.0;
  float wob = (vn2(vec2(along*0.8, side*7.0)) - 0.5)*0.26 + (vn2(vec2(along*3.7, side*3.0)) - 0.5)*0.1;
  float inside = HALF - 0.1 + wob - abs(across);              // > 0 on the earth
  if (inside < 0.0) discard;
  vec2 p = vec2(along, across), w = wpos.xz;               // (texture from the world: where lanes overlap, they match)
  vec3 dirt = mix(vec3(0.62, 0.49, 0.33), vec3(0.74, 0.61, 0.43), vn2(w*1.3));
  dirt *= 0.93 + 0.1*vn2(w*7.0);
  float rut = (1.0 - smoothstep(0.0, 0.11, abs(abs(across) - 0.27)))*(0.6 + 0.4*vn2(vec2(along*2.0, side)));
  dirt = mix(dirt, vec3(0.50, 0.38, 0.25), rut*0.4);
  float crown = (1.0 - smoothstep(0.05, 0.14, abs(across)))*smoothstep(0.45, 0.7, vn2(vec2(along*1.3, 2.0)));
  float tufts = smoothstep(0.35, 0.8, vn2(p*vec2(6.0, 9.0)));
  dirt = mix(dirt, vec3(0.42, 0.60, 0.24), crown*tufts*0.8);
  vec2 q = w*7.0, c = floor(q), f = fract(q) - 0.5;
  if (h2(c) > 0.82) {
    float r = length(f - (vec2(h2(c + 1.1), h2(c + 2.2)) - 0.5)*0.5);
    float w = fwidth(q.x);
    dirt = mix(dirt, h2(c + 3.3) > 0.5 ? vec3(0.82, 0.77, 0.68) : vec3(0.48, 0.42, 0.35), (1.0 - smoothstep(0.16 - w, 0.16 + w, r))*0.9);
  }
  dirt *= mix(0.86, 1.0, smoothstep(0.0, 0.12, inside));      // darker where the grass starts
  o = vec4(mix(dirt, mix(L_BACKGROUND, vec3(0.42, 0.62, 0.25), 0.32), fog(wpos)), 1.0); }
