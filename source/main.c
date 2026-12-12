// MTG Tokens for 3DS - a token viewer and tracker.
//
// The console is held sideways, like a book. One token type is in play at a
// time. The bottom (touch) screen shows its card; B opens the token menu.
// Tapping a copy slides the card to the top screen, turned to the left
// (TAP_ANGLE). Untapping slides it back. Tokens that sacrifice themselves
// (Treasure, Clue, Food...) slide over and then die: they flash, shudder,
// shrink and fade while flecks scatter (inspired by Inscryption's card deaths).
//
// Everything is drawn in "portrait" coordinates (bottom 240x320, top 240x400)
// and turned 90 degrees onto the real screens by the view transform in
// portrait_begin(). SELECT swaps the screens for left-handed play.

#include <3ds.h>
#include <citro2d.h>

#include <malloc.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tokens.h"
#include "download.h"

#define DATA_DIR    "sdmc:/3ds/mtgtokens/"
#define BOT_W       240     // portrait size of the bottom screen
#define BOT_H       320
#define TOP_W       240     // portrait size of the top screen
#define TOP_H       400
#define CARD_W      230.0f  // full card size on the bottom screen
#define CARD_H      320.0f
#define FRAME_W     172.0f  // size the fallback frame is designed at
#define FRAME_H     240.0f
#define TAP_ANGLE   -45.0f  // degrees; negative turns the card to the left
#define TAP_SCALE   1.0f    // tapped card size on the top screen (1 = same as bottom)
#define TAP_FRAMES  16      // length of the tap/untap animation
#define STRIP_H     26      // grey info bars
#define DEATH_FRAMES 54     // length of the sacrifice (death) animation
#define SPAWN_FRAMES 40     // length of the summon animation for new copies
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#define DEG(d) ((d) * (float)M_PI / 180.0f)

// Extra "keys" produced by touch (bits HID never sets).
#define BTN_TAP     (1u << 16)
#define BTN_DL      (1u << 17)   // the "Download art" bar in the menu

// ---------------------------------------------------------------------------
// Colors
// ---------------------------------------------------------------------------
#define CLR_BG        C2D_Color32(0x1B, 0x1D, 0x24, 0xFF)
#define CLR_PANEL     C2D_Color32(0x26, 0x29, 0x33, 0xFF)
#define CLR_ROW_SEL   C2D_Color32(0x3D, 0x5A, 0x8C, 0xFF)
#define CLR_ROW_ALT   C2D_Color32(0x22, 0x25, 0x2E, 0xFF)
#define CLR_TEXT      C2D_Color32(0xEE, 0xEE, 0xF2, 0xFF)
#define CLR_DIM       C2D_Color32(0x9A, 0x9F, 0xAD, 0xFF)
#define CLR_ACCENT    C2D_Color32(0xF2, 0xB8, 0x4B, 0xFF)
#define CLR_BTN       C2D_Color32(0x34, 0x38, 0x45, 0xFF)
#define CLR_BTN_EDGE  C2D_Color32(0x4A, 0x50, 0x62, 0xFF)
#define CLR_BLACK     C2D_Color32(0x0C, 0x0C, 0x0E, 0xFF)
#define CLR_INK       C2D_Color32(0x1A, 0x1A, 0x1A, 0xFF)
#define CLR_PARCH     C2D_Color32(0xF1, 0xEC, 0xDF, 0xFF)

static u32 token_color(const char *c)
{
    if (strlen(c) >= 2) return C2D_Color32(0xC9, 0xA5, 0x4A, 0xFF); // gold
    switch (c[0]) {
    case 'W': return C2D_Color32(0xD8, 0xCB, 0xA2, 0xFF);
    case 'U': return C2D_Color32(0x3F, 0x7F, 0xBF, 0xFF);
    case 'B': return C2D_Color32(0x55, 0x4C, 0x55, 0xFF);
    case 'R': return C2D_Color32(0xC8, 0x50, 0x3C, 0xFF);
    case 'G': return C2D_Color32(0x3C, 0x8A, 0x52, 0xFF);
    default:  return C2D_Color32(0xA8, 0xA8, 0xA8, 0xFF);
    }
}

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------
// The one token type in play. token < 0 means none chosen yet.
static struct {
    int token;    // index into db.items
    int qty;
    int tapped;
    int counters; // +1/+1 (positive) or -1/-1 (negative), on every copy
} cur = { -1, 0, 0, 0 };

static TokenDB db;
static int *results;
static int resultCount;
static int listSel, listScroll;
static char query[64];
static int colorFilter = CF_ALL;
static Deck *decks;                // from decks.tsv (optional)
static int deckCount;
static int deckFilter = -1;        // -1 = all tokens

static bool menuOpen;
static bool rightHand = true;      // touch screen on the right
static int tapAnim;                // frames left in the tap/untap animation
static bool untapping;             // true: the running animation is an untap
static int animCount;              // copies moving in the running animation
static bool sacrificing;           // a sacrificed copy is sliding over / dying
static int deathAnim;              // frames left in the death animation
static int spawnAnim;              // frames left in the summon animation
static char toast[96];
static int toastTimer;

static C2D_TextBuf textBuf;
static bool drawingTop;

// Image cache: only the token in focus is kept in memory.
// One 256x512 texture, refilled from img/NNNN.tex whenever the token changes.
static C3D_Tex cardTex;
static bool texReady;
static int sheetToken = -1;
static int wantToken = -1;
static int stableFrames;
static Tex3DS_SubTexture cardSub;
static C2D_Image cardImg;
static bool haveImg;

// A token stays chosen even at 0 copies, so Up can add more.
static bool in_play(void) { return cur.token >= 0; }

