#version 330 core
// Expedition: the routes between folders, dashed in red pencil; the lines up to
// the network places, dashed in blue. col is the road's, beam's or beam_offline's.
in vec3 wpos; out vec4 o;
uniform vec3 eye; uniform vec2 fogd; float fog(vec3 w){ return clamp((length(w-eye)-fogd.x)/fogd.y, 0.0, 1.0); }
uniform vec3 col;
void main(){
  float d = wpos.x + wpos.y + wpos.z;
  if (fract(d*0.9) > 0.62) discard;
  o = vec4(mix(col, L_BACKGROUND, fog(wpos)), 1.0); }
