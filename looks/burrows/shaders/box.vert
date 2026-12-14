#version 330 core
// Burrows: a block, or one of the look's buildings (meshes/, by [shapes]),
// stretched to the file's size. Besides Solar's, it passes on the model's
// texture coordinates (suv: the symbol's place, or what a part is made of, see
// tools/make_buildings.py), how far a point is in from its face's outline
// (edge), and how high it is over the box's foot (hgt). A windmill's sails
// turn, a tent's pennant flutters, and the villagers carrying copies walk.
layout(location=0) in vec3 p; layout(location=1) in vec3 nrm;
layout(location=2) in vec3 ipos; layout(location=3) in vec3 isize; layout(location=4) in vec4 icol;
layout(location=5) in uint iid; layout(location=6) in int ilayer;
layout(location=7) in vec2 iuv; layout(location=8) in float iedge; layout(location=9) in vec2 ibend;
uniform mat4 vp; uniform float t; flat out int layer; out vec3 wpos; out vec3 lpos; out vec3 vn; out vec4 col; flat out uint id; out vec3 sz;
out vec2 suv; out float edge; out float hgt; out vec3 ln;   // ln: the normal in the model's own frame, stretched, not turned
const float HIP = 0.35;
const float SAIL = 15.0, SAILWOOD = 30.0, FLAG = 17.0, LEAVES = 11.0;
const float HUB_Y = 1.0;
// Turned (ibend.x: radians from +z towards +x) and bent round a circle
// (ibend.y: 1 / its radius, its middle on the +z side): both 0 for most.
vec3 place_it(vec3 l){ if (ibend.y != 0.0) { float R = 1.0/ibend.y, th = l.x*ibend.y, r = R - l.z; l.x = r*sin(th); l.z = R - r*cos(th); }
  float c = cos(ibend.x), s = sin(ibend.x); return vec3(l.x*c + l.z*s, l.y, -l.x*s + l.z*c); }
vec3 turn_it(vec3 n, float x){ if (ibend.y != 0.0) { float th = x*ibend.y; n.xz = vec2(n.x*cos(th) - n.z*sin(th), n.x*sin(th) + n.z*cos(th)); }
  float c = cos(ibend.x), s = sin(ibend.x); return vec3(n.x*c + n.z*s, n.y, -n.x*s + n.z*c); }
float h1(float n){ return fract(sin(n*91.345)*47453.5453); }

void main(){ vec3 q = p, n = nrm;
  float mat = iuv.x < -50.0 ? floor(-iuv.x - 100.0) : -1.0;
  if (mat == SAIL || mat == SAILWOOD) {                        // the sails turn, each mill at its own pace
    float a = -t*(0.55 + 0.25*h1(float(iid % 997u))) - 6.2831853*h1(float(iid % 991u) + 3.0);
    vec2 r = q.xy - vec2(0.0, HUB_Y);
    q.xy = vec2(0.0, HUB_Y) + vec2(r.x*cos(a) - r.y*sin(a), r.x*sin(a) + r.y*cos(a));
  }
  if (mat == LEAVES && abs(icol.a*255.0 - 246.0) < 0.5)          // the trees stir in the breeze
    q.xz += vec2(sin(t*1.1 + ipos.x*0.21 + ipos.z*0.13), cos(t*0.9 + ipos.z*0.17))*0.012*max(q.y - 0.3, 0.0);
  if (mat == FLAG) q.z += sin(t*5.0 - q.x*28.0 + float(iid % 89u))*0.03*max(q.x, 0.0)/0.2;   // the pennant flutters
  if (abs(icol.a*255.0 - 247.0) < 0.5) {                       // a villager on the move: legs swing from the hip
    float ph = icol.g*6.2831853;
    if (q.y < HIP) {
      float side = q.x < 0.0 ? 1.0 : -1.0, back = q.z < -0.15 ? 3.1415927 : 0.0;
      q.z += sin(ph + back)*side*(0.15 + 0.08*icol.b)*(HIP - q.y)/HIP;
    } else q.y += (0.02 + 0.03*icol.b)*abs(cos(ph));
    float a = icol.r*6.2831853, c = cos(a), s = sin(a);
    q.xz = vec2(q.x*c + q.z*s, -q.x*s + q.z*c);
    n.xz = vec2(n.x*c + n.z*s, -n.x*s + n.z*c);
  }
  vec3 l = q*isize, w = ipos + place_it(l);
  wpos=w; lpos=q+vec3(0.5,0.0,0.5); col=icol; id=iid; layer=ilayer; sz=isize; suv=iuv; edge=iedge; hgt=l.y;
  ln = normalize(n/max(isize, vec3(1e-4)));
  vn = normalize(turn_it(ln, l.x));
  gl_Position = vp*vec4(w,1); }