// ---------------------------------------------------------------------------
// Portrait transform
// ---------------------------------------------------------------------------
// Maps portrait (x right, y down, as the player sees it) onto the landscape
// screen. Right-handed: console turned counter-clockwise, top screen on the
// left. Left-handed: turned clockwise, top screen on the right.
static void portrait_begin(bool top)
{
    drawingTop = top;
    C2D_ViewReset();
    if (rightHand) {
        C2D_ViewTranslate(top ? 400.0f : 320.0f, 0.0f);
        C2D_ViewRotate(DEG(90));
    } else {
        C2D_ViewTranslate(0.0f, 240.0f);
        C2D_ViewRotate(DEG(-90));
    }
}

// Touch point (landscape) -> portrait coordinates on the bottom screen.
static void touch_to_portrait(touchPosition tp, int *x, int *y)
{
    if (rightHand) { *x = tp.py;       *y = 320 - tp.px; }
    else           { *x = 240 - tp.py; *y = tp.px; }
}

// The D-pad turns with the console, so remap it to what the player sees.
static u32 remap_dpad(u32 k)
{
    u32 out = k & ~(u32)(KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT);
    bool up = k & KEY_UP, down = k & KEY_DOWN, left = k & KEY_LEFT, right = k & KEY_RIGHT;
    if (rightHand) {
        if (right) out |= KEY_DUP;
        if (left)  out |= KEY_DDOWN;
        if (up)    out |= KEY_DLEFT;
        if (down)  out |= KEY_DRIGHT;
    } else {
        if (left)  out |= KEY_DUP;
        if (right) out |= KEY_DDOWN;
        if (down)  out |= KEY_DLEFT;
        if (up)    out |= KEY_DRIGHT;
    }
    return out;
}

// Which way the top screen lies, seen from the bottom screen (-1 left, +1 right).
static float top_side(void) { return rightHand ? -1.0f : 1.0f; }

// ---------------------------------------------------------------------------
// Text helpers
// ---------------------------------------------------------------------------
static void draw_text(float x, float y, float s, u32 color, const char *str)
{
    C2D_Text t;
    C2D_TextParse(&t, textBuf, str);
    C2D_TextOptimize(&t);
    C2D_DrawText(&t, C2D_WithColor, x, y, 0.5f, s, s, color);
}

static void draw_textf(float x, float y, float s, u32 color, const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    draw_text(x, y, s, color, buf);
}

static void draw_text_wrap(float x, float y, float s, u32 color, float w, const char *str)
{
    C2D_Text t;
    C2D_TextParse(&t, textBuf, str);
    C2D_TextOptimize(&t);
    C2D_DrawText(&t, C2D_WithColor | C2D_WordWrap, x, y, 0.5f, s, s, color, w);
}

static float text_width(const char *str, float s)
{
    C2D_Text t;
    float w = 0, h = 0;
    C2D_TextParse(&t, textBuf, str);
    C2D_TextGetDimensions(&t, s, s, &w, &h);
    return w;
}

static void draw_text_center(float cx, float y, float s, u32 color, const char *str)
{
    draw_text(cx - text_width(str, s) / 2, y, s, color, str);
}

static void draw_text_right(float rx, float y, float s, u32 color, const char *str)
{
    draw_text(rx - text_width(str, s), y, s, color, str);
}

static void show_toast(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(toast, sizeof(toast), fmt, ap);
    va_end(ap);
    toastTimer = 90; // 1.5 seconds
}

// ---------------------------------------------------------------------------
// Data helpers
// ---------------------------------------------------------------------------
static void refilter(void)
{
    resultCount = 0;
    for (int i = 0; i < db.count; i++)
        if (token_matches(&db.items[i], query, colorFilter) &&
            (deckFilter < 0 || deck_has(&decks[deckFilter], i)))
            results[resultCount++] = i;
    listSel = 0;
    listScroll = 0;
}

// Parses "2/2" into numbers. Returns false for "*/*", "" etc.
static bool parse_pt(const char *pt, int *p, int *t)
{
    char *end;
    if (!pt || !*pt) return false;
    *p = (int)strtol(pt, &end, 10);
    if (end == pt || *end != '/') return false;
    const char *ts = end + 1;
    *t = (int)strtol(ts, &end, 10);
    return end != ts && *end == '\0';
}

// P/T with counters applied, e.g. "3/3". Falls back to the printed P/T.
static void current_pt(char *out, size_t n)
{
    const Token *t = &db.items[cur.token];
    int p, tt;
    if (cur.counters && parse_pt(t->pt, &p, &tt))
        snprintf(out, n, "%d/%d", p + cur.counters, tt + cur.counters);
    else
        snprintf(out, n, "%s", t->pt);
}

static void counter_text(char *out, size_t n)
{
    if (!cur.counters) { out[0] = '\0'; return; }
    snprintf(out, n, "%s x%d", cur.counters > 0 ? "+1/+1" : "-1/-1", abs(cur.counters));
}

// Puts a token in play with one untapped copy. Choosing the token that is
// already in play keeps its copies, taps and counters.
static void choose_token(int tokenIdx)
{
    if (tokenIdx == cur.token && cur.qty > 0) return;
    cur.token = tokenIdx;
    cur.qty = 1;
    cur.tapped = 0;
    cur.counters = 0;
    tapAnim = 0;
    sacrificing = false;
    deathAnim = 0;
    spawnAnim = SPAWN_FRAMES;
}

static void start_anim(bool untap, int count)
{
    tapAnim = TAP_FRAMES;
    untapping = untap;
    animCount = count;
}

// Up on the D-pad: one more untapped copy.
static void add_copy(void)
{
    cur.qty++;
    spawnAnim = SPAWN_FRAMES;
}

// Down on the D-pad: take one copy out of the untapped pile.
static void remove_untapped(void)
{
    if (cur.qty - cur.tapped <= 0) { show_toast("No untapped copies"); return; }
    cur.qty--;
    if (cur.qty == 0) show_toast("No %s left", db.items[cur.token].name);
}

// Taps one copy. A token that sacrifices itself (Treasure, Clue...) is used
// up instead: it slides to the top screen like any tap, then dies.
static void tap_one(void)
{
    if (cur.tapped >= cur.qty) { show_toast("All tapped"); return; }
    if (db.items[cur.token].sacOnUse) {
        cur.qty--;
        start_anim(false, 1);
        sacrificing = true;
        deathAnim = 0;
    } else {
        cur.tapped++;
        start_anim(false, 1);
    }
}

