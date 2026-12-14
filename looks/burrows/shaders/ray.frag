#version 330 core
// Burrows (lines = ink): where a file is about to be saved, stalks of green
// growing up round it, swaying. Multiplies what's under it.
in vec2 uv; uniform float t; out vec4 o;
float h(float n){ return fract(sin(n*127.1)*43758.5453); }
void main(){
  float x = uv.x*12.0, i = floor(x), f = fract(x);
  float sway = sin(t*2.0 + i)*0.08*uv.y;
  float w = 0.06 + 0.06*h(i);
  float tall = 0.35 + 0.55*h(i + 5.0)*(0.75 + 0.25*sin(t*1.6 + i*1.3));
  float stalk = smoothstep(w, 0.0, abs(f - 0.5 - sway)) * step(uv.y, tall);
  float edgefade = smoothstep(0.0, 0.06, fract(uv.x)) * smoothstep(1.0, 0.94, fract(uv.x));
  float a = stalk*edgefade*(1.0 - uv.y/tall*0.6)*0.8;
  o = vec4(mix(vec3(1.0), L_SAVING, a), 1.0); }
