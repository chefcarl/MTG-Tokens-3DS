#include "dice.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef DICE_TEST
#include <3ds.h>
#include <citro2d.h>
#endif

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define FRAME_H_UNITS 240.0f            // the card frame is 172 x 240 units (63 x 88 mm)
#define DIE  (FRAME_H_UNITS * DIE_MM / CARD_MM_H)   // d6 edge in frame units (~43.6)
#define ROLL_FRAMES 36
#define PERSP 0.0f                      // no perspective: it would widen dice near the edges
#define D6_MAX 4                        // 2 x 2 on the card (24 counters)

// ---------------------------------------------------------------------------
// 3x3 matrices (row-major) and vectors
// ---------------------------------------------------------------------------
typedef struct { float m[9]; } M3;
typedef struct { float x, y, z; } V3;

static M3 m3_mul(M3 a, M3 b)
{
    M3 c;
    for (int r = 0; r < 3; r++)
        for (int k = 0; k < 3; k++)
            c.m[r * 3 + k] = a.m[r * 3] * b.m[k] + a.m[r * 3 + 1] * b.m[3 + k] + a.m[r * 3 + 2] * b.m[6 + k];
    return c;
}
static V3 m3_ap(M3 a, V3 v)
{
    return (V3){ a.m[0] * v.x + a.m[1] * v.y + a.m[2] * v.z,
                 a.m[3] * v.x + a.m[4] * v.y + a.m[5] * v.z,
                 a.m[6] * v.x + a.m[7] * v.y + a.m[8] * v.z };
}
static M3 m3_axis(V3 a, float t)
{
    float c = cosf(t), s = sinf(t), k = 1 - c, x = a.x, y = a.y, z = a.z;
    return (M3){{ c + x * x * k, x * y * k - z * s, x * z * k + y * s,
                  y * x * k + z * s, c + y * y * k, y * z * k - x * s,
                  z * x * k - y * s, z * y * k + x * s, c + z * z * k }};
}
static M3 rx(float t) { return m3_axis((V3){1, 0, 0}, t); }
static M3 ry(float t) { return m3_axis((V3){0, 1, 0}, t); }
static M3 rz(float t) { return m3_axis((V3){0, 0, 1}, t); }
static V3 v_add(V3 a, V3 b) { return (V3){ a.x + b.x, a.y + b.y, a.z + b.z }; }
static V3 v_scale(V3 a, float s) { return (V3){ a.x * s, a.y * s, a.z * s }; }
static V3 v_norm(V3 a) { float l = sqrtf(a.x * a.x + a.y * a.y + a.z * a.z); return l > 0 ? v_scale(a, 1 / l) : a; }
static float v_dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 v_cross(V3 a, V3 b) { return (V3){ a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }

static V3 LIGHT;                         // from the upper left, toward the viewer
static float frand(void) { return (float)rand() / RAND_MAX; }

// ---------------------------------------------------------------------------
// Colors: the dice take the token's color identity
// ---------------------------------------------------------------------------
typedef struct { float body[3], ink[3]; } DiceColor;
static DiceColor dice_color(const char *c)
{
    static const DiceColor W = {{246, 241, 227}, {30, 26, 22}}, U = {{44, 92, 170}, {245, 245, 250}},
        B = {{46, 42, 48}, {232, 228, 236}}, R = {{184, 46, 36}, {250, 244, 236}},
        G = {{40, 120, 64}, {245, 250, 240}}, M = {{201, 165, 74}, {40, 30, 12}},
        C = {{168, 170, 176}, {28, 28, 32}};
    if (!c || !c[0]) return C;
    if (strlen(c) >= 2) return M;
    switch (c[0]) {
    case 'W': return W; case 'U': return U; case 'B': return B;
    case 'R': return R; case 'G': return G; default: return C;
    }
}
static uint32_t shade(const float *rgb, float k, float a)
{
    int r = (int)(rgb[0] * k), g = (int)(rgb[1] * k), b = (int)(rgb[2] * k);
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    int al = (int)(a * 255);
    if (al < 0) al = 0;
    if (al > 255) al = 255;
    return (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16) | ((uint32_t)al << 24);   // = C2D_Color32
}

// ---------------------------------------------------------------------------
// Drawing primitives (thin wrappers so the math can be tested on a PC)
// ---------------------------------------------------------------------------
#ifndef DICE_TEST
static void tri(float x0, float y0, float x1, float y1, float x2, float y2, uint32_t c)
{
    C2D_DrawTriangle(x0, y0, c, x1, y1, c, x2, y2, c, 0.5f);
}
static void circle(float x, float y, float r, uint32_t c) { C2D_DrawCircleSolid(x, y, 0.5f, r, c); }
static void rect(float x, float y, float w, float h, uint32_t c) { C2D_DrawRectSolid(x, y, 0.5f, w, h, c); }
// Draws in a 2D plane given by an affine map: local (1,0) -> (ux,uy), (0,1) -> (vx,vy), origin (ox,oy).
static C3D_Mtx savedView;
static void plane_begin(float ux, float uy, float vx, float vy, float ox, float oy)
{
    C2D_ViewSave(&savedView);
    C3D_Mtx a, out;
    Mtx_Identity(&a);
    a.r[0].x = ux; a.r[0].y = vx; a.r[0].w = ox;
    a.r[1].x = uy; a.r[1].y = vy; a.r[1].w = oy;
    Mtx_Multiply(&out, &savedView, &a);
    C2D_ViewRestore(&out);
}
static void plane_end(void) { C2D_ViewRestore(&savedView); }
#else
void tri(float, float, float, float, float, float, uint32_t);
void circle(float, float, float, uint32_t);
void rect(float, float, float, float, uint32_t);
void plane_begin(float, float, float, float, float, float);
void plane_end(void);
#endif

// Soft shadow: a few stacked translucent circles.
static void soft_shadow(float x, float y, float r, float strength)
{
    for (int i = 0; i < 4; i++) {
        float k = 1.0f - i * 0.2f;
        circle(x, y, r * k, (uint32_t)((int)(255 * strength * 0.3f) << 24));
    }
}

// Convex outline of the projected corners, filled, with rounded edges of radius rr.
static void hull_fill(float (*p)[2], int n, float rr, uint32_t c)
{
    // Andrew's monotone chain (handles corners that land on the same spot)
    int ord[16], idx[34], h = 0;
    if (n > 16) n = 16;
    for (int i = 0; i < n; i++) ord[i] = i;
    for (int i = 1; i < n; i++) {
        int v = ord[i], j = i - 1;
        while (j >= 0 && (p[ord[j]][0] > p[v][0] || (p[ord[j]][0] == p[v][0] && p[ord[j]][1] > p[v][1]))) { ord[j + 1] = ord[j]; j--; }
        ord[j + 1] = v;
    }
    #define CROSS(o, a, b) ((p[a][0] - p[o][0]) * (p[b][1] - p[o][1]) - (p[a][1] - p[o][1]) * (p[b][0] - p[o][0]))
    for (int i = 0; i < n; i++) {                       // lower hull
        while (h >= 2 && CROSS(idx[h - 2], idx[h - 1], ord[i]) <= 0) h--;
        idx[h++] = ord[i];
    }
    for (int i = n - 2, lo = h + 1; i >= 0; i--) {      // upper hull
        while (h >= lo && CROSS(idx[h - 2], idx[h - 1], ord[i]) <= 0) h--;
        idx[h++] = ord[i];
    }
    #undef CROSS
    h--;                                                // last point repeats the first
    if (h < 3) return;
    for (int i = 1; i + 1 < h; i++)
        tri(p[idx[0]][0], p[idx[0]][1], p[idx[i]][0], p[idx[i]][1], p[idx[i + 1]][0], p[idx[i + 1]][1], c);
    if (rr <= 0) return;
    for (int i = 0; i < h; i++) {
        float *a = p[idx[i]], *b = p[idx[(i + 1) % h]];
        float dx = b[0] - a[0], dy = b[1] - a[1], l = sqrtf(dx * dx + dy * dy);
        if (l <= 0) continue;
        float nx = dy / l * rr, ny = -dx / l * rr;        // outward for this winding
        tri(a[0], a[1], b[0], b[1], b[0] + nx, b[1] + ny, c);
        tri(a[0], a[1], b[0] + nx, b[1] + ny, a[0] + nx, a[1] + ny, c);
        tri(a[0], a[1], b[0], b[1], b[0] - nx, b[1] - ny, c);   // either winding is covered
        tri(a[0], a[1], b[0] - nx, b[1] - ny, a[0] - nx, a[1] - ny, c);
        circle(a[0], a[1], rr, c);
    }
}

// ---------------------------------------------------------------------------
// d6
// ---------------------------------------------------------------------------
static const signed char PIPS[7][6][2] = {
    {{0}}, {{0, 0}}, {{-1, -1}, {1, 1}}, {{-1, -1}, {0, 0}, {1, 1}},
    {{-1, -1}, {1, -1}, {-1, 1}, {1, 1}}, {{-1, -1}, {1, -1}, {0, 0}, {-1, 1}, {1, 1}},
    {{-1, -1}, {1, -1}, {-1, 0}, {1, 0}, {-1, 1}, {1, 1}},
};
// value -> normal, u, v; opposite faces add up to 7
static const V3 FACE_N[7] = {{0}, {0, 0, 1}, {0, 1, 0}, {1, 0, 0}, {-1, 0, 0}, {0, -1, 0}, {0, 0, -1}};
static const V3 FACE_U[7] = {{0}, {1, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {1, 0, 0}, {1, 0, 0}};
static const V3 FACE_V[7] = {{0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {0, 0, 1}, {0, 0, 1}, {0, -1, 0}};
static M3 faceUp[7];                    // turns face v toward the viewer

typedef struct { int idx; float t; V3 axis; float spin; bool isNew; bool on; } Roll;
static Roll d6Roll;
#define D20_MAX 3                       // per screen: 1 die per 20 copies
static Roll d20Roll[2][D20_MAX];
static int d20Shown[2] = { -1, -1 };
static float d20Drift[2][D20_MAX];
static int d20_value(int count, int i) { int v = count - 20 * i; return v < 0 ? 0 : v > 20 ? 20 : v; }

static void init_tables(void);
static bool tablesReady;

static float layer_rand(int i, float off)
{
    float x = sinf((i + off) * 127.1f + 311.7f) * 43758.5453f;
    return x - floorf(x);
}

static void start_roll(Roll *r, int idx, bool isNew)
{
    V3 a = v_norm((V3){ frand() - 0.5f, frand() - 0.5f, frand() - 0.5f });
    if (a.x == 0 && a.y == 0 && a.z == 0) a = (V3){ 0, 0, 1 };
    *r = (Roll){ idx, 0, a, (float)M_PI * (2.5f + frand() * 1.5f), isNew, true };
}

void dice_roll_d6(int counters, bool added)
{
    if (added) { start_roll(&d6Roll, (counters - 1) / 6, counters % 6 == 1); return; }
    if (counters % 6) start_roll(&d6Roll, counters / 6, false);
    else d6Roll.on = false;              // that die went away
}

void dice_d20_count(int screen, int count, bool enabled)
{
    int was = d20Shown[screen];
    d20Shown[screen] = count;
    if (was < 0 || !enabled || count == was) return;
    // roll each die whose number changed (a new die rolls in)
    for (int i = 0; i < D20_MAX; i++) {
        int a = d20_value(was, i), b = d20_value(count, i);
        if (a != b && b > 0) { start_roll(&d20Roll[screen][i], i, a == 0); d20Drift[screen][i] = (frand() - 0.5f) * 16; }
    }
}

void dice_tick(void)
{
    Roll *all[1 + 2 * D20_MAX] = { &d6Roll };
    for (int s = 0; s < 2; s++) for (int i = 0; i < D20_MAX; i++) all[1 + s * D20_MAX + i] = &d20Roll[s][i];
    for (int i = 0; i < 1 + 2 * D20_MAX; i++)
        if (all[i]->on && (all[i]->t += 1.0f / ROLL_FRAMES) >= 1.0f) all[i]->on = false;
}

// lift above the card during a roll: drops in, one small bounce
static float roll_lift(float t)
{
    return t < 0.62f ? 1 - (t / 0.62f) * (t / 0.62f) : 0.16f * sinf((float)M_PI * (t - 0.62f) / 0.38f);
}

#ifdef DICE_TEST
int dice_test_cur;
#endif
static void draw_die(float cx, float cy, int val, float yaw, int idx, DiceColor col,
                     float cardAng, float nx, float ny)
{
#ifdef DICE_TEST
    dice_test_cur = idx;
#endif
    float lift = 0, alpha = 1, ox = 0, oy = 0;
    M3 M = m3_mul(rz(yaw), faceUp[val]);
    if (d6Roll.on && d6Roll.idx == idx) {
        float t = d6Roll.t, e = 1 - (1 - t) * (1 - t) * (1 - t);
        M = m3_mul(rz(yaw), m3_mul(m3_axis(d6Roll.axis, d6Roll.spin * (1 - e)), faceUp[val]));
        lift = roll_lift(t);              // only softens the shadow: the die tumbles in place
        if (d6Roll.isNew) alpha = t * 5 > 1 ? 1 : t * 5;
    }
    M3 W = m3_mul(rz(cardAng), M), back = rz(-cardAng);
    float h = DIE / 2;
    #define PROJ(v, out) do { V3 q_ = v_scale(m3_ap(W, v), h); q_.x += nx * q_.z * PERSP * 2; q_.y += ny * q_.z * PERSP * 2; \
        V3 p_ = m3_ap(back, q_); (out)[0] = cx + ox + p_.x; (out)[1] = cy + oy + p_.y; } while (0)

    soft_shadow(cx + 3, cy + 4, DIE * 0.66f, (0.42f - 0.22f * lift) * alpha);

    float corners[8][2];
    int k = 0;
    for (int x = -1; x <= 1; x += 2)
        for (int y = -1; y <= 1; y += 2)
            for (int z = -1; z <= 1; z += 2) { PROJ(((V3){ x * 0.93f, y * 0.93f, z * 0.93f }), corners[k]); k++; }
    hull_fill(corners, 8, DIE * 0.06f, shade(col.body, 0.74f, alpha));

    // visible faces, back to front
    int order[6], n = 0;
    float zs[7];
    for (int v = 1; v <= 6; v++) {
        zs[v] = m3_ap(W, FACE_N[v]).z;
        if (zs[v] > 0.02f) order[n++] = v;
    }
    for (int i = 1; i < n; i++) { int v = order[i], j = i - 1; while (j >= 0 && zs[order[j]] > zs[v]) { order[j + 1] = order[j]; j--; } order[j + 1] = v; }
    for (int i = 0; i < n; i++) {
        int v = order[i];
        float o[2], pu[2], pv[2];
        PROJ(FACE_N[v], o);
        PROJ(v_add(FACE_N[v], FACE_U[v]), pu);
        PROJ(v_add(FACE_N[v], FACE_V[v]), pv);
        V3 lit = m3_ap(W, FACE_N[v]);
        float L = v_dot(lit, LIGHT);
        float b = 0.62f + 0.38f * (L > 0 ? L : 0);
        plane_begin(pu[0] - o[0], pu[1] - o[1], pv[0] - o[0], pv[1] - o[1], o[0], o[1]);
        uint32_t face = shade(col.body, b, alpha);
        const float r = 0.32f, e = 0.9f;
        rect(-e + r, -e, 2 * (e - r), 2 * e, face);
        rect(-e, -e + r, 2 * e, 2 * (e - r), face);
        circle(-e + r, -e + r, r, face); circle(e - r, -e + r, r, face);
        circle(-e + r, e - r, r, face);  circle(e - r, e - r, r, face);
        uint32_t ink = shade(col.ink, 0.65f + 0.35f * b, alpha);
        for (int p = 0; p < v; p++) circle(PIPS[v][p][0] * 0.5f, PIPS[v][p][1] * 0.5f, 0.17f, ink);
        plane_end();
    }
    #undef PROJ
}

void dice_draw_d6s(int counters, const char *colors, const CardPlace *place, float frameW, float frameH)
{
    if (counters <= 0) return;
    if (!tablesReady) init_tables();
    DiceColor col = dice_color(colors);
    float ang = place->angle * (float)M_PI / 180;
    // A 2 x 2 grid (frame units from the card's center), spaced so that two dice
    // never touch, even mid-tumble: a tumbling cube stays inside a circle of
    // radius 0.866 x its edge. The first die sits lower right, above the P/T.
    static const float GRID[D6_MAX][2] = { { 49, 62 }, { -28, 62 }, { 49, -16 }, { -28, -16 } };
    (void)frameW; (void)frameH;
    for (int i = 0, left = counters; left > 0 && i < D6_MAX; i++, left -= 6) {
        int v = left > 6 ? 6 : left;
        float ja = (layer_rand(i + 40, 0.71f) * 2 - 1) * 4;
        float lx = GRID[i][0], ly = GRID[i][1];
        // where that is on the screen, for the perspective
        float sx = place->cx + (lx * cosf(ang) - ly * sinf(ang)) * place->unit;
        float sy = place->cy + (lx * sinf(ang) + ly * cosf(ang)) * place->unit;
        float nx = sx / place->scrW * 2 - 1, ny = sy / place->scrH * 2 - 1;
        draw_die(lx, ly, v, ja * 4 * (float)M_PI / 180, i, col, ang, nx, ny);
    }
}

// ---------------------------------------------------------------------------
// d20
// ---------------------------------------------------------------------------
#define PHI 1.6180339887f
static V3 icoV[12];
typedef struct { int v[3]; V3 c, n, up, right; int num; } IcoFace;
static IcoFace icoF[20];
static M3 icoRest[21];                  // by number: that face up, its number upright
static float icoR;

static void init_tables(void)
{
    LIGHT = v_norm((V3){ -0.45f, -0.6f, 0.75f });
    faceUp[1] = rx(0); faceUp[6] = rx((float)M_PI);
    faceUp[2] = rx((float)M_PI / 2); faceUp[5] = rx(-(float)M_PI / 2);
    faceUp[3] = ry(-(float)M_PI / 2); faceUp[4] = ry((float)M_PI / 2);

    const float V[12][3] = {{0, 1, PHI}, {0, -1, PHI}, {0, 1, -PHI}, {0, -1, -PHI}, {1, PHI, 0}, {-1, PHI, 0},
                            {1, -PHI, 0}, {-1, -PHI, 0}, {PHI, 0, 1}, {-PHI, 0, 1}, {PHI, 0, -1}, {-PHI, 0, -1}};
    for (int i = 0; i < 12; i++) icoV[i] = (V3){ V[i][0], V[i][1], V[i][2] };
    icoR = sqrtf(1 + PHI * PHI);
    int nf = 0;
    #define D(a, b) sqrtf((icoV[a].x - icoV[b].x) * (icoV[a].x - icoV[b].x) + (icoV[a].y - icoV[b].y) * (icoV[a].y - icoV[b].y) + (icoV[a].z - icoV[b].z) * (icoV[a].z - icoV[b].z))
    for (int i = 0; i < 12; i++)
        for (int j = i + 1; j < 12; j++)
            for (int k = j + 1; k < 12; k++)
                if (fabsf(D(i, j) - 2) < 1e-3f && fabsf(D(j, k) - 2) < 1e-3f && fabsf(D(i, k) - 2) < 1e-3f && nf < 20) {
                    IcoFace *f = &icoF[nf++];
                    f->v[0] = i; f->v[1] = j; f->v[2] = k;
                    f->c = v_scale(v_add(v_add(icoV[i], icoV[j]), icoV[k]), 1.0f / 3);
                    f->n = v_norm(f->c);
                    f->up = v_norm(v_add(icoV[i], v_scale(f->c, -1)));     // numbers point at a corner
                    V3 r = v_cross(f->up, f->n);
                    f->right = v_scale(r, -1);
                    f->num = 0;
                }
    #undef D
    // opposite faces add up to 21
    int next = 1;
    for (int a = 0; a < 20; a++) {
        if (icoF[a].num) continue;
        for (int b = 0; b < 20; b++)
            if (b != a && !icoF[b].num && fabsf(v_dot(icoF[a].n, icoF[b].n) + 1) < 1e-3f) {
                icoF[a].num = next; icoF[b].num = 21 - next; next++;
                break;
            }
    }
    for (int a = 0; a < 20; a++) {
        V3 n = icoF[a].n, ax = { n.y, -n.x, 0 };
        float l = sqrtf(ax.x * ax.x + ax.y * ax.y), ang = acosf(fmaxf(-1, fminf(1, n.z)));
        M3 M = l < 1e-6f ? (n.z > 0 ? rx(0) : rx((float)M_PI)) : m3_axis(v_scale(ax, 1 / l), ang);
        V3 up = m3_ap(M, icoF[a].up);
        icoRest[icoF[a].num] = m3_mul(rz(-(float)M_PI / 2 - atan2f(up.y, up.x)), M);
    }
    tablesReady = true;
}

static void draw_one_d20(int screen, int die, float cx, float cy, int val, int count, bool last,
                         float pxPerMm, DiceColor col, float scrW, float scrH)
{
#ifdef DICE_TEST
    dice_test_cur = 100 + die;
#endif
    Roll *r = &d20Roll[screen][die];
    float alpha = r->on && r->isNew ? (r->t * 5 > 1 ? 1 : r->t * 5) : 1;
    M3 M = m3_mul(rz(0.12f), icoRest[val]);
    float lift = 0, ox = 0, oy = 0;
    if (r->on) {
        float e = 1 - (1 - r->t) * (1 - r->t) * (1 - r->t);
        M = m3_mul(rz(0.12f), m3_mul(m3_axis(r->axis, r->spin * (1 - e)), icoRest[val]));
        lift = roll_lift(r->t);          // tumbles in place; only the shadow changes
    }
    float k = D20_MM / 2 * pxPerMm / icoR;
    float nx = cx / scrW * 2 - 1, ny = cy / scrH * 2 - 1;
    #define PROJ(v, out) do { V3 q_ = v_scale(m3_ap(M, v), k); q_.x += nx * q_.z * PERSP * 2; q_.y += ny * q_.z * PERSP * 2; \
        (out)[0] = cx + ox + q_.x; (out)[1] = cy + oy + q_.y; } while (0)

    soft_shadow(cx + 3, cy + 4, icoR * k * 0.85f, (0.45f - 0.22f * lift) * alpha);

    // visible faces, back to front
    int order[20], n = 0;
    float zs[20];
    for (int f = 0; f < 20; f++) { zs[f] = m3_ap(M, icoF[f].n).z; if (zs[f] > 0.01f) order[n++] = f; }
    for (int i = 1; i < n; i++) { int v = order[i], j = i - 1; while (j >= 0 && zs[order[j]] > zs[v]) { order[j + 1] = order[j]; j--; } order[j + 1] = v; }
    uint32_t edge = shade(col.body, 0.4f, alpha);
    for (int i = 0; i < n; i++) {
        IcoFace *f = &icoF[order[i]];
        float p[3][2];
        for (int j = 0; j < 3; j++) PROJ(icoV[f->v[j]], p[j]);
        V3 lit = m3_ap(M, f->n);
        float L = v_dot(lit, LIGHT), lam = L > 0 ? L : 0, b = 0.5f + 0.5f * lam;
        // a dark rim (slightly larger triangle) then the face
        float mx = (p[0][0] + p[1][0] + p[2][0]) / 3, my = (p[0][1] + p[1][1] + p[2][1]) / 3;
        tri(p[0][0], p[0][1], p[1][0], p[1][1], p[2][0], p[2][1], edge);
        float s = 0.9f;
        tri(mx + (p[0][0] - mx) * s, my + (p[0][1] - my) * s, mx + (p[1][0] - mx) * s, my + (p[1][1] - my) * s,
            mx + (p[2][0] - mx) * s, my + (p[2][1] - my) * s, shade(col.body, b, alpha));
        // the number, printed flat on the face
        float o[2], pr[2], pd[2];
        PROJ(f->c, o);
        PROJ(v_add(f->c, v_scale(f->right, 0.05f)), pr);
        PROJ(v_add(f->c, v_scale(f->up, -0.05f)), pd);
        char num[4];
        snprintf(num, sizeof(num), "%d", f->num);
        plane_begin(pr[0] - o[0], pr[1] - o[1], pd[0] - o[0], pd[1] - o[1], o[0], o[1]);
        uint32_t ink = shade(col.ink, 0.6f + 0.4f * lam, alpha);
        ui_dice_number(0, 1, 0.5f, ink, num);
        if (f->num == 6 || f->num == 9) rect(-4, 10, 8, 1.8f, ink);
        plane_end();
    }
    #undef PROJ
    if (last && count > 20 * D20_MAX) {   // more than the dice can show
        char tag[12];
        snprintf(tag, sizeof(tag), "x%d", count);
        float y = cy + icoR * k + 4;
        rect(cx - 18, y, 36, 18, 0xFF4BB8F2);   // accent (ABGR)
        ui_dice_number(cx, y + 9, 0.42f, 0xFF1A1A1A, tag);
    }
}

void dice_draw_d20s(int screen, const float (*pos)[2], int npos, int count, float pxPerMm,
                    const char *colors, float scrW, float scrH)
{
    if (count <= 0) return;
    if (!tablesReady) init_tables();
    DiceColor col = dice_color(colors);
    int n = (count + 19) / 20;
    if (n > D20_MAX) n = D20_MAX;
    if (n > npos) n = npos;
    // later dice first, so the first one (in the main spot) is on top
    for (int i = n - 1; i >= 0; i--)
        draw_one_d20(screen, i, pos[i][0], pos[i][1], d20_value(count, i), count, i == n - 1, pxPerMm, col, scrW, scrH);
}

#ifdef DICE_TEST
// for tests: which number faces the viewer at rest for each value
int dice_test_d20_top(int val)
{
    if (!tablesReady) init_tables();
    int best = -1; float bz = -2;
    for (int f = 0; f < 20; f++) { float z = m3_ap(icoRest[val], icoF[f].n).z; if (z > bz) { bz = z; best = f; } }
    return icoF[best].num;
}
int dice_test_d6_top(int val)
{
    if (!tablesReady) init_tables();
    int best = 0; float bz = -2;
    for (int v = 1; v <= 6; v++) { float z = m3_ap(faceUp[val], FACE_N[v]).z; if (z > bz) { bz = z; best = v; } }
    return best;
}
// number upright: the face's "up" points to the top of the screen (y < 0)
float dice_test_d20_up_y(int val)
{
    if (!tablesReady) init_tables();
    for (int f = 0; f < 20; f++) if (icoF[f].num == val) return m3_ap(icoRest[val], icoF[f].up).y;
    return 0;
}
int dice_test_opposites_ok(void)
{
    if (!tablesReady) init_tables();
    for (int a = 0; a < 20; a++) for (int b = 0; b < 20; b++)
        if (fabsf(v_dot(icoF[a].n, icoF[b].n) + 1) < 1e-3f && icoF[a].num + icoF[b].num != 21) return 0;
    int seen[21] = {0};
    for (int a = 0; a < 20; a++) seen[icoF[a].num]++;
    for (int v = 1; v <= 20; v++) if (seen[v] != 1) return 0;
    return 1;
}
#endif