// Advances the animations by one frame.
static void tick_anim(void)
{
    if (spawnAnim > 0) spawnAnim--;
    if (tapAnim > 0) {
        if (--tapAnim == 0 && sacrificing) deathAnim = DEATH_FRAMES;
    } else if (deathAnim > 0) {
        if (--deathAnim == 0) {
            sacrificing = false;
            if (cur.qty == 0) show_toast("Last %s used up", db.items[cur.token].name);
        }
    }
}

// Untaps exactly one copy; it slides back from the top screen.
static void untap_one(void)
{
    if (cur.tapped > 0) { cur.tapped--; start_anim(true, 1); }
    else show_toast("Nothing tapped");
}

// Untaps every copy; they slide back together.
static void untap_all(void)
{
    if (cur.tapped > 0) {
        start_anim(true, cur.tapped);
        cur.tapped = 0;
    } else {
        show_toast("Nothing tapped");
    }
}

static int shown_token(void)
{
    if (menuOpen) return resultCount ? results[listSel] : -1;
    return in_play() ? cur.token : -1;
}

// ---------------------------------------------------------------------------
// Image loading (called right after C3D_FrameBegin so the GPU is idle)
// ---------------------------------------------------------------------------
static void update_image(void)
{
    int want = shown_token();
    // a download just finished for the token on screen: load it now
    for (int done; (done = dl_take_finished()) >= 0; )
        if (done == want && !haveImg) sheetToken = -1;
    if (want != wantToken) { wantToken = want; stableFrames = 0; }
    else stableFrames++;

    // Wait a few frames so fast scrolling doesn't hammer the SD card.
    if (want == sheetToken || stableFrames < 6) return;

    haveImg = false;
    sheetToken = want;
    if (want < 0) return;

    const Token *t = &db.items[want];
    if (!texReady) {
        if (!C3D_TexInit(&cardTex, TEX_PX_W, TEX_PX_H, GPU_RGB565)) return;
        C3D_TexSetFilter(&cardTex, GPU_LINEAR, GPU_LINEAR);
        texReady = true;
    }

    // Saved art: img/<key>.tex. Not there yet? Ask the downloader for it; the
    // frame shows until it arrives (or for good, without internet).
    char path[160];
    dl_image_path(t, path, sizeof(path));
    FILE *f = fopen(path, "rb");
    if (!f) { dl_want(want); return; }
    u8 hdr[TEX_HEADER];
    memset(cardTex.data, 0, cardTex.size);
    bool ok = fread(hdr, 1, TEX_HEADER, f) == TEX_HEADER &&
              fread(cardTex.data, 1, TEX_DATA_SIZE, f) == TEX_DATA_SIZE;
    fclose(f);
    int w = hdr[0] | (hdr[1] << 8), h = hdr[2] | (hdr[3] << 8);
    if (!ok || w < 1 || w > CARD_PX_W || h < 1 || h > CARD_PX_H) { remove(path); dl_want(want); return; }
    C3D_TexFlush(&cardTex);

    // The card sits in the top-left corner of the texture.
    cardSub.width = w;
    cardSub.height = h;
    cardSub.left = 0.0f;
    cardSub.top = 1.0f;
    cardSub.right = (float)w / TEX_PX_W;
    cardSub.bottom = 1.0f - (float)h / TEX_PX_H;
    cardImg.tex = &cardTex;
    cardImg.subtex = &cardSub;
    haveImg = true;
}

// ---------------------------------------------------------------------------
// Drawing: card
// ---------------------------------------------------------------------------

// Opacity applied to the card being drawn (used by the death animation).
static float cardAlpha = 1.0f;

static u32 fade(u32 c)
{
    u32 a = (u32)(((c >> 24) & 0xFF) * cardAlpha);
    return (c & 0x00FFFFFF) | (a << 24);
}

// Generated card frame, used when there is no image (or while it loads).
// Drawn at FRAME_W x FRAME_H with its top-left at (x, y).
static void draw_card_frame(const Token *t, float x, float y)
{
    const float w = FRAME_W, h = FRAME_H;
    C2D_DrawRectSolid(x, y, 0.5f, w, h, fade(CLR_BLACK));
    C2D_DrawRectSolid(x + 6, y + 6, 0.5f, w - 12, h - 12, fade(token_color(t->colors)));

    C2D_DrawRectSolid(x + 10, y + 10, 0.5f, w - 20, 20, fade(CLR_PARCH));
    draw_text(x + 14, y + 12, 0.48f, fade(CLR_INK), t->name);

    C2D_DrawRectSolid(x + 12, y + 34, 0.5f, w - 24, 92, fade(C2D_Color32(0, 0, 0, 0x40)));
    char initial[2] = { t->name[0], 0 };
    draw_text_center(x + w / 2, y + 48, 1.7f, fade(C2D_Color32(0xFF, 0xFF, 0xFF, 0x90)), initial);

    C2D_DrawRectSolid(x + 10, y + 130, 0.5f, w - 20, 18, fade(CLR_PARCH));
    draw_text(x + 14, y + 132, 0.36f, fade(CLR_INK), t->type);

    C2D_DrawRectSolid(x + 12, y + 152, 0.5f, w - 24, 72, fade(CLR_PARCH));
    if (t->text[0])
        draw_text_wrap(x + 16, y + 155, 0.36f, fade(CLR_INK), w - 32, t->text);

    if (t->pt[0]) {
        C2D_DrawRectSolid(x + w - 52, y + h - 30, 0.5f, 42, 20, fade(CLR_PARCH));
        C2D_DrawRectSolid(x + w - 52, y + h - 30, 0.5f, 42, 1, fade(CLR_INK));
        draw_text_center(x + w - 31, y + h - 28, 0.48f, fade(CLR_INK), t->pt);
    }
}

