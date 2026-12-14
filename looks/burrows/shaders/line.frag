#version 330 core
// Burrows: the strings up to the network's places (and the roads, if road.frag
// is missing): twine, in short twists.
in vec3 wpos; out vec4 o;
uniform vec3 eye; uniform vec2 fogd; float fog(vec3 w){ return clamp((length(w-eye)-fogd.x)/fogd.y, 0.0, 1.0); }
uniform vec3 col;
void main(){
  float d = (wpos.x + wpos.y + wpos.z)*3.0;
  vec3 c = col*(0.8 + 0.3*step(0.5, fract(d)));
  o = vec4(mix(c, L_BACKGROUND, fog(wpos)), 1.0); }
