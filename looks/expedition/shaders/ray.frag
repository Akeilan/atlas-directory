#version 330 core
// Expedition (lines = ink): pencil strokes rising from where a file is about to
// be saved, a little stronger and fainter in turn. Multiplies what's under it.
in vec2 uv; uniform float t; out vec4 o;
float h(float n){ return fract(sin(n*127.1)*43758.5453); }
void main(){
  float x = uv.x*9.0, i = floor(x), f = fract(x);
  float w = 0.08 + 0.08*h(i);
  float stroke = smoothstep(w, 0.0, abs(f-0.5)) * step(uv.y, 0.4 + 0.6*h(i+5.0));
  float edgefade = smoothstep(0.0, 0.08, fract(uv.x)) * smoothstep(1.0, 0.92, fract(uv.x));
  float a = stroke * edgefade * (1.0 - uv.y) * (0.55 + 0.25*sin(t*3.2));
  o = vec4(mix(vec3(1.0), L_SAVING, a), 1.0); }
