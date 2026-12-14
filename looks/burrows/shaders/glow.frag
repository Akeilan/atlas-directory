#version 330 core
// Burrows (lines = ink): the copy arc and the pins, a soft amber band. What's
// under them is multiplied by this: white leaves it as it is.
in float a; uniform vec3 col; uniform float alpha; out vec4 o;
void main() { float f = 1.0 - abs(a);
  float v = smoothstep(0.2, 0.8, f) * min(alpha*1.4, 1.0);
  o = vec4(mix(vec3(1.0), col, v*0.85), 1.0); }
