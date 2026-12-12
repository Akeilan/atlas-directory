/* Filescape: the little bit of 3D maths it needs (column-major, like OpenGL). */
#ifndef FS_MATH_H
#define FS_MATH_H
#include <math.h>

typedef struct { float m[16]; } Mat4;

static inline Mat4 mat_mul(Mat4 a, Mat4 b)
{
    Mat4 r;
    for (int c = 0; c < 4; c++)
        for (int rr = 0; rr < 4; rr++) {
            float s = 0;
            for (int k = 0; k < 4; k++) s += a.m[k * 4 + rr] * b.m[c * 4 + k];
            r.m[c * 4 + rr] = s;
        }
    return r;
}

static inline Mat4 mat_perspective(float fovy, float aspect, float zn, float zf)
{
    float f = 1.0f / tanf(fovy / 2);
    Mat4 r = {{0}};
    r.m[0] = f / aspect; r.m[5] = f;
    r.m[10] = (zf + zn) / (zn - zf); r.m[11] = -1;
    r.m[14] = 2 * zf * zn / (zn - zf);
    return r;
}

static inline Mat4 mat_lookat(float ex, float ey, float ez, float cx, float cy, float cz)
{
    float fx = cx - ex, fy = cy - ey, fz = cz - ez;
    float fl = sqrtf(fx * fx + fy * fy + fz * fz); fx /= fl; fy /= fl; fz /= fl;
    float sx = fy * 0 - fz * 1, sy = fz * 0 - fx * 0, sz = fx * 1 - fy * 0;   /* f x up(0,1,0) */
    float sl = sqrtf(sx * sx + sy * sy + sz * sz); sx /= sl; sy /= sl; sz /= sl;
    float ux = sy * fz - sz * fy, uy = sz * fx - sx * fz, uz = sx * fy - sy * fx;
    Mat4 r = {{sx, ux, -fx, 0, sy, uy, -fy, 0, sz, uz, -fz, 0,
               -(sx * ex + sy * ey + sz * ez), -(ux * ex + uy * ey + uz * ez), fx * ex + fy * ey + fz * ez, 1}};
    return r;
}

/* world point -> window pixels; returns 0 if behind the camera */
static inline int project(Mat4 vp, float x, float y, float z, int w, int h, float *sx, float *sy, float *depth)
{
    float cx = vp.m[0] * x + vp.m[4] * y + vp.m[8] * z + vp.m[12];
    float cy = vp.m[1] * x + vp.m[5] * y + vp.m[9] * z + vp.m[13];
    float cw = vp.m[3] * x + vp.m[7] * y + vp.m[11] * z + vp.m[15];
    if (cw <= 0.05f) return 0;
    *sx = (cx / cw * 0.5f + 0.5f) * w;
    *sy = (1 - (cy / cw * 0.5f + 0.5f)) * h;
    *depth = cw;
    return 1;
}
#endif
