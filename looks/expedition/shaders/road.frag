#version 330 core
// Expedition: the roads as a trail of footprints, wandering a little from side
// to side. Drawn on a strip along each road (road_width in look.ini): along is
// how far along the road, across how far from its middle, both in the world's
// units. Everything that isn't a footprint is left as it is (discard).
in vec3 wpos; in float along; in float across; out vec4 o;
uniform vec3 eye; uniform vec2 fogd; float fog(vec3 w){ return clamp((length(w-eye)-fogd.x)/fogd.y, 0.0, 1.0); }
uniform vec3 col;
uniform vec3 span;                // a copy's trail: walked from span.x to span.y, done up to span.z; roads: all of it
uniform vec3 col2;                // (the look's arc_target: Expedition keeps to col, the arc's red ink)
const float STEP = 0.42;          // from one foot to the other
const float GAIT = 0.085;         // each foot's distance from the walker's line
float wander(float s){ return 0.13*sin(s*0.55) + 0.06*sin(s*1.37 + 1.7); }   // the walker's line, from the road's middle
float wander_slope(float s){ return 0.13*0.55*cos(s*0.55) + 0.06*1.37*cos(s*1.37 + 1.7); }
// a footprint, sole and heel, toes forward along +x, in its own frame (units: the world's)
float print(vec2 p, float side){
  p.y *= side;                                   // left and right feet mirror each other
  float sole = length((p - vec2(0.035, 0.006))/vec2(0.075, 0.036));
  float heel = length((p - vec2(-0.07, 0.0))/vec2(0.036, 0.03));
  return min(sole, heel);                        // < 1 inside
}
void main(){
  float k = floor(along/STEP + 0.5);
  float d = 1e9;
  for (float j = -1.0; j <= 1.0; j += 1.0) {     // this step and the ones either side
    float sk = (k + j)*STEP;
    float side = mod(k + j, 2.0) < 0.5 ? 1.0 : -1.0;
    float c = wander(sk) + side*GAIT;
    float ang = atan(wander_slope(sk));
    vec2 q = vec2(along - sk, across - c);
    q = mat2(cos(ang), -sin(ang), sin(ang), cos(ang))*q;   // turned the way the walker goes
    d = min(d, print(q, side));
  }
  float px = fwidth(d);
  float ink = 1.0 - smoothstep(1.0 - px, 1.0 + px, d);
  if (ink < 0.05 || along < span.x || along > span.y) discard;
  vec3 c = along < span.z ? col : mix(col, L_BACKGROUND, 0.55);   // a trail: fresh red prints as far as it's got, faint ahead
  o = vec4(mix(mix(L_BACKGROUND, c, 0.85*ink), L_BACKGROUND, fog(wpos)), 1.0); }
