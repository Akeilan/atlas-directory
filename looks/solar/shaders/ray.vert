#version 330 core
// Light rays fanning up and out from the edges of the square where a file is
// about to be saved: four sheets, made from the vertex number alone.
uniform mat4 vp; uniform vec3 c; uniform vec2 hs; out vec2 uv;
void main(){
  int e = gl_VertexID / 6, k = gl_VertexID % 6;
  int ks[6] = int[6](0,1,2,0,2,3); int q = ks[k];
  float u = (q == 1 || q == 2) ? 1.0 : 0.0, v = (q >= 2) ? 1.0 : 0.0;
  vec2 dirs[4] = vec2[4](vec2(0,1), vec2(1,0), vec2(0,-1), vec2(-1,0));
  vec2 out_ = dirs[e], along = vec2(-out_.y, out_.x);
  float ho = dot(abs(out_), hs), ha = dot(abs(along), hs);   /* half its depth or width */
  float H = 1.2, spread = H*0.55;               /* the same for every file, big or small */
  vec2 xz = c.xz + out_*ho + along*ha*(u*2.0-1.0)*(1.0 + v*0.35) + out_*spread*v;
  uv = vec2(u + float(e), v);
  gl_Position = vp*vec4(xz.x, c.y + H*v, xz.y, 1.0); }