// Draws a card centered on (cx, cy) in portrait coordinates, at `scale` of
// the full bottom-screen size, turned clockwise by `angle` degrees.
// alpha: opacity (0..1). flash: how far it's washed toward white (0..1).
static void draw_card_fx(int tokenIdx, float cx, float cy, float scale, float angle,
                         float alpha, float flash)
{
    const Token *t = &db.items[tokenIdx];
    portrait_begin(drawingTop);
    C2D_ViewTranslate(cx, cy);
    if (angle != 0.0f) C2D_ViewRotate(DEG(angle));
    C2D_ViewScale(scale, scale);

    if (haveImg && sheetToken == tokenIdx) {
        C2D_ImageTint tint;
        C2D_PlainImageTint(&tint, C2D_Color32f(1.0f, 1.0f, 1.0f, alpha), flash);
        bool plain = alpha >= 1.0f && flash <= 0.0f;
        C2D_DrawImageAt(cardImg, -CARD_W / 2, -CARD_H / 2, 0.5f, plain ? NULL : &tint,
                        CARD_W / cardSub.width, CARD_H / cardSub.height);
    } else {
        C2D_ViewScale(CARD_W / FRAME_W, CARD_H / FRAME_H);
        cardAlpha = alpha;
        draw_card_frame(t, -FRAME_W / 2, -FRAME_H / 2);
        if (flash > 0.0f)
            C2D_DrawRectSolid(-FRAME_W / 2, -FRAME_H / 2, 0.5f, FRAME_W, FRAME_H,
                              C2D_Color32f(1.0f, 1.0f, 1.0f, flash * alpha));
        cardAlpha = 1.0f;
    }
    portrait_begin(drawingTop);
}

static void draw_card(int tokenIdx, float cx, float cy, float scale, float angle)
{
    draw_card_fx(tokenIdx, cx, cy, scale, angle, 1.0f, 0.0f);
}

// The sacrifice "death": a white flash and a shudder, then the card shrinks,
// tips further over and fades out while flecks of it drift away.
static void draw_dying_card(int tokenIdx, float cx, float cy)
{
    float t = 1.0f - (float)deathAnim / DEATH_FRAMES;   // 0 -> 1
    float flash = t < 0.15f ? 1.0f - t / 0.15f : 0.0f;
    float shake = t < 0.4f ? (1.0f - t / 0.4f) * 4.0f : 0.0f;
    float k = t < 0.25f ? 0.0f : (t - 0.25f) / 0.75f;   // shrink phase 0 -> 1
    float e = k * k;                                     // accelerates
    float jx = shake * sinf(deathAnim * 2.7f);
    float jy = shake * cosf(deathAnim * 3.3f);

    draw_card_fx(tokenIdx, cx + jx, cy + jy + 18.0f * e, TAP_SCALE * (1.0f - 0.88f * e),
                 TAP_ANGLE - 14.0f * e, 1.0f - e, flash * 0.85f);

    // flecks: parchment and soot, flying out from the card
    if (t > 0.2f) {
        float pt = (t - 0.2f) / 0.8f;
        for (int i = 0; i < 22; i++) {
            float ang = i * 2.39996f;                      // golden-angle spread
            float dist = (50.0f + (float)((i * 53) % 90)) * pt;
            float x = cx + cosf(ang) * dist;
            float y = cy + sinf(ang) * dist * 0.8f - 25.0f * pt;  // drift upward
            float sz = 2.0f + (i % 3);
            u8 a = (u8)(255 * (1.0f - pt));
            u32 col = (i % 3 == 0) ? C2D_Color32(0x2A, 0x24, 0x20, a)
                                   : C2D_Color32(0xE8, 0xDF, 0xC8, a);
            C2D_DrawRectSolid(x, y, 0.5f, sz, sz, col);
        }
    }
}

static float ease_out(float p) { return 1.0f - (1.0f - p) * (1.0f - p) * (1.0f - p); }

// Animation progress: q = 0 at the edge next to the other screen, 1 at rest
// on the top screen. Tapping runs 0 -> 1, untapping 1 -> 0.
static float anim_q(void)
{
    float p = ease_out(1.0f - (float)tapAnim / TAP_FRAMES);
    return untapping ? 1.0f - p : p;
}

// The summon, the death played backwards: flecks gather in from around the
// card, then it grows in from small and washed-out white, overshoots a touch
// and settles with a small jolt.
static void draw_spawning_card(int tokenIdx, float cx, float cy)
{
    float t = 1.0f - (float)spawnAnim / SPAWN_FRAMES;   // 0 -> 1

    // flecks converge on the card's center and vanish as they arrive
    if (t < 0.6f) {
        float pt = t / 0.6f;                             // 0 -> 1
        float r = 1.0f - pt;                             // distance left
        for (int i = 0; i < 22; i++) {
            float ang = i * 2.39996f;
            float dist = (60.0f + (float)((i * 53) % 90)) * r;
            float x = cx + cosf(ang) * dist;
            float y = cy + sinf(ang) * dist * 0.8f + 20.0f * r;
            float sz = 2.0f + (i % 3);
            float a = pt < 0.2f ? pt / 0.2f : r * 1.25f; // fade in, then out
            if (a > 1.0f) a = 1.0f;
            u32 col = (i % 3 == 0) ? C2D_Color32(0x2A, 0x24, 0x20, (u8)(255 * a))
                                   : C2D_Color32(0xE8, 0xDF, 0xC8, (u8)(255 * a));
            C2D_DrawRectSolid(x, y, 0.5f, sz, sz, col);
        }
    }

    // the card itself
    float k = t < 0.2f ? 0.0f : (t - 0.2f) / 0.8f;      // 0 -> 1
    if (k <= 0.0f) return;
    // ease-out with a slight overshoot ("back" curve)
    const float c1 = 1.4f, c3 = c1 + 1.0f;
    float b = 1.0f + c3 * powf(k - 1.0f, 3) + c1 * powf(k - 1.0f, 2);
    float scale = 0.12f + 0.88f * b;
    float alpha = k * 2.0f > 1.0f ? 1.0f : k * 2.0f;
    float flash = 1.0f - k;                              // color fills in
    float jolt = k > 0.8f ? (1.0f - k) / 0.2f * 2.5f : 0.0f;
    float jx = jolt * sinf(spawnAnim * 3.1f);
    draw_card_fx(tokenIdx, cx + jx, cy - 10.0f * (1.0f - k), scale,
                 8.0f * (1.0f - k), alpha, flash * 0.9f);
}

