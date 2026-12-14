#version 330 core
// Expedition: the notebook's page. Aged paper with its fibres, ruled in faint
// squares with a firmer line every fifth, and the odd ring where a mug stood.
in vec3 wpos; out vec4 o;
uniform vec3 eye; uniform vec2 fogd; float fog(vec3 w){ return clamp((length(w-eye)-fogd.x)/fogd.y, 0.0, 1.0); }
float h2(vec2 p){ return fract(sin(dot(p, vec2(127.1, 311.7)))*43758.5453); }
float vnoise(vec2 p){ vec2 i = floor(p), f = fract(p); f = f*f*(3.0-2.0*f);
  return mix(mix(h2(i), h2(i+vec2(1,0)), f.x), mix(h2(i+vec2(0,1)), h2(i+vec2(1,1)), f.x), f.y); }
float rule(vec2 g, float width){ vec2 d = abs(fract(g-0.5)-0.5)/fwidth(g); return 1.0 - min(min(d.x,d.y)/width, 1.0); }
void main(){
  vec2 p = wpos.xz;
  float fib = vnoise(p*vec2(2.0, 9.0))*0.5 + vnoise(p*0.35)*0.5;            // fibres, and blotches of age
  vec3 c = L_BACKGROUND*(0.95 + 0.07*fib);
  float minor = rule(p/4.0, 0.8)*0.16, major = rule(p/20.0, 1.1)*0.32;
  c = mix(c, L_GRID, max(minor, major));
  // a ring now and then, where a mug was put down
  vec2 cell = floor(p/60.0), at = (cell + vec2(h2(cell), h2(cell+7.3)))*60.0;
  if (h2(cell+3.1) > 0.82) {
    float r = length(p - at), R = 4.0 + 2.0*h2(cell+1.9);
    float ring = smoothstep(0.5, 0.0, abs(r - R)) * (0.6 + 0.4*vnoise(p*1.3));
    c = mix(c, c*vec3(0.80,0.68,0.50), ring*0.5 + smoothstep(R, 0.0, r)*0.08);
  }
  o = vec4(mix(c, L_BACKGROUND, fog(wpos)), 1.0); }
