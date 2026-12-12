#include "hw.h"
#include "hw_templates.h"

#include <float.h>
#include <math.h>
#include <stdbool.h>
#include <string.h>

typedef struct { float x, y; int id; } Pt;

void hw_clear(HwInk *ink) { ink->count = 0; ink->strokes = 0; }

void hw_begin_stroke(HwInk *ink) { ink->strokes++; }

void hw_add_point(HwInk *ink, float x, float y)
{
    if (ink->count >= HW_MAX_POINTS || ink->strokes == 0) return;
    ink->x[ink->count] = x;
    ink->y[ink->count] = y;
    ink->stroke[ink->count] = ink->strokes - 1;
    ink->count++;
}

static float dist(Pt a, Pt b) { return hypotf(a.x - b.x, a.y - b.y); }

// Resamples the ink to HW_N points evenly spaced along the strokes ($P).
static void resample(const Pt *in, int n, Pt *out)
{
    static Pt pts[HW_MAX_POINTS + HW_N + 2];
    int m = n < HW_MAX_POINTS ? n : HW_MAX_POINTS;
    memcpy(pts, in, m * sizeof(Pt));

    float len = 0;
    for (int i = 1; i < m; i++) if (pts[i].id == pts[i - 1].id) len += dist(pts[i - 1], pts[i]);
    float I = len / (HW_N - 1), D = 0;
    int k = 0;
    out[k++] = pts[0];
    for (int i = 1; i < m && k < HW_N; i++) {
        if (pts[i].id != pts[i - 1].id) continue;
        float d = dist(pts[i - 1], pts[i]);
        if (D + d >= I && d > 0) {
            float t = (I - D) / d;
            Pt q = { pts[i - 1].x + t * (pts[i].x - pts[i - 1].x),
                     pts[i - 1].y + t * (pts[i].y - pts[i - 1].y), pts[i].id };
            out[k++] = q;
            // insert q before i so the next segment starts there
            if (m < HW_MAX_POINTS + HW_N) {
                memmove(&pts[i + 1], &pts[i], (m - i) * sizeof(Pt));
                pts[i] = q;
                m++;
            }
            D = 0;
        } else {
            D += d;
        }
    }
    while (k < HW_N) { out[k] = pts[m - 1]; k++; }
}

// resample, scale to a unit box (keeping the shape), move the center to 0,0
static void normalize(const Pt *in, int n, Pt *out)
{
    resample(in, n, out);
    float minX = FLT_MAX, minY = FLT_MAX, maxX = -FLT_MAX, maxY = -FLT_MAX;
    for (int i = 0; i < HW_N; i++) {
        if (out[i].x < minX) minX = out[i].x;
        if (out[i].x > maxX) maxX = out[i].x;
        if (out[i].y < minY) minY = out[i].y;
        if (out[i].y > maxY) maxY = out[i].y;
    }
    float s = fmaxf(maxX - minX, maxY - minY);
    if (s <= 0) s = 1;
    float cx = 0, cy = 0;
    for (int i = 0; i < HW_N; i++) {
        out[i].x = (out[i].x - minX) / s;
        out[i].y = (out[i].y - minY) / s;
        cx += out[i].x; cy += out[i].y;
    }
    cx /= HW_N; cy /= HW_N;
    for (int i = 0; i < HW_N; i++) { out[i].x -= cx; out[i].y -= cy; }
}

static float cloud_dist(const Pt *a, const Pt *b, int start)
{
    bool matched[HW_N] = { false };
    float sum = 0;
    int i = start;
    do {
        int idx = -1;
        float min = FLT_MAX;
        for (int j = 0; j < HW_N; j++) {
            if (matched[j]) continue;
            float d = dist(a[i], b[j]);
            if (d < min) { min = d; idx = j; }
        }
        matched[idx] = true;
        sum += (1.0f - (float)((i - start + HW_N) % HW_N) / HW_N) * min;
        i = (i + 1) % HW_N;
    } while (i != start);
    return sum;
}

static float match(const Pt *a, const Pt *b)
{
    int step = (int)floorf(sqrtf((float)HW_N));
    float min = FLT_MAX;
    for (int i = 0; i < HW_N; i += step) {
        float d1 = cloud_dist(a, b, i), d2 = cloud_dist(b, a, i);
        if (d1 < min) min = d1;
        if (d2 < min) min = d2;
    }
    return min;
}

int hw_recognize(const HwInk *ink, HwCandidate *out)
{
    if (ink->count < 2) return 0;
    static Pt in[HW_MAX_POINTS];
    for (int i = 0; i < ink->count; i++) { in[i].x = ink->x[i]; in[i].y = ink->y[i]; in[i].id = ink->stroke[i]; }
    Pt p[HW_N];
    normalize(in, ink->count, p);

    float best[26];
    for (int c = 0; c < 26; c++) best[c] = FLT_MAX;
    for (int t = 0; t < HW_TEMPLATES; t++) {
        Pt tp[HW_N];
        for (int i = 0; i < HW_N; i++) { tp[i].x = HW_T[t].x[i]; tp[i].y = HW_T[t].y[i]; tp[i].id = 0; }
        float d = match(p, tp);
        int c = HW_T[t].ch - 'A';
        if (d < best[c]) best[c] = d;
    }
    int n = 0;
    for (int c = 0; c < 26; c++) if (best[c] < FLT_MAX) { out[n].ch = (char)('A' + c); out[n].score = best[c]; n++; }
    // sort best first (26 items: insertion sort is plenty)
    for (int i = 1; i < n; i++) {
        HwCandidate v = out[i];
        int j = i - 1;
        while (j >= 0 && out[j].score > v.score) { out[j + 1] = out[j]; j--; }
        out[j + 1] = v;
    }
    return n;
}