// ---------------------------------------------------------------------------
// Drawing: top screen (240x400 portrait)
// ---------------------------------------------------------------------------
static void draw_top_preview(void)
{
    // Menu open: show the token being browsed, upright and large.
    int ti = shown_token();
    if (ti < 0) {
        draw_text_center(TOP_W / 2, 180, 0.6f, CLR_DIM, "No tokens match");
        return;
    }
    const Token *t = &db.items[ti];
    draw_card(ti, TOP_W / 2, 150, 0.88f, 0);
    float y = 296;
    draw_text_wrap(8, y, 0.4f, CLR_DIM, TOP_W - 16, t->type);
    y += strlen(t->type) > 34 ? 30 : 18;
    if (t->text[0]) draw_text_wrap(8, y, 0.38f, CLR_TEXT, TOP_W - 16, t->text);
}

static void draw_top_play(void)
{
    if (!in_play()) {
        draw_text_center(TOP_W / 2, 170, 0.6f, CLR_DIM, "No token chosen");
        draw_text_center(TOP_W / 2, 196, 0.45f, CLR_DIM, "Press B to pick one");
        return;
    }
    const Token *t = &db.items[cur.token];
    char pt[16], ctr[32];
    current_pt(pt, sizeof(pt));
    counter_text(ctr, sizeof(ctr));

    bool animating = tapAnim > 0;
    if (cur.tapped > 0 || (animating && untapping) || sacrificing) {
        // Tapped zone: the card, same size as on the bottom screen, turned.
        // It's allowed to run off the edges a little.
        const float cx = TOP_W / 2, cy = TOP_H / 2;
        // copies that stay put (the moving one is drawn separately)
        int resting = cur.tapped - ((animating && !untapping && !sacrificing) ? 1 : 0);
        if (resting > 0) draw_card(cur.token, cx, cy, TAP_SCALE, TAP_ANGLE);
        if (animating) {
            float q = anim_q();
            float off = -top_side() * 250.0f * (1.0f - q);
            draw_card(cur.token, cx + off, cy, TAP_SCALE, TAP_ANGLE * q);
        }
        if (deathAnim > 0) draw_dying_card(cur.token, cx, cy);
        // grey bars over the card, like the one on the bottom screen
        C2D_DrawRectSolid(0, 0, 0.5f, TOP_W, STRIP_H, CLR_PANEL);
        draw_text(8, 4, 0.5f, CLR_TEXT, t->name);
        if (pt[0]) draw_text_right(TOP_W - 8, 4, 0.5f, cur.counters ? CLR_ACCENT : CLR_TEXT, pt);
        C2D_DrawRectSolid(0, TOP_H - STRIP_H, 0.5f, TOP_W, STRIP_H, CLR_PANEL);
        if (sacrificing) draw_text(8, TOP_H - 23, 0.55f, CLR_ACCENT, "Sacrificed");
        else draw_textf(8, TOP_H - 23, 0.55f, CLR_ACCENT, "Tapped x%d", cur.tapped);
        if (ctr[0]) draw_text_right(TOP_W - 8, TOP_H - 21, 0.42f, CLR_ACCENT, ctr);
        return;
    }

    // Nothing tapped: show the token's details.
    float y = 10;
    draw_text_wrap(8, y, 0.75f, CLR_TEXT, TOP_W - 16, t->name);
    y += strlen(t->name) > 16 ? 52 : 28;
    draw_text_wrap(8, y, 0.42f, CLR_DIM, TOP_W - 16, t->type);
    y += strlen(t->type) > 34 ? 32 : 20;
    if (pt[0]) {
        draw_text(8, y, 1.1f, cur.counters ? CLR_ACCENT : CLR_TEXT, pt);
        y += 38;
    }
    if (ctr[0]) { draw_textf(8, y, 0.45f, CLR_ACCENT, "%s  (base %s)", ctr, t->pt); y += 20; }
    if (t->text[0]) {
        C2D_DrawRectSolid(8, y + 2, 0.5f, TOP_W - 16, 1, CLR_BTN_EDGE);
        draw_text_wrap(8, y + 8, 0.45f, CLR_TEXT, TOP_W - 16, t->text);
    }
    draw_textf(8, 318, 0.55f, CLR_TEXT, "Untapped x%d", cur.qty);
    draw_text(8, 342, 0.4f, CLR_DIM, t->sacOnUse ? "Left or touch the card: use (sacrifice)"
                                                 : "Left or touch the card: tap");
    draw_text(8, 358, 0.4f, CLR_DIM, "Up / Down: add / remove a copy");
}

static void draw_top(void)
{
    portrait_begin(true);
    if (menuOpen) draw_top_preview();
    else draw_top_play();
    C2D_ViewReset();
}

// ---------------------------------------------------------------------------
// Drawing: bottom screen (240x320 portrait)
// ---------------------------------------------------------------------------
typedef struct { float x, y, w, h; const char *label; u32 key; } Button;

static const Button deckButton  = {   0, 0, 176, 26, "", KEY_R };
static const Button closeButton = { 176, 0, 64, 26, "B  Close", KEY_B };
static const Button menuButtons[] = {
    {   4, 280, 56, 36, "Y  Search", KEY_Y },
    {  62, 280, 56, 36, "X  Color",  KEY_X },
    { 120, 280, 56, 36, "R  Deck",   KEY_R },
    { 178, 280, 58, 36, "A  Choose", KEY_A },
};
#define COUNT(a) (int)(sizeof(a) / sizeof((a)[0]))

