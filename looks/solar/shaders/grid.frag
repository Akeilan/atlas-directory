#version 330 core
in vec3 wpos; out vec4 o;
uniform vec3 eye; uniform vec2 fogd; float fog(vec3 w){ return clamp((length(w-eye)-fogd.x)/fogd.y, 0.0, 1.0); }
void main(){ vec2 g = wpos.xz/4.0; vec2 d = abs(fract(g-0.5)-0.5)/fwidth(g);
  float l = 1.0 - min(min(d.x,d.y), 1.0);
  vec3 c = L_BACKGROUND + L_GRID*l;
  o = vec4(mix(c, L_BACKGROUND, fog(wpos)), 1.0); }
