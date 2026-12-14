#version 330 core
// Every block is one instance of a single cube: where it stands, its size, its colour.
layout(location=0) in vec3 p; layout(location=1) in vec3 nrm;
layout(location=2) in vec3 ipos; layout(location=3) in vec3 isize; layout(location=4) in vec4 icol;
layout(location=5) in uint iid; layout(location=6) in int ilayer; layout(location=9) in vec2 ibend;
uniform mat4 vp; flat out int layer; out vec3 wpos; out vec3 lpos; out vec3 vn; out vec4 col; flat out uint id; out vec3 sz;
// Turned (ibend.x: radians from +z towards +x) and bent round a circle
// (ibend.y: 1 / its radius, its middle on the +z side): both 0 for most.
vec3 place_it(vec3 l){ if (ibend.y != 0.0) { float R = 1.0/ibend.y, th = l.x*ibend.y, r = R - l.z; l.x = r*sin(th); l.z = R - r*cos(th); }
  float c = cos(ibend.x), s = sin(ibend.x); return vec3(l.x*c + l.z*s, l.y, -l.x*s + l.z*c); }
vec3 turn_it(vec3 n, float x){ if (ibend.y != 0.0) { float th = x*ibend.y; n.xz = vec2(n.x*cos(th) - n.z*sin(th), n.x*sin(th) + n.z*cos(th)); }
  float c = cos(ibend.x), s = sin(ibend.x); return vec3(n.x*c + n.z*s, n.y, -n.x*s + n.z*c); }
void main(){ vec3 l = vec3(p.x*isize.x, p.y*isize.y, p.z*isize.z), w = ipos + place_it(l);
  wpos=w; lpos=p+vec3(0.5,0.0,0.5); vn=turn_it(nrm, l.x); col=icol; id=iid; layer=ilayer; sz=isize; gl_Position = vp*vec4(w,1); }