#define LIST_Y      56
#define LIST_ROW    24
#define LIST_ROWS   8
#define DLBAR_Y     252     // "Download art" bar above the buttons
#define DLBAR_H     24

static void draw_button(const Button *b)
{
    C2D_DrawRectSolid(b->x, b->y, 0.5f, b->w, b->h, CLR_BTN_EDGE);
    C2D_DrawRectSolid(b->x + 1, b->y + 1, 0.5f, b->w - 2, b->h - 2, CLR_BTN);
    draw_text_center(b->x + b->w / 2, b->y + (b->h - 13) / 2, 0.38f, CLR_DIM, b->label);
}

static void draw_color_pip(float x, float y, const char *colors)
{
    C2D_DrawRectSolid(x, y, 0.5f, 10, 10, CLR_BLACK);
    C2D_DrawRectSolid(x + 1, y + 1, 0.5f, 8, 8, token_color(colors));
}

// "Download art" bar: fetches the art for every token in the list (a deck,
// a search, or everything) so it's ready without internet later.
static int dlConfirmUntil;   // frame counter deadline for "tap again" on big lists
static int frameNo;

static void draw_download_bar(void)
{
    int done, total;
    dl_progress(&done, &total);
    C2D_DrawRectSolid(4, DLBAR_Y, 0.5f, BOT_W - 8, DLBAR_H, CLR_PANEL);
    if (total > 0) {
        float f = (float)done / total;
        C2D_DrawRectSolid(4, DLBAR_Y, 0.5f, (BOT_W - 8) * f, DLBAR_H, CLR_ROW_SEL);
        draw_textf(10, DLBAR_Y + 5, 0.4f, CLR_TEXT, "Downloading art %d/%d   (tap to stop)", done, total);
    } else if (dlConfirmUntil > frameNo) {
        draw_textf(10, DLBAR_Y + 5, 0.4f, CLR_ACCENT, "Tap again to download all %d", resultCount);
    } else {
        draw_textf(10, DLBAR_Y + 5, 0.4f, CLR_DIM, "ZR  Download art for these %d tokens", resultCount);
    }
}

static void start_or_stop_downloads(void)
{
    int done, total;
    dl_progress(&done, &total);
    if (total > 0) { dl_cancel_queue(); show_toast("Download stopped"); return; }
    if (!resultCount) return;
    if (resultCount > 150 && dlConfirmUntil <= frameNo) {
        dlConfirmUntil = frameNo + 180;   // 3 seconds to confirm a big list
        return;
    }
    dlConfirmUntil = 0;
    dl_queue(results, resultCount);
    show_toast("Downloading art for %d tokens", resultCount);
}

static void draw_menu(void)
{
    // header: the deck filter (tap or R to change it)
    C2D_DrawRectSolid(0, 0, 0.5f, BOT_W, 26, CLR_PANEL);
    if (deckFilter < 0) draw_textf(8, 6, 0.42f, CLR_TEXT, "All tokens (%d)", resultCount);
    else draw_textf(8, 6, 0.42f, CLR_ACCENT, "Deck: %s (%d)", decks[deckFilter].name, resultCount);
    C2D_DrawRectSolid(closeButton.x, 0, 0.5f, closeButton.w, 26, CLR_BTN);
    draw_text_center(closeButton.x + closeButton.w / 2, 6, 0.42f, CLR_DIM, closeButton.label);

    // search + color filter
    C2D_DrawRectSolid(4, 30, 0.5f, 164, 22, CLR_PANEL);
    if (query[0]) draw_textf(8, 33, 0.42f, CLR_TEXT, "Search: %s", query);
    else draw_text(8, 33, 0.42f, CLR_DIM, "Tap to search...");
    C2D_DrawRectSolid(172, 30, 0.5f, 64, 22, CLR_PANEL);
    draw_text_center(204, 33, 0.42f, colorFilter ? CLR_ACCENT : CLR_DIM,
                     color_filter_name(colorFilter));

    for (int r = 0; r < LIST_ROWS; r++) {
        int i = listScroll + r;
        if (i >= resultCount) break;
        int ti = results[i];
        const Token *t = &db.items[ti];
        float y = LIST_Y + r * LIST_ROW;
        u32 bg = (i == listSel) ? CLR_ROW_SEL : (r & 1) ? CLR_ROW_ALT : CLR_BG;
        C2D_DrawRectSolid(0, y, 0.5f, BOT_W - 6, LIST_ROW, bg);
        draw_color_pip(6, y + 7, t->colors);
        // the token in play is marked in the accent color
        draw_text(22, y + 4, 0.47f, (ti == cur.token && in_play()) ? CLR_ACCENT : CLR_TEXT, t->name);
        if (t->pt[0]) draw_text_right(BOT_W - 12, y + 4, 0.47f, CLR_DIM, t->pt);
    }
    if (resultCount > LIST_ROWS) {
        float trackH = LIST_ROWS * LIST_ROW;
        float h = trackH * LIST_ROWS / resultCount;
        if (h < 8) h = 8;
        float y = LIST_Y + (trackH - h) * listScroll / (resultCount - LIST_ROWS);
        C2D_DrawRectSolid(BOT_W - 4, y, 0.5f, 3, h, CLR_DIM);
    }
    draw_download_bar();
    for (int i = 0; i < COUNT(menuButtons); i++) draw_button(&menuButtons[i]);
}

