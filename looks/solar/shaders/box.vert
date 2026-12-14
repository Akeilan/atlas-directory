#version 330 core
// Every block is one instance of a single cube: where it stands, its size, its colour.
layout(location=0) in vec3 p; layout(location=1) in vec3 nrm;
layout(location=2) in vec3 ipos; layout(location=3) in vec3 isize; layout(location=4) in vec4 icol;
layout(location=5) in uint iid; layout(location=6) in int ilayer;
uniform mat4 vp; flat out int layer; out vec3 wpos; out vec3 lpos; out vec3 vn; out vec4 col; flat out uint id; out vec3 sz;
void main(){ vec3 w = ipos + vec3(p.x*isize.x, p.y*isize.y, p.z*isize.z);
  wpos=w; lpos=p+vec3(0.5,0.0,0.5); vn=nrm; col=icol; id=iid; layer=ilayer; sz=isize; gl_Position = vp*vec4(w,1); }
