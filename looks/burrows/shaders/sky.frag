// Burrows: the sky over the meadow, and far off, all the way round, a range of
// snow-capped mountains in the haze. Out at the far plane, behind everything:
// they turn as the view turns but come no nearer, as mountains that far off
// do. (Atlas draws a look's sky.frag, if it has one, before anything else.)
in vec3 ray; uniform vec3 eye; uniform vec2 fogd; out vec4 o;

float h1(float n){ return fract(sin(n*127.1)*43758.5453); }
float h2(vec2 p){ return fract(sin(dot(p, vec2(127.1, 311.7)))*43758.5453); }
float vn2(vec2 p){ vec2 i = floor(p), f = fract(p); f = f*f*(3.0 - 2.0*f);
  return mix(mix(h2(i), h2(i + vec2(1, 0)), f.x), mix(h2(i + vec2(0, 1)), h2(i + vec2(1, 1)), f.x), f.y); }

const float TAU = 6.2831853;
const vec3 HAZE = mix(L_BACKGROUND, vec3(0.42, 0.62, 0.25), 0.32);   // the land far off, in the haze (as grid.frag)
float ridged(vec2 p){ float n = vn2(p); return 1.0 - abs(2.0*n - 1.0); }
// the mountainside's own relief: crags and gullies, the same size across as down
float relief(vec2 p){ return ridged(p)*0.5 + ridged(p*2.2 + 5.0)*0.3 + vn2(p*5.3 + 9.0)*0.2; }
// a range's skyline: how high (as the tangent of the angle above the horizon)
// it stands at azimuth az; seamless all the way round (noise on a circle).
// A few big sharp peaks, smaller ones on their shoulders, a ragged edge.
float skyline(float az, float seed, float rough, float lo, float hi)
{
  vec2 c = vec2(cos(az), sin(az)), o = vec2(seed, seed*1.7);
  float p = ridged(c*rough + o);
  float h = pow(p, 2.4)*0.66 + vn2(c*rough*2.3 + o + 4.0)*0.20 + ridged(c*rough*6.0 + o + 8.0)*0.10*(0.5 + p) + vn2(c*rough*17.0 + o)*0.04;
  return lo + (hi - lo)*h;
}

// one range, seen in direction (az, e): its colour over col. snow: where its
// snow line is, from its foot (0) to the highest it goes (1); > 1: none
vec3 range(vec3 col, float az, float e, float seed, float rough, float lo, float hi, vec3 rock, float snow_at, float haze)
{
  float h = skyline(az, seed, rough, lo, hi);
  if (e > h) return col;
  float below = h - e, t = e/max(h, 1e-4);                                // t: 0 at its foot, 1 at the skyline
  // its faces: which way the ridge above slopes, over a wider stretch the further down (so faces fan out from the peaks)
  float s = 0.0;
  for (int k = 0; k < 3; k++) {                                            // (over three widths: no hard seams between faces)
    float w = 0.003 + below*(0.45 + 0.45*float(k));
    s += (skyline(az + w, seed, rough, lo, hi) - skyline(az - w, seed, rough, lo, hi))/(2.0*w)/3.0;
  }
  float lit = clamp(0.82 - s*5.0, 0.42, 1.3);                              // the sun from the west
  // rock: ribs and gullies running down it, a little scree
  vec2 g = vec2(az*55.0 + e*30.0*clamp(s*3.0, -1.0, 1.0), e*30.0) + seed;  // (ribs lean the way the face does)
  float rib = vn2(g)*0.5 + vn2(g*2.6 + 5.0)*0.3 + vn2(g*6.3 + 2.0)*0.2;
  vec3 c = rock*lit*(0.82 + 0.3*rib);
  c *= 1.0 + 0.12*smoothstep(0.004, 0.0, below);                          // light catching the crest
  if (snow_at <= 1.0) {                                                    // snow on the tops: above its line, ragged, longer down the gullies
    // the line: rolling gently along, lower down the gullies (streaks of snow down them, rock ribs bare between)
    float streak = vn2(vec2(az*45.0 + e*30.0*clamp(s*3.0, -1.0, 1.0), e*12.0 + seed));
    float line = lo + (hi - lo)*snow_at + (hi - lo)*0.10*(vn2(vec2(az*12.0, seed)) - 0.5) - (hi - lo)*0.08*smoothstep(0.4, 0.8, streak);
    float sn = smoothstep(line - 0.0015, line + 0.0015, e);
    vec3 sc = mix(vec3(0.74, 0.80, 0.92), vec3(1.0, 0.99, 0.96), clamp((lit - 0.42)/0.8, 0.0, 1.0));   // blue in shadow, white in sun
    c = mix(c, sc, sn);
  }
  // the air between: hazier the further, and mist at its foot
  float mist = haze + (1.0 - haze)*pow(1.0 - t, 2.5)*0.85;
  c = mix(c, mix(L_BACKGROUND, HAZE, pow(1.0 - t, 2.0)), clamp(mist, 0.0, 1.0));
  return mix(col, c, smoothstep(0.0, 0.0015, below));                     // a soft edge against what's behind
}

void main()
{
  vec3 d = normalize(ray);
  float hz = max(length(d.xz), 1e-4), e = d.y/hz, az = atan(d.x, -d.z);
  // the sky: summer haze at the horizon, bluer overhead, a few soft clouds
  vec3 col = mix(L_BACKGROUND, vec3(0.56, 0.73, 0.89), smoothstep(0.0, 0.7, e));
  if (e > 0.02) {
    vec2 q = d.xz/max(d.y, 0.05)*1.2;
    float cl = vn2(q*1.1)*0.55 + vn2(q*2.3 + 7.0)*0.3 + vn2(q*5.1 + 3.0)*0.15;
    float c = smoothstep(0.55, 0.8, cl)*smoothstep(0.02, 0.2, e);
    col = mix(col, vec3(1.0, 0.99, 0.97)*(0.92 + 0.1*vn2(q*4.0)), c*0.85);
  }
  // the ranges, furthest first
  col = range(col, az, e, 3.0, 3.2, 0.020, 0.115, vec3(0.56, 0.62, 0.74), 0.68, 0.50);   // the far range, pale, snow on its tops
  col = range(col, az, e, 11.0, 1.9, 0.022, 0.215, vec3(0.40, 0.44, 0.54), 0.48, 0.18);  // the high range: snow-capped peaks
  col = range(col, az, e, 23.0, 4.5, 0.004, 0.034, vec3(0.34, 0.47, 0.38), 2.0, 0.28);   // the foothills, green-blue
  if (e < 0.0) {                                                           // the meadow, on out to the horizon, in the haze
    float r = eye.y/max(-d.y, 1e-4);
    float f = clamp((r - fogd.x)/fogd.y, 0.0, 1.0);
    col = mix(vec3(0.42, 0.62, 0.25), HAZE, f);
  }
  o = vec4(col, 1.0);
}