static void draw_play(void)
{
    if (!in_play()) {
        draw_text_center(BOT_W / 2, 130, 0.6f, CLR_DIM, "No token chosen");
        draw_text_center(BOT_W / 2, 158, 0.45f, CLR_DIM, "Press B to pick one");
        return;
    }
    int untapped = cur.qty - cur.tapped;
    bool animating = tapAnim > 0;

    // copies that stay put (the moving one is drawn separately)
    bool spawning = spawnAnim > 0 && untapped > 0;
    int resting = untapped - ((animating && untapping) ? animCount : 0) - (spawning ? 1 : 0);
    if (resting > 0) {
        draw_card(cur.token, BOT_W / 2, BOT_H / 2, 1.0f, 0);
    } else {
        // empty slot where the card was
        const float w = CARD_W, h = BOT_H;
        C2D_DrawRectSolid((BOT_W - w) / 2, 0, 0.5f, w, h, CLR_BTN_EDGE);
        C2D_DrawRectSolid((BOT_W - w) / 2 + 2, 2, 0.5f, w - 4, h - 4, CLR_BG);
        if (spawning) {
            // the new copy is about to appear here: no message
        } else if (cur.qty == 0) {
            draw_text_center(BOT_W / 2, 120, 0.7f, CLR_DIM, "None left");
            draw_text_center(BOT_W / 2, 152, 0.42f, CLR_DIM, "Up: add a copy   B: menu");
        } else {
            draw_text_center(BOT_W / 2, 120, 0.7f, CLR_DIM, "All tapped");
            draw_text_center(BOT_W / 2, 152, 0.42f, CLR_DIM, "Right: untap one   X: untap all");
        }
    }
    if (spawning) draw_spawning_card(cur.token, BOT_W / 2, BOT_H / 2);
    if (animating) {
        // Tapping: the copy slides off toward the top screen.
        // Untapping: it slides in from the top screen's side to the middle.
        draw_card(cur.token, BOT_W / 2 + top_side() * 260.0f * anim_q(), BOT_H / 2, 1.0f, 0);
    }

    // grey info bar, drawn over the bottom of the card
    char pt[16], ctr[32];
    current_pt(pt, sizeof(pt));
    counter_text(ctr, sizeof(ctr));
    C2D_DrawRectSolid(0, BOT_H - STRIP_H, 0.5f, BOT_W, STRIP_H, CLR_PANEL);
    draw_textf(8, BOT_H - 23, 0.55f, CLR_ACCENT, "x%d", untapped);
    if (ctr[0]) draw_textf(48, BOT_H - 21, 0.45f, CLR_ACCENT, "%s  %s", pt, ctr);
    if (!haveImg && dl_busy_with(cur.token) && !ctr[0])
        draw_text(48, BOT_H - 21, 0.42f, CLR_DIM, "Loading art...");
    draw_text_right(BOT_W - 8, BOT_H - 21, 0.42f, CLR_DIM, "B: menu");
}

static void draw_bottom(void)
{
    portrait_begin(false);
    if (menuOpen) draw_menu();
    else draw_play();

    if (toastTimer > 0) {
        float w = text_width(toast, 0.5f) + 20;
        if (w > BOT_W - 8) w = BOT_W - 8;
        float y = menuOpen ? 170 : 14;
        C2D_DrawRectSolid((BOT_W - w) / 2, y, 0.5f, w, 26, CLR_ACCENT);
        draw_text_center(BOT_W / 2, y + 4, 0.5f, CLR_INK, toast);
    }
    C2D_ViewReset();
}

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------
static void open_search(void)
{
    SwkbdState kb;
    char buf[64];
    swkbdInit(&kb, SWKBD_TYPE_WESTERN, 2, sizeof(query) - 1);
    swkbdSetHintText(&kb, "Name, type or ability (e.g. goblin, flying)");
    swkbdSetInitialText(&kb, query);
    if (swkbdInputText(&kb, buf, sizeof(buf)) == SWKBD_BUTTON_RIGHT) {
        snprintf(query, sizeof(query), "%s", buf);
        refilter();
    }
}

static bool hit(const Button *b, int x, int y)
{
    return x >= b->x && x < b->x + b->w && y >= b->y && y < b->y + b->h;
}

// Opens the menu with the token in play highlighted, if it's in the list.
static void open_menu(void)
{
    menuOpen = true;
    for (int i = 0; i < resultCount; i++) {
        if (results[i] == cur.token) {
            listSel = i;
            if (listSel < listScroll) listScroll = listSel;
            if (listSel >= listScroll + LIST_ROWS) listScroll = listSel - LIST_ROWS + 1;
            break;
        }
    }
}

// Touch on the bottom screen. Returns the key a touched control stands for.
static u32 handle_touch(int x, int y)
{
    if (!menuOpen) return (in_play() && y < BOT_H - STRIP_H) ? BTN_TAP : KEY_B;

    if (hit(&closeButton, x, y)) return KEY_B;
    if (hit(&deckButton, x, y)) return KEY_R;
    if (y >= 30 && y < 52) return (x < 170) ? KEY_Y : KEY_X;
    if (y >= DLBAR_Y && y < DLBAR_Y + DLBAR_H) return BTN_DL;
    if (y >= LIST_Y && y < LIST_Y + LIST_ROWS * LIST_ROW) {
        int i = listScroll + (y - LIST_Y) / LIST_ROW;
        if (i < resultCount) {
            if (i == listSel) return KEY_A; // tap the selected row again to choose it
            listSel = i;
        }
        return 0;
    }
    for (int i = 0; i < COUNT(menuButtons); i++)
        if (hit(&menuButtons[i], x, y)) return menuButtons[i].key;
    return 0;
}

static void move_sel(int delta)
{
    if (!resultCount) return;
    listSel += delta;
    if (listSel < 0) listSel = 0;
    if (listSel >= resultCount) listSel = resultCount - 1;
    if (listSel < listScroll) listScroll = listSel;
    if (listSel >= listScroll + LIST_ROWS) listScroll = listSel - LIST_ROWS + 1;
}

static void flip_screens(void)
{
    rightHand = !rightHand;
    show_toast(rightHand ? "Touch screen on the right" : "Touch screen on the left");
}

