#version 330 core
// The roads and the beams up to the network; col is road, beam or beam_offline.
in vec3 wpos; out vec4 o;
uniform vec3 eye; uniform vec2 fogd; float fog(vec3 w){ return clamp((length(w-eye)-fogd.x)/fogd.y, 0.0, 1.0); }
uniform vec3 col;
void main(){ o = vec4(mix(col, L_BACKGROUND, fog(wpos)), 1.0); }
