#version 330 core
// Expedition: a block, or one of the look's buildings (meshes/, by [shapes]),
// stretched to the file's size. Besides Solar's, it passes on where the symbol
// goes on a building (suv) and how far a point is in from its face's outline
// (edge), for the ink lines.
layout(location=0) in vec3 p; layout(location=1) in vec3 nrm;
layout(location=2) in vec3 ipos; layout(location=3) in vec3 isize; layout(location=4) in vec4 icol;
layout(location=5) in uint iid; layout(location=6) in int ilayer;
layout(location=7) in vec2 iuv; layout(location=8) in float iedge;
uniform mat4 vp; flat out int layer; out vec3 wpos; out vec3 lpos; out vec3 vn; out vec4 col; flat out uint id; out vec3 sz;
out vec2 suv; out float edge;
void main(){ vec3 w = ipos + p*isize;
  wpos=w; lpos=p+vec3(0.5,0.0,0.5); col=icol; id=iid; layer=ilayer; sz=isize; suv=iuv; edge=iedge;
  vn = normalize(nrm/max(isize, vec3(1e-4)));          // a sloping face stays right when stretched
  gl_Position = vp*vec4(w,1); }
