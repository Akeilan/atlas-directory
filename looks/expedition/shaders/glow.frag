#version 330 core
// Expedition (lines = ink): the copy arc and pins drawn as ink. What's under
// them is multiplied by this: white leaves it, the ink's colour darkens it.
in float a; uniform vec3 col; uniform float alpha; out vec4 o;
void main() { float f = 1.0 - abs(a);
  float v = smoothstep(0.35, 0.75, f) * min(alpha*1.4, 1.0);
  o = vec4(mix(vec3(1.0), col, v), 1.0); }
