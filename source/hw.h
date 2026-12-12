#pragma once
// Handwriting: the $P point-cloud recognizer (Vatavu, Anthony & Wobbrock) with
// hand-made capital-letter templates (hw_templates.h, generated from the same
// shapes the preview uses). Stroke order and direction don't matter.

#define HW_MAX_POINTS 1024

typedef struct {
    float x[HW_MAX_POINTS], y[HW_MAX_POINTS];
    int stroke[HW_MAX_POINTS];   // which stroke each point belongs to
    int count;
    int strokes;
} HwInk;

typedef struct { char ch; float score; } HwCandidate;

void hw_clear(HwInk *ink);
void hw_begin_stroke(HwInk *ink);
void hw_add_point(HwInk *ink, float x, float y);

// Fills out[] with letters A-Z, best (lowest score) first. Returns how many (0 if
// there's too little ink), at most 26.
int hw_recognize(const HwInk *ink, HwCandidate *out);
