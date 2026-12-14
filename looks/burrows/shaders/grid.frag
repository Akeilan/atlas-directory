#version 330 core
// Burrows: the meadow. Gently rolling ground (a height field, lit by the
// afternoon sun), patches of lush, fresh and sun-dried grass, blades close up,
// clover, and daisies and buttercups here and there. Fine detail fades out
// with distance, so far off it doesn't shimmer.
in vec3 wpos; out vec4 o;
uniform vec3 eye; uniform vec2 fogd; float fog(vec3 w){ return clamp((length(w-eye)-fogd.x)/fogd.y, 0.0, 1.0); }
float h2(vec2 p){ return fract(sin(dot(p, vec2(127.1, 311.7)))*43758.5453); }
float vn2(vec2 p){ vec2 i = floor(p), f = fract(p); f = f*f*(3.0-2.0*f);
  return mix(mix(h2(i), h2(i+vec2(1,0)), f.x), mix(h2(i+vec2(0,1)), h2(i+vec2(1,1)), f.x), f.y); }
float fbm(vec2 p){ return vn2(p)*0.55 + vn2(p*2.03 + 7.1)*0.3 + vn2(p*4.1 + 3.3)*0.15; }
// (the same meadow is in road.frag, so the lanes' edges meet it)
vec3 meadow(vec2 p){
  float pw = max(length(fwidth(p)), 1e-4);
  float e = 1.5;
  float h0 = fbm(p*0.03), hx = fbm((p + vec2(e, 0.0))*0.03), hz = fbm((p + vec2(0.0, e))*0.03);
  vec3 n = normalize(vec3(-(hx - h0)*9.0/e, 1.0, -(hz - h0)*9.0/e));
  float sun = clamp(0.62 + 0.55*dot(n, normalize(vec3(-0.43, 0.80, 0.42))), 0.8, 1.12);
  float big = fbm(p*0.07 + 3.1);
  vec3 g = mix(vec3(0.33, 0.54, 0.20), vec3(0.47, 0.68, 0.27), smoothstep(0.32, 0.68, big));
  g = mix(g, vec3(0.62, 0.68, 0.32), smoothstep(0.6, 0.85, fbm(p*0.045 + 9.0))*0.55);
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
// far off, the land goes into a green-blue haze (as the mountains' feet do, in sky.frag)
void main(){ o = vec4(mix(meadow(wpos.xz), mix(L_BACKGROUND, vec3(0.42, 0.62, 0.25), 0.32), fog(wpos)), 1.0); }
