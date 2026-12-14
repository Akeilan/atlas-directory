#version 330 core
in vec2 uv; uniform float t; out vec4 o;
float h(float n){ return fract(sin(n*127.1)*43758.5453); }
void main(){
  float x = uv.x*9.0, i = floor(x), f = fract(x);
  float w = 0.22 + 0.3*h(i), flick = 0.55 + 0.45*sin(t*(2.0 + 2.0*h(i+7.0)) + h(i+3.0)*6.28);
  float ray = smoothstep(w, 0.0, abs(f-0.5)) * flick;
  float edgefade = smoothstep(0.0, 0.08, fract(uv.x)) * smoothstep(1.0, 0.92, fract(uv.x));
  float fade = pow(1.0 - uv.y, 1.6) * edgefade;
  float pulse = 0.7 + 0.3*sin(t*3.2);
  float a = fade * (0.22 + 1.1*ray) * pulse;
  o = vec4(L_SAVING*a, a); }
