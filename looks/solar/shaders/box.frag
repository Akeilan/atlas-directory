#version 330 core
// Solar: neon edges on dark blocks. col.a says what a block is:
// 255 a file, 128 a folder's platform, 254/127 chosen, 253 being saved,
// 252 a drive not mounted, 251 a drive's island, 250 a gauge's empty track.
in vec3 wpos; in vec3 lpos; in vec3 vn; in vec4 col; flat in uint id; in vec3 sz; flat in int layer;
uniform sampler2DArray tiles; uniform uint hover; uniform uint focus; uniform float t; out vec4 o;
uniform vec3 eye; uniform vec2 fogd; float fog(vec3 w){ return clamp((length(w-eye)-fogd.x)/fogd.y, 0.0, 1.0); }
void main(){
  bool platform = col.a < 0.75;
  vec3 a = abs(vn);
  vec2 uv = a.x > 0.5 ? lpos.zy*sz.zy : a.y > 0.5 ? lpos.xz*sz.xz : lpos.xy*sz.xy;
  vec2 ext = a.x > 0.5 ? sz.zy : a.y > 0.5 ? sz.xz : sz.xy;
  vec2 e2 = min(uv, ext-uv); float edge = min(e2.x, e2.y);
  float px = fwidth(edge);
  float line = 1.0 - smoothstep(0.02, 0.02 + 1.5*px, edge);
  float glow = exp(-edge*6.0)*0.35;
  float light = 0.45 + 0.55*max(dot(vn, normalize(vec3(0.4,1.0,0.6))), 0.0);
  vec3 body = platform ? L_PLATFORM*light : col.rgb*0.42*light;
  vec3 c = body + col.rgb*(line*1.1 + glow);
  vec3 pic = texture(tiles, vec3(lpos.xz, float(max(layer, 0)))).rgb;
  bool symbol = layer >= L_PREVIEWS;
  if (symbol && vn.y > 0.5) c = mix(c*0.75, mix(col.rgb, vec3(1.0), 0.45), pic.g);
  else if (layer >= 0 && vn.y > 0.5) c = mix(pic, min(col.rgb*1.1, vec3(1.0)), line);
  float a255 = col.a*255.0;
  if (abs(a255-254.0) < 0.5 || abs(a255-127.0) < 0.5)
    c = mix(c, L_CHOSEN, 0.45) + L_CHOSEN*(line*1.4 + glow);
  bool chosen = abs(a255-254.0) < 0.5 || abs(a255-127.0) < 0.5;
  if (id == hover && chosen) c = mix(c, vec3(1.0), 0.12 + 0.6*line);
  else if (id == hover && layer >= 0 && !symbol && vn.y > 0.5) c = mix(c*1.1, vec3(1.0), smoothstep(0.35, 1.0, max(line, glow*2.5)));
  else if (id == hover) c = mix(c, vec3(1.0), 0.35) + col.rgb*0.3;
  if (id == focus && platform) c += L_FOCUS;
  if (abs(a255-253.0) < 0.5) {                     /* a file about to be saved: glowing, pulsing */
    float p = 0.6 + 0.4*sin(t*3.2);
    c = mix(L_SAVING, vec3(1.0), line) * (0.55 + 0.6*p) + L_SAVING*glow*2.0*p; }
  if (abs(a255-251.0) < 0.5)                         /* a drive's island: dark ground, a faint rim */
    c = L_ISLAND*light + col.rgb*(line*0.55 + glow*0.35) + (id == hover ? vec3(0.03,0.03,0.08) : vec3(0.0));
  if (abs(a255-250.0) < 0.5) c = col.rgb*0.18*light + col.rgb*line*0.5;   /* a gauge's empty track */
  if (abs(a255-252.0) < 0.5) {                     /* a base not mounted: dashed outline, see-through */
    float dash = step(0.45, fract((uv.x + uv.y)*1.4));
    float l = line*dash;
    if (l < 0.15) discard; c = col.rgb*(0.8 + 0.6*l);
    if (id == hover) c = c*1.5 + vec3(0.04,0.04,0.1); }
  o = vec4(mix(c, L_BACKGROUND, fog(wpos)), 1.0); }