// Play view: the card fills the bottom screen.
static void handle_play_input(u32 down, u32 rep)
{
    if (down & KEY_B) { open_menu(); return; }
    if (down & KEY_SELECT) flip_screens();
    if (!in_play()) return;

    // D-pad, as seen with the console held sideways:
    //   left = tap one, right = untap one,
    //   up = add a copy (untapped), down = remove an untapped copy.
    if (down & (KEY_DLEFT | KEY_A | BTN_TAP)) tap_one();
    if (down & (KEY_DRIGHT | KEY_Y)) untap_one();
    if (rep & KEY_DUP) add_copy();
    else if (rep & KEY_DDOWN) remove_untapped();
    if (down & KEY_X) untap_all();

    // counters: ZR / ZL on the New 3DS
    if (rep & KEY_ZR) cur.counters++;
    if (rep & KEY_ZL) cur.counters--;
}

static void handle_menu_input(u32 down, u32 rep)
{
    if (down & KEY_B) { menuOpen = false; return; }
    if (down & (KEY_ZR | BTN_DL)) start_or_stop_downloads();
    if (down & KEY_SELECT) flip_screens();

    if (rep & KEY_DUP)    move_sel(-1);
    if (rep & KEY_DDOWN)  move_sel(1);
    if (rep & KEY_DLEFT)  move_sel(-LIST_ROWS);
    if (rep & KEY_DRIGHT) move_sel(LIST_ROWS);
    if (down & KEY_R) {
        // cycle: all tokens -> each deck -> all tokens
        if (!deckCount) {
            show_toast("No decks yet (see decks/HOW_TO.md)");
        } else {
            deckFilter = (deckFilter + 2) % (deckCount + 1) - 1;
            refilter();
            show_toast("%s", deckFilter < 0 ? "All tokens" : decks[deckFilter].name);
        }
    }

    if ((down & KEY_A) && resultCount) {
        choose_token(results[listSel]);
        menuOpen = false;
    }
    if (down & KEY_Y) open_search();
    if (down & KEY_X) { colorFilter = (colorFilter + 1) % CF_COUNT; refilter(); }
    if ((down & KEY_L) && (query[0] || colorFilter)) {
        query[0] = '\0';
        colorFilter = CF_ALL;
        refilter();
    }
}

// ---------------------------------------------------------------------------
// Error screen (no database found)
// ---------------------------------------------------------------------------
static void error_loop(C3D_RenderTarget *top, C3D_RenderTarget *bot)
{
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        C2D_TextBufClear(textBuf);
        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
        C2D_TargetClear(top, CLR_BG);
        C2D_SceneBegin(top);
        portrait_begin(true);
        draw_text_center(TOP_W / 2, 120, 0.6f, CLR_ACCENT, "Token list missing");
        draw_text_wrap(16, 160, 0.45f, CLR_TEXT, TOP_W - 32,
            "This build has no token list inside it. Install the CIA from the "
            "GitHub release (its build adds the list), or put tokens.tsv in "
            DATA_DIR);
        C2D_ViewReset();
        C2D_TargetClear(bot, CLR_BG);
        C2D_SceneBegin(bot);
        portrait_begin(false);
        draw_text_center(BOT_W / 2, 150, 0.5f, CLR_DIM, "Press START to exit");
        C2D_ViewReset();
        C3D_FrameEnd(0);
    }
}

// ---------------------------------------------------------------------------
int main(void)
{
    osSetSpeedupEnable(true); // New 3DS: 804 MHz + L2 cache (no effect on older models)
    romfsInit();
    // sockets for downloading art (1 MB buffer, as libctru requires)
    u32 *socBuf = memalign(0x1000, 0x100000);
    bool socOk = socBuf && R_SUCCEEDED(socInit(socBuf, 0x100000));
    gfxInitDefault();
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();
    hidSetRepeatParameters(18, 5);

    C3D_RenderTarget *top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    C3D_RenderTarget *bot = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    textBuf = C2D_TextBufNew(8192);

    // the token list is built into the app (romfs); an SD card copy is only a
    // fallback, for local builds without one
    bool fromRomfs = tokendb_load(&db, "romfs:/tokens.tsv");
    bool loaded = fromRomfs || tokendb_load(&db, DATA_DIR "tokens.tsv");
    if (!loaded) {
        error_loop(top, bot);
    } else {
        results = malloc(db.count * sizeof(int));
        deckCount = decks_load(&decks, fromRomfs ? "romfs:/decks.tsv" : DATA_DIR "decks.tsv", &db);
        if (socOk) dl_init(&db);
        refilter();
        menuOpen = true; // start by picking a token
        int startHeld = 0;

        while (aptMainLoop()) {
            hidScanInput();
            u32 down = remap_dpad(hidKeysDown());
            u32 rep = remap_dpad(hidKeysDownRepeat());

            // START opens the menu (or closes it). Hold it to quit the app.
            if (hidKeysHeld() & KEY_START) {
                if (++startHeld == 30) show_toast("Keep holding START to quit");
                if (startHeld >= 90) break;
            } else {
                startHeld = 0;
            }
            if (down & KEY_START) {
                if (menuOpen) menuOpen = false;
                else open_menu();
            }

            if (down & KEY_TOUCH) {
                touchPosition tp;
                int x, y;
                hidTouchRead(&tp);
                touch_to_portrait(tp, &x, &y);
                u32 k = handle_touch(x, y);
                down |= k;
                rep |= k;
            }
            if (menuOpen) handle_menu_input(down, rep);
            else handle_play_input(down, rep);
            if (toastTimer > 0) toastTimer--;
            tick_anim();
            frameNo++;

            C2D_TextBufClear(textBuf);
            C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
            update_image();

            C2D_TargetClear(top, CLR_BG);
            C2D_SceneBegin(top);
            draw_top();

            C2D_TargetClear(bot, CLR_BG);
            C2D_SceneBegin(bot);
            draw_bottom();
            C3D_FrameEnd(0);
        }
        dl_exit();
        free(results);
    }

    if (texReady) C3D_TexDelete(&cardTex);
    decks_free(decks, deckCount);
    tokendb_free(&db);
    C2D_TextBufDelete(textBuf);
    C2D_Fini();
    C3D_Fini();
    gfxExit();
    if (socOk) socExit();
    free(socBuf);
    romfsExit();
    return 0;
}
