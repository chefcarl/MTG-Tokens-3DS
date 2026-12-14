#pragma once
// 3D dice, drawn with citro2d from real 3D shapes (a cube and an icosahedron)
// seen from straight above, as if the 3DS were lying on the table.
//   d6s:  +1/+1 counters, resting on the card (8 counters = a 6 and a 2).
//   d20s: how many copies are in each pile (one per screen).
// Sizes are true to life against a 63 x 88 mm card: a 16 mm d6, a 20 mm d20.
#include <stdbool.h>
#include <stdint.h>

#define DIE_MM      16.0f
#define D20_MM      20.0f
#define CARD_MM_H   88.0f

enum { D20_BOTTOM, D20_TOP };

// Where the card being drawn sits on the screen (portrait coordinates), so the
// dice can be turned with it and get the right perspective.
typedef struct {
    float cx, cy;      // card center
    float angle;       // degrees, as passed to draw_card
    float unit;        // portrait pixels per frame unit
    float scrW, scrH;  // the screen's portrait size
} CardPlace;

void dice_tick(void);                   // once per frame
void dice_roll_d6(int counters, bool added);   // a counter was added/removed
// Call every frame with each pile's size; the d20 rolls when it changes.
void dice_d20_count(int screen, int count, bool enabled);

// Draws the d6s for `counters` in the card's own frame units (the view is
// already set to the card, origin at its center). frameW/H: the frame size.
void dice_draw_d6s(int counters, const char *colors, const CardPlace *place,
                   float frameW, float frameH);
// Draws the d20s for a pile of `count` copies: one die per 20 (23 = a 20 and a 3),
// up to 3, at pos[0], pos[1]... (portrait coordinates). Past 60 the last die
// gets a "x65" tag. pxPerMm: this screen's card scale.
void dice_draw_d20s(int screen, const float (*pos)[2], int npos, int count, float pxPerMm,
                    const char *colors, float scrW, float scrH);

// Provided by main.c: centered text (bold) at the current view.
void ui_dice_number(float cx, float cy, float scale, uint32_t color, const char *str);
