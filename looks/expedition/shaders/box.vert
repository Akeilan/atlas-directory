#version 330 core
// Expedition: a block, or one of the look's buildings (meshes/, by [shapes]),
// stretched to the file's size. Besides Solar's, it passes on where the symbol
// goes on a building (suv) and how far a point is in from its face's outline
// (edge), for the ink lines.
layout(location=0) in vec3 p; layout(location=1) in vec3 nrm;
layout(location=2) in vec3 ipos; layout(location=3) in vec3 isize; layout(location=4) in vec4 icol;
layout(location=5) in uint iid; layout(location=6) in int ilayer;
layout(location=7) in vec2 iuv; layout(location=8) in float iedge; layout(location=9) in vec2 ibend;
uniform mat4 vp; flat out int layer; out vec3 wpos; out vec3 lpos; out vec3 vn; out vec4 col; flat out uint id; out vec3 sz;
out vec2 suv; out float edge;
// A carrier walking a copy along (col.a 247): icol.r is the way it faces
// (a turn from +z towards +x), icol.g where it is in its stride, icol.b how
// hard it goes (0 walking, 1 running). Its legs (below the hips) swing from
// the hip, a figure's two legs opposite, the front and back bearers of a
// stretcher out of step; it bobs a little.
const float HIP = 0.35;
// Turned (ibend.x: radians from +z towards +x) and bent round a circle
// (ibend.y: 1 / its radius, its middle on the +z side): both 0 for most.
vec3 place_it(vec3 l){ if (ibend.y != 0.0) { float R = 1.0/ibend.y, th = l.x*ibend.y, r = R - l.z; l.x = r*sin(th); l.z = R - r*cos(th); }
  float c = cos(ibend.x), s = sin(ibend.x); return vec3(l.x*c + l.z*s, l.y, -l.x*s + l.z*c); }
vec3 turn_it(vec3 n, float x){ if (ibend.y != 0.0) { float th = x*ibend.y; n.xz = vec2(n.x*cos(th) - n.z*sin(th), n.x*sin(th) + n.z*cos(th)); }
  float c = cos(ibend.x), s = sin(ibend.x); return vec3(n.x*c + n.z*s, n.y, -n.x*s + n.z*c); }

void main(){ vec3 q = p, n = nrm;
  if (abs(icol.a*255.0 - 247.0) < 0.5) {
    float ph = icol.g*6.2831853;
    if (q.y < HIP) {
      float side = q.x < 0.0 ? 1.0 : -1.0, back = q.z < -0.15 ? 3.1415927 : 0.0;
      q.z += sin(ph + back)*side*(0.16 + 0.07*icol.b)*(HIP - q.y)/HIP;
    } else q.y += (0.02 + 0.03*icol.b)*abs(cos(ph));
    float a = icol.r*6.2831853, c = cos(a), s = sin(a);
    q.xz = vec2(q.x*c + q.z*s, -q.x*s + q.z*c);
    n.xz = vec2(n.x*c + n.z*s, -n.x*s + n.z*c);
  }
  vec3 l = q*isize, w = ipos + place_it(l);
  wpos=w; lpos=q+vec3(0.5,0.0,0.5); col=icol; id=iid; layer=ilayer; sz=isize; suv=iuv; edge=iedge;
  vn = normalize(turn_it(normalize(n/max(isize, vec3(1e-4))), l.x));   // a sloping face stays right when stretched
  gl_Position = vp*vec4(w,1); }
