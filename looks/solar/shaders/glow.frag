#version 330 core
// Glowing lines (the copy arc, pins): a strip facing the screen, bright in the middle.
in float a; uniform vec3 col; uniform float alpha; out vec4 o;
void main() { float f = 1.0 - abs(a); float v = f * f * 0.55 + smoothstep(0.55, 0.95, f) * 0.9;
  vec3 c = mix(col, vec3(1.0), smoothstep(0.8, 1.0, f) * 0.5) * v * alpha;
  o = vec4(c, max(c.r, max(c.g, c.b))); }
