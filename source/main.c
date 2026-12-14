// MTG Tokens for 3DS - a token viewer and tracker.
//
// The console is held sideways, like a book, touch screen on the right. One
// token type is in play at a time. The bottom (touch) screen shows its card
// (above the grey bar), stacked into a pile when there are several copies; the
// top screen holds the tapped pile, turned to the left (TAP_ANGLE).
//
// Copies come and go with animations inspired by Inscryption: a new copy is
// summoned in, a removed one darkens to black, shudders, shrinks and fades while
// ash scatters. SELECT turns on dice mode: +1/+1 counters become 3D d6s on the
// card, and a d20 on each screen counts the copies in that pile.
//
// Everything is drawn in "portrait" coordinates (bottom 240x320, top 240x400)
// and turned 90 degrees onto the real screens by the view transform in
// portrait_begin().

#include <3ds.h>
#include <citro2d.h>

#include <ctype.h>
#include <malloc.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tokens.h"
#include "download.h"
#include "dice.h"
#include "hw.h"
#include "sound.h"

#define DATA_DIR    "sdmc:/3ds/mtgtokens/"
#define ART_FILE    DATA_DIR "art.tsv"
#define DECK_EDITS  DATA_DIR "deck_edits.tsv"
#define BOT_W       240     // portrait size of the bottom screen
#define BOT_H       320
#define TOP_W       240     // portrait size of the top screen
#define TOP_H       400
#define CARD_W      230.0f  // card size at scale 1
#define CARD_H      320.0f
#define FRAME_W     172.0f  // size the fallback frame is designed at (63 x 88 mm)
#define FRAME_H     240.0f
#define STRIP_H     26      // grey info bars
#define FIT         (294.0f / 320.0f)   // the card fits above the grey bar
#define CARD_CY     147.0f  // its center on the bottom screen
#define TAP_ANGLE   -45.0f  // degrees; negative turns the card to the left
#define TAP_SCALE   FIT     // tapped card size on the top screen (same as bottom)
#define TAP_CX      120.0f
#define TAP_CY      200.0f
#define TAP_FRAMES  16      // length of the tap/untap animation
#define DEATH_FRAMES 54     // length of the death animation
#define SPAWN_FRAMES 40     // length of the summon animation for new copies
#define PILE_SHOW   6       // most under-cards drawn in a pile
#define SWIPE_MIN   40      // pixels a swipe must travel
#define SWIPE_FULL  200
#define PEN_WAIT    27      // frames after the last stroke before a letter is read (0.45 s)
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#define DEG(d) ((d) * (float)M_PI / 180.0f)

// Extra "keys" produced by touch and the circle pad (bits HID never sets in our use).
#define BTN_TAP     (1u << 16)
#define BTN_DL      (1u << 17)   // the "Download art" bar in the menu
#define BTN_CDOWN   (1u << 18)   // circle pad down, as the player sees it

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
#define CLR_GOOD      C2D_Color32(0x7C, 0xE0, 0x8A, 0xFF)
#define CLR_BTN       C2D_Color32(0x34, 0x38, 0x45, 0xFF)
#define CLR_BTN_EDGE  C2D_Color32(0x4A, 0x50, 0x62, 0xFF)
#define CLR_BLACK     C2D_Color32(0x0C, 0x0C, 0x0E, 0xFF)
#define CLR_INK       C2D_Color32(0x1A, 0x1A, 0x1A, 0xFF)
#define CLR_PARCH     C2D_Color32(0xF1, 0xEC, 0xDF, 0xFF)
#define CLR_EDGE_PALE C2D_Color32(0xCF, 0xC6, 0xB4, 0xFF)
#define CLR_PAGE      C2D_Color32(0xF3, 0xED, 0xDD, 0xFF)
#define CLR_RULE      C2D_Color32(0xA9, 0xC1, 0xDE, 0xFF)
#define CLR_MARGIN    C2D_Color32(0xE3, 0x9A, 0x9A, 0xFF)
#define CLR_PEN       C2D_Color32(0x1F, 0x3A, 0x8A, 0xFF)
#define CLR_CTR_BOX   C2D_Color32(0x2F, 0x6B, 0x3A, 0xFF)
#define CLR_CTR_TEXT  C2D_Color32(0xF4, 0xF0, 0xE4, 0xFF)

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
    int counters; // +1/+1 counters, on every copy (creatures only)
} cur = { -1, 0, 0, 0 };

static TokenDB db;
static int *results;
static int resultCount;
static int listSel, listScroll;
static char query[64];
static Deck *decks;                // from decks.tsv (optional)
static int deckCount;
static int deckFilter = -1;        // -1 = all tokens

static bool menuOpen;
static bool diceMode;              // SELECT: d6 counters + d20 pile counts
static int tapAnim;                // frames left in the tap/untap animation
static bool untapping;             // true: the running animation is an untap
static int animCount;              // copies moving in the running animation
static bool sacrificing;           // a sacrificed copy is sliding over / dying
static int deathAnim;              // frames left in the sacrifice death (top screen)
static int removeAnim;             // frames left: an untapped copy dying (bottom screen)
static int tapRemoveAnim;          // frames left: a tapped copy dying (top screen)
static int spawnAnim;              // frames left in the summon animation
static char toast[96];
static int toastTimer;
static int frameNo;

// swipes on the card: sideways = tap/untap, up/down = add/remove
typedef struct { bool active, moved; char axis; int x0, y0, x, y; } Swipe;
typedef struct { bool on; bool tap; float p; } SwipeBack;
static Swipe swipe;
static SwipeBack swipeBack;   // springing back after a short swipe

// art picker
static bool artOpen;
static int artTi = -1, artSel, artScroll;
#define ART_ROWS 8
#define ART_MAX 256
// Is each printing's art on the SD card? Checking the SD card is slow on the
// 3DS, so each printing is checked once (at most 2 checks per frame) and
// remembered: -1 not checked yet, 0 no, 1 yes.
static signed char artSaved[ART_MAX];
static int artChecks;              // checks left this frame

// "add to a deck" screen
static bool deckEditOpen;
static int deckEditSel, deckEditScroll;
#define DECK_ROWS 8

// handwriting search
static bool writeOpen;
static char wText[64];
static HwInk ink;
static bool penDown;
static int penWait;                // frames until the ink is read (0 = nothing pending)
static char lastAlts[4];

static C2D_TextBuf textBuf;
static bool drawingTop;
static bool boldText;              // token screens use heavier text

// Image cache: only the art in focus is kept in memory.
// One 256x512 texture, refilled from img/<key>.tex whenever the art changes.
static C3D_Tex cardTex;
static bool texReady;
static char sheetKey[40];          // key of the art in cardTex ("" = none)
static int sheetToken = -1;
static char wantKey[40];
static int stableFrames;
static Tex3DS_SubTexture cardSub;
static C2D_Image cardImg;
static bool haveImg;

// Art picker preview (Scryfall's small image, never saved).
static C3D_Tex prevTex;
static bool prevTexReady, havePrev;
static int prevTag = -1;
static Tex3DS_SubTexture prevSub;
static C2D_Image prevImg;
static int prevState;              // 0 loading, 1 ready, -1 failed

// A token stays chosen even at 0 copies, so Up can add more.
static bool in_play(void) { return cur.token >= 0; }
static int untapped(void) { return cur.qty - cur.tapped; }

static bool is_creature(const Token *t) { return t->pt[0] && strstr(t->type, "Creature") != NULL; }

// ---------------------------------------------------------------------------
// Portrait transform (touch screen on the right: console turned counter-clockwise)
// ---------------------------------------------------------------------------
static void portrait_begin(bool top)
{
    drawingTop = top;
    C2D_ViewReset();
    C2D_ViewTranslate(top ? 400.0f : 320.0f, 0.0f);
    C2D_ViewRotate(DEG(90));
}

// Touch point (landscape) -> portrait coordinates on the bottom screen.
static void touch_to_portrait(touchPosition tp, int *x, int *y)
{
    *x = tp.py;
    *y = 320 - tp.px;
}

// The D-pad and circle pad turn with the console, so remap them to what the
// player sees. Circle pad down gets its own bit (it removes tapped copies).
static u32 remap_pads(u32 k)
{
    u32 out = k & ~(u32)(KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT);
    if (k & (KEY_DRIGHT | KEY_CPAD_RIGHT)) out |= KEY_DUP;
    if (k & (KEY_DUP | KEY_CPAD_UP))       out |= KEY_DLEFT;
    if (k & (KEY_DDOWN | KEY_CPAD_DOWN))   out |= KEY_DRIGHT;
    if (k & KEY_DLEFT)                     out |= KEY_DDOWN;
    if (k & KEY_CPAD_LEFT)                 out |= BTN_CDOWN;
    return out;
}

// The top screen lies to the left of the bottom screen.
static float top_side(void) { return -1.0f; }

// ---------------------------------------------------------------------------
// Text helpers
// ---------------------------------------------------------------------------
static void draw_text(float x, float y, float s, u32 color, const char *str)
{
    C2D_Text t;
    C2D_TextParse(&t, textBuf, str);
    C2D_TextOptimize(&t);
    C2D_DrawText(&t, C2D_WithColor, x, y, 0.5f, s, s, color);
    // bold: the same text again, a hair to the right
    if (boldText) C2D_DrawText(&t, C2D_WithColor, x + 0.6f, y, 0.5f, s, s, color);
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
    if (boldText) C2D_DrawText(&t, C2D_WithColor | C2D_WordWrap, x + 0.6f, y, 0.5f, s, s, color, w);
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

// For dice.c: a number centered on (cx, cy), always bold.
void ui_dice_number(float cx, float cy, float s, uint32_t color, const char *str)
{
    C2D_Text t;
    float w = 0, h = 0;
    C2D_TextParse(&t, textBuf, str);
    C2D_TextOptimize(&t);
    C2D_TextGetDimensions(&t, s, s, &w, &h);
    C2D_DrawText(&t, C2D_WithColor, cx - w / 2, cy - h / 2, 0.5f, s, s, color);
    C2D_DrawText(&t, C2D_WithColor, cx - w / 2 + 0.7f, cy - h / 2, 0.5f, s, s, color);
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
static bool in_filter(int i, const char *q)
{
    return token_matches(&db.items[i], q) && (deckFilter < 0 || deck_has(&decks[deckFilter], i));
}

static void refilter(void)
{
    resultCount = 0;
    for (int i = 0; i < db.count; i++)
        if (in_filter(i, query)) results[resultCount++] = i;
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
    snprintf(out, n, "+1/+1 x%d", cur.counters);
}

static void start_anim(bool untap, int count)
{
    tapAnim = TAP_FRAMES;
    untapping = untap;
    animCount = count;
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
    deathAnim = removeAnim = tapRemoveAnim = 0;
    spawnAnim = SPAWN_FRAMES;
    sound_play(SFX_ADD);
}

// Up / swipe up: one more untapped copy.
static void add_copy(void)
{
    cur.qty++;
    spawnAnim = SPAWN_FRAMES;
    removeAnim = 0;
    sound_play(SFX_ADD);
}

// Down (most tokens): an untapped copy dies on the bottom screen.
static void remove_untapped(void)
{
    if (untapped() <= 0) { show_toast("No untapped copies"); return; }
    cur.qty--;
    removeAnim = DEATH_FRAMES;
    spawnAnim = 0;
    sound_play(SFX_DEATH);
    if (cur.qty == 0) show_toast("No %s left", db.items[cur.token].name);
}

// Circle pad down: a tapped copy dies on the top screen.
static void remove_tapped(void)
{
    if (cur.tapped <= 0) { show_toast("Nothing tapped"); return; }
    cur.tapped--;
    cur.qty--;
    tapRemoveAnim = DEATH_FRAMES;
    sound_play(SFX_DEATH);
    if (cur.qty == 0) show_toast("No %s left", db.items[cur.token].name);
}

// Left / A / touch / swipe toward the top screen: tap one copy (every token).
static void tap_one(void)
{
    if (cur.tapped >= cur.qty) { show_toast("All tapped"); return; }
    cur.tapped++;
    start_anim(false, 1);
    sound_play(SFX_TAP);
}

// Treasure, Clue, Food...: tap one and use it up (slides over, then dies).
static void sacrifice_one(void)
{
    if (untapped() <= 0) { show_toast("No untapped copies"); return; }
    cur.qty--;
    start_anim(false, 1);
    sacrificing = true;
    deathAnim = 0;
    sound_play(SFX_TAP);
}

// D-pad down / swipe down.
static void down_action(void)
{
    if (db.items[cur.token].sacOnUse) sacrifice_one();
    else remove_untapped();
}

// Untaps exactly one copy; it slides back from the top screen.
static void untap_one(void)
{
    if (cur.tapped > 0) { cur.tapped--; start_anim(true, 1); sound_play(SFX_ADD); }
    else show_toast("Nothing tapped");
}

// Untaps every copy; they slide back together.
static void untap_all(void)
{
    if (cur.tapped > 0) {
        start_anim(true, cur.tapped);
        cur.tapped = 0;
        sound_play(SFX_ADD);
    } else {
        show_toast("Nothing tapped");
    }
}

// R / ZR: +1/+1 counters, creatures only.
static void change_counters(int d)
{
    const Token *t = &db.items[cur.token];
    if (!is_creature(t)) { show_toast("Only creatures get +1/+1 counters"); return; }
    if (d > 0) {
        cur.counters++;
        sound_play(SFX_CTR_UP);
        dice_roll_d6(cur.counters, true);
    } else if (cur.counters > 0) {
        cur.counters--;
        // in dice mode the exit sound is only for a die leaving the card
        sound_play(diceMode && cur.counters % 6 ? SFX_CTR_UP : SFX_CTR_DOWN);
        dice_roll_d6(cur.counters, false);
    } else {
        show_toast("No counters to remove");
    }
}

static void toggle_dice(void)
{
    diceMode = !diceMode;
    show_toast(diceMode ? "Dice on" : "Dice off");
    sound_play(diceMode ? SFX_CTR_UP : SFX_CTR_DOWN);
}

// Advances the animations by one frame.
static void tick_anim(void)
{
    if (spawnAnim > 0) spawnAnim--;
    if (removeAnim > 0) removeAnim--;
    if (tapRemoveAnim > 0) tapRemoveAnim--;
    if (swipeBack.on && (swipeBack.p *= 0.7f) < 0.01f) swipeBack.on = false;
    if (tapAnim > 0) {
        if (--tapAnim == 0 && sacrificing) { deathAnim = DEATH_FRAMES; sound_play(SFX_DEATH); }
    } else if (deathAnim > 0) {
        if (--deathAnim == 0) {
            sacrificing = false;
            if (cur.qty == 0) show_toast("Last %s used up", db.items[cur.token].name);
        }
    }
    dice_tick();
    if (in_play()) {
        dice_d20_count(D20_BOTTOM, untapped(), diceMode);
        dice_d20_count(D20_TOP, cur.tapped, diceMode);
    }
}

static int shown_token(void)
{
    if (menuOpen) {
        if (artOpen) return artTi;
        return resultCount ? results[listSel] : -1;
    }
    return in_play() ? cur.token : -1;
}

// Saved state of printing i of the art picker's token: 1 yes, 0 no, -1 not known yet.
static int art_saved(int i)
{
    if (i < 0 || i >= ART_MAX) return 0;
    if (artSaved[i] < 0 && artChecks > 0) {
        artChecks--;
        artSaved[i] = dl_key_saved(token_print(&db, &db.items[artTi], i)->key) ? 1 : 0;
    }
    return artSaved[i];
}

// ---------------------------------------------------------------------------
// Image loading (called right after C3D_FrameBegin so the GPU is idle)
// ---------------------------------------------------------------------------
static void load_preview(void)
{
    // the art picker's highlighted printing: a small preview unless it's saved
    if (!artOpen || artTi < 0) return;
    const Token *t = &db.items[artTi];
    const Print *pr = token_print(&db, t, artSel);
    int saved = art_saved(artSel);
    if (saved != 0) return;                     // saved: the full art is shown instead (or not known yet)
    int tag = artTi * 256 + artSel;
    if (tag != prevTag) {
        prevTag = tag;
        havePrev = false;
        prevState = 0;
        dl_preview(pr->url, tag);
    }
    if (prevState != 0) return;
    if (!prevTexReady) {
        if (!C3D_TexInit(&prevTex, PREV_TEX, PREV_TEX, GPU_RGB565)) return;
        C3D_TexSetFilter(&prevTex, GPU_LINEAR, GPU_LINEAR);
        prevTexReady = true;
    }
    int w = 0, h = 0;
    int r = dl_preview_take(tag, (unsigned short *)prevTex.data, &w, &h);
    if (r == 1 && w > 0 && h > 0) {
        C3D_TexFlush(&prevTex);
        prevSub.width = w;
        prevSub.height = h;
        prevSub.left = 0.0f;
        prevSub.top = 1.0f;
        prevSub.right = (float)w / PREV_TEX;
        prevSub.bottom = 1.0f - (float)h / PREV_TEX;
        prevImg.tex = &prevTex;
        prevImg.subtex = &prevSub;
        havePrev = true;
        prevState = 1;
    } else if (r == -1) {
        prevState = -1;
    }
}

static void update_image(void)
{
    int want = shown_token();
    const char *key = "";
    if (want >= 0) {
        const Token *t = &db.items[want];
        key = artOpen && want == artTi ? token_print(&db, t, artSel)->key : t->key;
    }
    // a download just finished for the art on screen: load it now
    for (int done; (done = dl_take_finished()) >= 0; ) {
        if (done == want && !haveImg) sheetKey[0] = '\0';
        if (artOpen && done == artTi && db.items[done].art < ART_MAX) artSaved[db.items[done].art] = -1;   // check again
    }
    if (strcmp(key, wantKey) != 0) { snprintf(wantKey, sizeof(wantKey), "%s", key); stableFrames = 0; }
    else stableFrames++;
    load_preview();

    // Wait a few frames so fast scrolling doesn't hammer the SD card.
    if ((want == sheetToken && strcmp(key, sheetKey) == 0) || stableFrames < 6) return;

    haveImg = false;
    sheetToken = want;
    snprintf(sheetKey, sizeof(sheetKey), "%s", key);
    if (want < 0 || !key[0]) return;

    if (!texReady) {
        if (!C3D_TexInit(&cardTex, TEX_PX_W, TEX_PX_H, GPU_RGB565)) return;
        C3D_TexSetFilter(&cardTex, GPU_LINEAR, GPU_LINEAR);
        texReady = true;
    }

    // Saved art: img/<key>.tex. Not there yet? The token's own art is downloaded
    // (the frame shows until it arrives, or for good without internet); other
    // printings in the art picker get a small preview instead.
    char path[160];
    dl_key_path(key, path, sizeof(path));
    FILE *f = fopen(path, "rb");
    bool ownArt = strcmp(key, db.items[want].key) == 0;
    if (!f) { if (ownArt) dl_want(want); return; }
    u8 hdr[TEX_HEADER];
    memset(cardTex.data, 0, cardTex.size);
    bool ok = fread(hdr, 1, TEX_HEADER, f) == TEX_HEADER &&
              fread(cardTex.data, 1, TEX_DATA_SIZE, f) == TEX_DATA_SIZE;
    fclose(f);
    int w = hdr[0] | (hdr[1] << 8), h = hdr[2] | (hdr[3] << 8);
    if (!ok || w < 1 || w > CARD_PX_W || h < 1 || h > CARD_PX_H) {
        remove(path);
        if (ownArt) { dl_forget(want); dl_want(want); }
        return;
    }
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

// Opacity applied to the frame being drawn (used by the animations).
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

// How a card is drawn.
typedef struct {
    float alpha;       // opacity 0..1
    float flash;       // washed toward flashColor 0..1
    bool flashBlack;   // death: toward black (otherwise white, for the summon)
    float darken;      // a card lower in a pile is a little darker
    bool rim;          // pale cardstock edge (cards under the top one)
    bool overlay;      // counters (box or d6s) on top of the card
} CardFx;
static const CardFx FX_PLAIN = { 1, 0, false, 0, false, true };

// Counters on the card, in frame units (origin at the card's center).
static void draw_card_overlay(int tokenIdx, float cx, float cy, float scale, float angle)
{
    const Token *t = &db.items[tokenIdx];
    if (menuOpen || tokenIdx != cur.token || cur.counters <= 0 || !is_creature(t)) return;
    const float x = -FRAME_W / 2, y = -FRAME_H / 2, w = FRAME_W, h = FRAME_H;
    if (diceMode) {
        CardPlace place = { cx, cy, angle, scale * CARD_H / FRAME_H,
                            BOT_W, drawingTop ? TOP_H : BOT_H };
        dice_draw_d6s(cur.counters, t->colors, &place, FRAME_W, FRAME_H);
        return;
    }
    // the +1/+1 box, just above the power/toughness box
    char lbl[24];
    snprintf(lbl, sizeof(lbl), "+%d/+%d", cur.counters, cur.counters);
    float bw = text_width(lbl, 0.44f) + 12;
    if (bw < 42) bw = 42;
    C2D_DrawRectSolid(x + w - 10 - bw, y + h - 52, 0.5f, bw, 19, CLR_BLACK);
    C2D_DrawRectSolid(x + w - 9 - bw, y + h - 51, 0.5f, bw - 2, 17, CLR_CTR_BOX);
    draw_text_center(x + w - 10 - bw / 2, y + h - 50, 0.44f, CLR_CTR_TEXT, lbl);
}

// Draws a card centered on (cx, cy) in portrait coordinates, at `scale` of
// CARD_W x CARD_H, turned clockwise by `angle` degrees.
static void draw_card_fx(int tokenIdx, float cx, float cy, float scale, float angle, const CardFx *fx)
{
    const Token *t = &db.items[tokenIdx];
    portrait_begin(drawingTop);
    C2D_ViewTranslate(cx, cy);
    if (angle != 0.0f) C2D_ViewRotate(DEG(angle));
    C2D_ViewScale(scale, scale);

    u32 flashClr = fx->flashBlack ? C2D_Color32f(0, 0, 0, fx->flash * fx->alpha)
                                  : C2D_Color32f(1, 1, 1, fx->flash * fx->alpha);
    if (haveImg && sheetToken == tokenIdx) {
        C2D_ImageTint tint;
        float c = fx->flashBlack ? 0.0f : 1.0f;
        C2D_PlainImageTint(&tint, C2D_Color32f(c, c, c, fx->alpha), fx->flash);
        bool plain = fx->alpha >= 1.0f && fx->flash <= 0.0f;
        C2D_DrawImageAt(cardImg, -CARD_W / 2, -CARD_H / 2, 0.5f, plain ? NULL : &tint,
                        CARD_W / cardSub.width, CARD_H / cardSub.height);
        C2D_ViewScale(CARD_W / FRAME_W, CARD_H / FRAME_H);
    } else {
        C2D_ViewScale(CARD_W / FRAME_W, CARD_H / FRAME_H);
        cardAlpha = fx->alpha;
        draw_card_frame(t, -FRAME_W / 2, -FRAME_H / 2);
        if (fx->flash > 0.0f)
            C2D_DrawRectSolid(-FRAME_W / 2, -FRAME_H / 2, 0.5f, FRAME_W, FRAME_H, flashClr);
        cardAlpha = 1.0f;
    }
    // now in frame units, origin at the card's center
    if (fx->darken > 0)
        C2D_DrawRectSolid(-FRAME_W / 2, -FRAME_H / 2, 0.5f, FRAME_W, FRAME_H, C2D_Color32f(0, 0, 0, fx->darken));
    if (fx->rim) {
        u32 e = CLR_EDGE_PALE;
        float k = 1.2f / (scale * CARD_H / FRAME_H);   // about 1.2 screen pixels
        C2D_DrawRectSolid(-FRAME_W / 2, -FRAME_H / 2, 0.5f, FRAME_W, k, e);
        C2D_DrawRectSolid(-FRAME_W / 2, FRAME_H / 2 - k, 0.5f, FRAME_W, k, e);
        C2D_DrawRectSolid(-FRAME_W / 2, -FRAME_H / 2, 0.5f, k, FRAME_H, e);
        C2D_DrawRectSolid(FRAME_W / 2 - k, -FRAME_H / 2, 0.5f, k, FRAME_H, e);
    }
    if (fx->overlay && fx->alpha >= 1.0f) draw_card_overlay(tokenIdx, cx, cy, scale, angle);
    portrait_begin(drawingTop);
}

static void draw_card(int tokenIdx, float cx, float cy, float scale, float angle)
{
    draw_card_fx(tokenIdx, cx, cy, scale, angle, &FX_PLAIN);
}

// A pile of n copies: the top card sits straight, the ones under it peek out a
// little (each layer's nudge is fixed by its place from the bottom, so adding
// a card never reshuffles the pile).
static float layer_rand(int i, float off)
{
    float x = sinf((i + off) * 127.1f + 311.7f) * 43758.5453f;
    return x - floorf(x);
}

// moving = a pile in motion: no dice on it (dice only ride on cards at rest,
// so a sliding card never carries its dice across other dice)
static void draw_pile_fx(int tokenIdx, float cx, float cy, float scale, float angle, int n, bool moving);
static void draw_pile(int tokenIdx, float cx, float cy, float scale, float angle, int n)
{
    draw_pile_fx(tokenIdx, cx, cy, scale, angle, n, false);
}

static void draw_pile_fx(int tokenIdx, float cx, float cy, float scale, float angle, int n, bool moving)
{
    if (n <= 0) return;
    int under = n - 1, from = under > PILE_SHOW ? under - PILE_SHOW : 0;
    float rad = DEG(angle), cs = cosf(rad), sn = sinf(rad);
    for (int i = from; i < under; i++) {
        float dx = (layer_rand(i, 0) * 2 - 1) * 7, dy = (layer_rand(i, 0.37f) * 2 - 1) * 5,
              da = (layer_rand(i, 0.71f) * 2 - 1) * 4;
        int depth = under - i;
        float x = dx * scale, y = (dy + depth * 0.7f) * scale;
        float d = 0.06f + depth * 0.045f;
        CardFx fx = { 1, 0, false, d > 0.32f ? 0.32f : d, true, false };
        draw_card_fx(tokenIdx, cx + x * cs - y * sn, cy + x * sn + y * cs, scale, angle + da, &fx);
    }
    CardFx top = FX_PLAIN;
    top.overlay = !moving;
    draw_card_fx(tokenIdx, cx, cy, scale, angle, &top);
}

// Death: the card darkens to black and shudders, then shrinks, tips over and
// fades while ash drifts away. `left` = frames left, at `scale` and `angle`.
static void draw_dying_card(int tokenIdx, float cx, float cy, int left, float scale, float angle)
{
    float t = 1.0f - (float)left / DEATH_FRAMES;          // 0 -> 1
    float flash = t / 0.3f * 0.92f;
    if (flash > 0.92f) flash = 0.92f;
    float shake = t < 0.4f ? (1.0f - t / 0.4f) * 4.0f : 0.0f;
    float k = t < 0.25f ? 0.0f : (t - 0.25f) / 0.75f;    // shrink phase 0 -> 1
    float e = k * k;                                      // accelerates
    float jx = shake * sinf(left * 2.7f);
    float jy = shake * cosf(left * 3.3f);

    CardFx fx = { 1.0f - e, flash, true, 0, false, false };
    draw_card_fx(tokenIdx, cx + jx, cy + jy + 18.0f * e, scale * (1.0f - 0.88f * e),
                 angle - 14.0f * e, &fx);

    // ash, flying out from the card
    if (t > 0.2f) {
        float pt = (t - 0.2f) / 0.8f;
        for (int i = 0; i < 22; i++) {
            float ang = i * 2.39996f;                      // golden-angle spread
            float dist = (50.0f + (float)((i * 53) % 90)) * pt;
            float x = cx + cosf(ang) * dist;
            float y = cy + sinf(ang) * dist * 0.8f - 25.0f * pt;  // drift upward
            float sz = 2.0f + (i % 3);
            u8 a = (u8)(255 * (1.0f - pt));
            u32 col = (i % 3 == 0) ? C2D_Color32(0, 0, 0, a)
                    : (i % 3 == 1) ? C2D_Color32(0x1A, 0x17, 0x14, a)
                                   : C2D_Color32(0x4A, 0x44, 0x40, a);
            C2D_DrawRectSolid(x, y, 0.5f, sz, sz, col);
        }
    }
}

// Where the d20s sit (one per 20 copies): a row across the top of the card
// (bottom screen); the empty corners beside the turned card (top screen).
// Spaced so no two dice ever touch, d6s included, even while rolling.
static const float D20_BOT_POS[3][2] = { { 190, 44 }, { 120, 44 }, { 50, 44 } };
static const float D20_TOP_POS[3][2] = { { 201, 66 }, { 38, 335 }, { 40, 62 } };

static float ease_out(float p) { return 1.0f - (1.0f - p) * (1.0f - p) * (1.0f - p); }

// Animation progress: q = 0 at the edge next to the other screen, 1 at rest
// on the top screen. Tapping runs 0 -> 1, untapping 1 -> 0.
static float anim_q(void)
{
    float p = ease_out(1.0f - (float)tapAnim / TAP_FRAMES);
    return untapping ? 1.0f - p : p;
}

// The summon: flecks gather in from around the card, then it grows in from
// small and washed-out white, overshoots a touch and settles with a small jolt.
static void draw_spawning_card(int tokenIdx, float cx, float cy)
{
    float t = 1.0f - (float)spawnAnim / SPAWN_FRAMES;   // 0 -> 1
    if (t < 0.6f) {
        float pt = t / 0.6f, r = 1.0f - pt;
        for (int i = 0; i < 22; i++) {
            float ang = i * 2.39996f;
            float dist = (60.0f + (float)((i * 53) % 90)) * r;
            float x = cx + cosf(ang) * dist;
            float y = cy + sinf(ang) * dist * 0.8f + 20.0f * r;
            float sz = 2.0f + (i % 3);
            float a = pt < 0.2f ? pt / 0.2f : r * 1.25f;
            if (a > 1.0f) a = 1.0f;
            u32 col = (i % 3 == 0) ? C2D_Color32(0x2A, 0x24, 0x20, (u8)(255 * a))
                                   : C2D_Color32(0xE8, 0xDF, 0xC8, (u8)(255 * a));
            C2D_DrawRectSolid(x, y, 0.5f, sz, sz, col);
        }
    }
    float k = t < 0.2f ? 0.0f : (t - 0.2f) / 0.8f;
    if (k <= 0.0f) return;
    const float c1 = 1.4f, c3 = c1 + 1.0f;
    float b = 1.0f + c3 * powf(k - 1.0f, 3) + c1 * powf(k - 1.0f, 2);
    float alpha = k * 2.0f > 1.0f ? 1.0f : k * 2.0f;
    float jolt = k > 0.8f ? (1.0f - k) / 0.2f * 2.5f : 0.0f;
    CardFx fx = { alpha, (1.0f - k) * 0.9f, false, 0, false, false };   // no dice while it's summoned
    draw_card_fx(tokenIdx, cx + jolt * sinf(spawnAnim * 3.1f), cy - 10.0f * (1.0f - k),
                 (0.12f + 0.88f * b) * FIT, 8.0f * (1.0f - k), &fx);
}

// ---------------------------------------------------------------------------
// Drawing: top screen (240x400 portrait)
// ---------------------------------------------------------------------------
static void draw_color_pip(float x, float y, const char *colors)
{
    C2D_DrawRectSolid(x, y, 0.5f, 10, 10, CLR_BLACK);
    C2D_DrawRectSolid(x + 1, y + 1, 0.5f, 8, 8, token_color(colors));
}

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

static void draw_top_art(void)
{
    const Token *t = &db.items[artTi];
    const Print *pr = token_print(&db, t, artSel);
    int n = token_print_count(t);
    bool saved = art_saved(artSel) == 1;
    if (saved || !havePrev) {
        draw_card(artTi, TOP_W / 2, 150, 0.88f, 0);   // full art if loaded, else the frame
    } else {
        // the small preview, stretched to card size
        portrait_begin(true);
        C2D_ViewTranslate(TOP_W / 2, 150);
        C2D_ViewScale(0.88f, 0.88f);
        C2D_DrawImageAt(prevImg, -CARD_W / 2, -CARD_H / 2, 0.5f, NULL,
                        CARD_W / prevSub.width, CARD_H / prevSub.height);
        portrait_begin(true);
    }
    draw_textf(8, 294, 0.55f, CLR_TEXT, "Art %d of %d", artSel + 1, n);
    char info[48];
    snprintf(info, sizeof(info), "%s%s%s", pr->set, pr->year[0] ? " \xC2\xB7 " : "", pr->year);
    draw_text_right(TOP_W - 8, 296, 0.45f, CLR_DIM, info);
    if (pr->artist[0]) draw_textf(8, 318, 0.4f, CLR_DIM, "Artist: %s", pr->artist);
    if (artSel == t->art && dl_busy_with(artTi)) draw_text(8, 344, 0.45f, CLR_ACCENT, "Downloading...");
    else if (saved) draw_text(8, 344, 0.45f, CLR_GOOD, "Saved on the SD card");
    else if (havePrev) {
        draw_text(8, 344, 0.45f, CLR_ACCENT, "Small preview (not saved)");
        draw_text(8, 362, 0.38f, CLR_DIM, "Choose it to download the full art");
    } else if (prevState < 0) {
        draw_text(8, 344, 0.45f, CLR_DIM, "No preview (offline?)");
    } else {
        draw_text(8, 344, 0.45f, CLR_DIM, "Loading preview...");
    }
}

static void draw_top_write(void)
{
    draw_text(8, 10, 0.42f, CLR_DIM, "Searching for");
    C2D_DrawRectSolid(8, 32, 0.5f, 224, 34, CLR_PANEL);
    draw_text(14, 38, 0.75f, CLR_TEXT, wText);
    if ((frameNo >> 4) & 1)
        C2D_DrawRectSolid(14 + text_width(wText, 0.75f) + 2, 38, 0.5f, 2, 24, CLR_ACCENT);
    int m = 0;
    for (int i = 0; i < db.count; i++) if (in_filter(i, wText)) m++;
    bool any = false;
    for (const char *p = wText; *p; p++) if (*p != ' ') any = true;
    if (any) draw_textf(8, 78, 0.45f, CLR_DIM, "%d match%s", m, m == 1 ? "" : "es");
    else draw_text(8, 78, 0.45f, CLR_DIM, "Write a letter on the touch screen");
    int r = 0;
    for (int i = 0; i < db.count && r < 11; i++) {
        if (!in_filter(i, wText)) continue;
        const Token *t = &db.items[i];
        float y = 102 + r * 26;
        C2D_DrawRectSolid(8, y, 0.5f, 224, 24, (r & 1) ? CLR_ROW_ALT : CLR_BG);
        draw_color_pip(12, y + 7, t->colors);
        draw_text(28, y + 4, 0.46f, CLR_TEXT, t->name);
        if (t->pt[0]) draw_text_right(226, y + 4, 0.46f, CLR_DIM, t->pt);
        r++;
    }
    if (m > 11) draw_textf(8, 380, 0.38f, CLR_DIM, "and %d more", m - 11);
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
    if (cur.tapped > 0 || (animating && untapping) || sacrificing || tapRemoveAnim > 0) {
        // Tapped zone: the pile, same size as on the bottom screen, turned.
        int resting = cur.tapped - ((animating && !untapping && !sacrificing) ? 1 : 0);
        draw_pile(cur.token, TAP_CX, TAP_CY, TAP_SCALE, TAP_ANGLE, resting);
        if (animating) {
            float q = anim_q();
            float off = -top_side() * 250.0f * (1.0f - q);
            draw_pile_fx(cur.token, TAP_CX + off, TAP_CY, TAP_SCALE, TAP_ANGLE * q, untapping ? animCount : 1, true);
        }
        if (tapRemoveAnim > 0) draw_dying_card(cur.token, TAP_CX, TAP_CY, tapRemoveAnim, TAP_SCALE, TAP_ANGLE);
        if (deathAnim > 0) draw_dying_card(cur.token, TAP_CX, TAP_CY, deathAnim, TAP_SCALE, TAP_ANGLE);
        // d20: in the empty corner beside the turned card
        if (diceMode)
            dice_draw_d20s(D20_TOP, D20_TOP_POS, 3, cur.tapped, CARD_H * TAP_SCALE / CARD_MM_H, t->colors, TOP_W, TOP_H);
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
    draw_text(8, 342, 0.4f, CLR_DIM, t->sacOnUse ? "Down or swipe down: use (sacrifice)"
                                                 : "Left, touch or swipe left: tap");
    draw_text(8, 358, 0.4f, CLR_DIM, t->sacOnUse ? "Left: tap   Up: add a copy"
                                                 : "Up / Down: add / remove a copy");
}

static void draw_top(void)
{
    portrait_begin(true);
    boldText = !menuOpen;
    if (menuOpen && writeOpen) draw_top_write();
    else if (menuOpen && artOpen) draw_top_art();
    else if (menuOpen) draw_top_preview();
    else draw_top_play();
    boldText = false;
    C2D_ViewReset();
}

// ---------------------------------------------------------------------------
// Drawing: bottom screen (240x320 portrait)
// ---------------------------------------------------------------------------
typedef struct { float x, y, w, h; const char *label; u32 key; } Button;

static const Button deckButton  = {   0, 0, 176, 26, "", KEY_R };
static const Button closeButton = { 176, 0, 64, 26, "B  Close", KEY_B };
// two-line labels: the button, then what it does
static const Button menuButtons[] = {
    {   3, 280, 44, 36, "Y\nSearch", KEY_Y },
    {  50, 280, 44, 36, "X\nArt",    KEY_X },
    {  97, 280, 44, 36, "R\nDeck",   KEY_R },
    { 144, 280, 44, 36, "ZL\n+ Deck", KEY_ZL },
    { 191, 280, 46, 36, "A\nChoose", KEY_A },
};
static const Button deckEditButtons[] = {
    {   4, 280, 114, 36, "B  Back",        KEY_B },
    { 122, 280, 114, 36, "A  Add / remove", KEY_A },
};
static const Button artButtons[] = {
    {   4, 280, 114, 36, "B  Back",         KEY_B },
    { 122, 280, 114, 36, "A  Use this art", KEY_A },
};
static const Button writeButtons[] = {
    {   4, 280, 56, 36, "B  Erase", KEY_B },
    {  62, 280, 56, 36, "X  Space", KEY_X },
    { 120, 280, 56, 36, "L  Clear", KEY_L },
    { 178, 280, 58, 36, "A  Done",  KEY_A },
};
#define COUNT(a) (int)(sizeof(a) / sizeof((a)[0]))

#define LIST_Y      56
#define LIST_ROW    24
#define LIST_ROWS   8
#define DLBAR_Y     252     // "Download art" bar above the buttons
#define DLBAR_H     24
#define PAD_X       4       // the notebook page for handwriting
#define PAD_Y       86
#define PAD_W       232
#define PAD_H       188
#define ALTS_Y      58

static void draw_button(const Button *b)
{
    C2D_DrawRectSolid(b->x, b->y, 0.5f, b->w, b->h, CLR_BTN_EDGE);
    C2D_DrawRectSolid(b->x + 1, b->y + 1, 0.5f, b->w - 2, b->h - 2, CLR_BTN);
    const char *nl = strchr(b->label, '\n');
    if (nl) {
        char key[8];
        snprintf(key, sizeof(key), "%.*s", (int)(nl - b->label), b->label);
        draw_text_center(b->x + b->w / 2, b->y + 3, 0.36f, CLR_ACCENT, key);
        draw_text_center(b->x + b->w / 2, b->y + 18, 0.36f, CLR_DIM, nl + 1);
    } else {
        draw_text_center(b->x + b->w / 2, b->y + (b->h - 13) / 2, 0.38f, CLR_DIM, b->label);
    }
}

// "Download art" bar: fetches the chosen art for every token in the list (a
// deck, a search, or everything) so it's ready without internet later.
static int dlConfirmUntil;   // frame counter deadline for "tap again" on big lists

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
    } else if (resultCount == 1) {
        draw_text(10, DLBAR_Y + 5, 0.4f, CLR_DIM, "ZR  Download art for this token");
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

    // search (tap to write)
    C2D_DrawRectSolid(4, 30, 0.5f, BOT_W - 8, 22, CLR_PANEL);
    if (query[0]) draw_textf(8, 33, 0.42f, CLR_TEXT, "Search: %s", query);
    else draw_text(8, 33, 0.42f, CLR_DIM, "Tap to search...");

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

static void draw_art_menu(void)
{
    const Token *t = &db.items[artTi];
    int n = token_print_count(t);
    C2D_DrawRectSolid(0, 0, 0.5f, BOT_W, 26, CLR_PANEL);
    draw_textf(8, 6, 0.42f, CLR_TEXT, "Art for %s (%d)", t->name, n);
    C2D_DrawRectSolid(176, 0, 0.5f, 64, 26, CLR_BTN);
    draw_text_center(208, 6, 0.42f, CLR_DIM, "B  Back");
    for (int r = 0; r < ART_ROWS; r++) {
        int i = artScroll + r;
        if (i >= n) break;
        const Print *pr = token_print(&db, t, i);
        float y = 30 + r * 28;
        C2D_DrawRectSolid(0, y, 0.5f, BOT_W - 6, 28, i == artSel ? CLR_ROW_SEL : (r & 1) ? CLR_ROW_ALT : CLR_BG);
        draw_textf(10, y + 6, 0.5f, CLR_TEXT, "%d", i + 1);
        draw_textf(38, y + 6, 0.47f, CLR_TEXT, "%s%s%s", pr->set, pr->year[0] ? " \xC2\xB7 " : "", pr->year);
        if (t->art == i) draw_text_right(BOT_W - 12, y + 7, 0.42f, CLR_ACCENT, "In use");
        else if (art_saved(i) == 1) draw_text_right(BOT_W - 12, y + 7, 0.42f, CLR_DIM, "Saved");
    }
    C2D_DrawRectSolid(4, DLBAR_Y, 0.5f, BOT_W - 8, DLBAR_H, CLR_PANEL);
    draw_text(10, DLBAR_Y + 5, 0.4f, CLR_DIM, "Only the art you choose is downloaded");
    for (int i = 0; i < COUNT(artButtons); i++) draw_button(&artButtons[i]);
}

static void draw_deck_edit(void)
{
    const Token *t = &db.items[results[listSel]];
    C2D_DrawRectSolid(0, 0, 0.5f, BOT_W, 26, CLR_PANEL);
    draw_textf(8, 6, 0.42f, CLR_TEXT, "Add %s to:", t->name);
    C2D_DrawRectSolid(176, 0, 0.5f, 64, 26, CLR_BTN);
    draw_text_center(208, 6, 0.42f, CLR_DIM, "B  Back");
    for (int r = 0; r < DECK_ROWS; r++) {
        int i = deckEditScroll + r;
        if (i >= deckCount) break;
        float y = 30 + r * 28;
        bool in = deck_has(&decks[i], results[listSel]);
        C2D_DrawRectSolid(0, y, 0.5f, BOT_W - 6, 28, i == deckEditSel ? CLR_ROW_SEL : (r & 1) ? CLR_ROW_ALT : CLR_BG);
        // checkbox
        C2D_DrawRectSolid(10, y + 6, 0.5f, 16, 16, CLR_BTN_EDGE);
        C2D_DrawRectSolid(11, y + 7, 0.5f, 14, 14, in ? CLR_GOOD : CLR_BG);
        if (in) draw_text_center(18, y + 5, 0.45f, CLR_INK, "\xE2\x9C\x93");
        draw_text(34, y + 6, 0.47f, in ? CLR_TEXT : CLR_DIM, decks[i].name);
        draw_textf(BOT_W - 12 - text_width("00", 0.4f), y + 7, 0.4f, CLR_DIM, "%d", decks[i].count);
    }
    C2D_DrawRectSolid(4, DLBAR_Y, 0.5f, BOT_W - 8, DLBAR_H, CLR_PANEL);
    draw_text(10, DLBAR_Y + 5, 0.4f, CLR_DIM, "Changes are saved on this 3DS");
    for (int i = 0; i < COUNT(deckEditButtons); i++) draw_button(&deckEditButtons[i]);
}

static void draw_write_menu(void)
{
    C2D_DrawRectSolid(0, 0, 0.5f, BOT_W, 26, CLR_PANEL);
    draw_text(8, 6, 0.42f, CLR_TEXT, "Write to search");
    C2D_DrawRectSolid(176, 0, 0.5f, 64, 26, CLR_BTN);
    draw_text_center(208, 6, 0.42f, CLR_DIM, "A  Done");
    C2D_DrawRectSolid(4, 30, 0.5f, 232, 24, CLR_PANEL);
    draw_text(10, 33, 0.5f, CLR_TEXT, wText);
    if (lastAlts[0]) {
        draw_text(6, ALTS_Y + 5, 0.38f, CLR_DIM, "Or:");
        for (int k = 0; lastAlts[k] && k < 3; k++) {
            float x = 34 + k * 40;
            char s[2] = { lastAlts[k], 0 };
            C2D_DrawRectSolid(x, ALTS_Y, 0.5f, 34, 22, CLR_BTN);
            draw_text_center(x + 17, ALTS_Y + 3, 0.5f, CLR_TEXT, s);
        }
    } else {
        draw_text(6, ALTS_Y + 5, 0.38f, CLR_DIM, "One capital letter at a time");
    }
    // the notebook page
    C2D_DrawRectSolid(PAD_X, PAD_Y, 0.5f, PAD_W, PAD_H, CLR_PAGE);
    for (int y = PAD_Y + 30; y < PAD_Y + PAD_H; y += 30) C2D_DrawRectSolid(PAD_X, y, 0.5f, PAD_W, 1.2f, CLR_RULE);
    C2D_DrawRectSolid(PAD_X + 26, PAD_Y, 0.5f, 1.2f, PAD_H, CLR_MARGIN);
    // the ink
    for (int i = 0; i < ink.count; i++) {
        C2D_DrawCircleSolid(ink.x[i], ink.y[i], 0.5f, 1.75f, CLR_PEN);
        if (i > 0 && ink.stroke[i] == ink.stroke[i - 1])
            C2D_DrawLine(ink.x[i - 1], ink.y[i - 1], CLR_PEN, ink.x[i], ink.y[i], CLR_PEN, 3.5f, 0.5f);
    }
    for (int i = 0; i < COUNT(writeButtons); i++) draw_button(&writeButtons[i]);
}

static void draw_play(void)
{
    if (!in_play()) {
        draw_text_center(BOT_W / 2, 130, 0.6f, CLR_DIM, "No token chosen");
        draw_text_center(BOT_W / 2, 158, 0.45f, CLR_DIM, "Press B to pick one");
        return;
    }
    int un = untapped();
    bool animating = tapAnim > 0;
    bool spawning = spawnAnim > 0 && un > 0;
    const float cx = BOT_W / 2;

    // a tap swipe in progress moves the top card with the finger
    float tdrag = 0;
    if (!animating && un > 0) {
        if (swipe.active && swipe.moved && swipe.axis == 'h' && (swipe.x - swipe.x0) * top_side() > 0)
            tdrag = fminf(1.0f, fabsf((float)(swipe.x - swipe.x0)) / SWIPE_FULL);
        else if (swipeBack.on && swipeBack.tap)
            tdrag = swipeBack.p;
    }

    int resting = un - ((animating && untapping) ? animCount : 0) - (spawning ? 1 : 0) - (tdrag > 0 ? 1 : 0);
    if (resting > 0) {
        draw_pile(cur.token, cx, CARD_CY, FIT, 0, resting);
    } else {
        // empty slot where the card was
        const float w = CARD_W * FIT, h = 294;
        C2D_DrawRectSolid((BOT_W - w) / 2, 0, 0.5f, w, h, CLR_BTN_EDGE);
        C2D_DrawRectSolid((BOT_W - w) / 2 + 2, 2, 0.5f, w - 4, h - 4, CLR_BG);
        if (spawning || removeAnim > 0) {
            // a copy is appearing or dying here: no message
        } else if (cur.qty == 0) {
            draw_text_center(cx, 120, 0.7f, CLR_DIM, "None left");
            draw_text_center(cx, 152, 0.42f, CLR_DIM, "Up: add a copy   B: menu");
        } else {
            draw_text_center(cx, 120, 0.7f, CLR_DIM, "All tapped");
            draw_text_center(cx, 152, 0.42f, CLR_DIM, "Right: untap one   X: untap all");
        }
    }
    if (spawning) draw_spawning_card(cur.token, cx, CARD_CY);
    if (removeAnim > 0) draw_dying_card(cur.token, cx, CARD_CY, removeAnim, FIT, 0);
    if (tdrag > 0) draw_pile_fx(cur.token, cx + top_side() * 260.0f * tdrag, CARD_CY, FIT, 0, 1, true);
    if (animating) {
        // Tapping: the copy slides off toward the top screen.
        // Untapping: the copies slide in from the top screen's side to the middle.
        draw_pile_fx(cur.token, cx + top_side() * 260.0f * anim_q(), CARD_CY, FIT, 0, untapping ? animCount : 1, true);
    } else if (cur.tapped > 0) {
        // an untap swipe: a tapped copy slides in under the finger
        float p = 0;
        if (swipe.active && swipe.moved && swipe.axis == 'h' && (swipe.x - swipe.x0) * top_side() < 0)
            p = fminf(1.0f, fabsf((float)(swipe.x - swipe.x0)) / SWIPE_FULL);
        else if (swipeBack.on && !swipeBack.tap)
            p = swipeBack.p;
        if (p > 0) draw_pile_fx(cur.token, cx + top_side() * 260.0f * (1 - p), CARD_CY, FIT, 0, 1, true);
    }
    // d20: top right of the card
    if (diceMode)
        dice_draw_d20s(D20_BOTTOM, D20_BOT_POS, 3, un, CARD_H * FIT / CARD_MM_H, db.items[cur.token].colors, BOT_W, BOT_H);

    // grey info bar
    char pt[16], ctr[32];
    current_pt(pt, sizeof(pt));
    counter_text(ctr, sizeof(ctr));
    C2D_DrawRectSolid(0, BOT_H - STRIP_H, 0.5f, BOT_W, STRIP_H, CLR_PANEL);
    draw_textf(8, BOT_H - 23, 0.55f, CLR_ACCENT, "x%d", un);
    if (ctr[0]) draw_textf(48, BOT_H - 21, 0.45f, CLR_ACCENT, "%s  %s", pt, ctr);
    if (!haveImg && dl_busy_with(cur.token) && !ctr[0])
        draw_text(48, BOT_H - 21, 0.42f, CLR_DIM, "Loading art...");
    draw_text_right(BOT_W - 8, BOT_H - 21, 0.42f, CLR_DIM, "B: menu");
}

static void draw_bottom(void)
{
    portrait_begin(false);
    boldText = !menuOpen;
    if (menuOpen && writeOpen) draw_write_menu();
    else if (menuOpen && deckEditOpen) draw_deck_edit();
    else if (menuOpen && artOpen) draw_art_menu();
    else if (menuOpen) draw_menu();
    else draw_play();
    boldText = false;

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
static bool hit(const Button *b, int x, int y)
{
    return x >= b->x && x < b->x + b->w && y >= b->y && y < b->y + b->h;
}

// Opens the menu with the token in play highlighted, if it's in the list.
static void open_menu(void)
{
    menuOpen = true;
    artOpen = writeOpen = deckEditOpen = false;
    for (int i = 0; i < resultCount; i++) {
        if (results[i] == cur.token) {
            listSel = i;
            if (listSel < listScroll) listScroll = listSel;
            if (listSel >= listScroll + LIST_ROWS) listScroll = listSel - LIST_ROWS + 1;
            break;
        }
    }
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

// ---- art picker ----
static void open_art(void)
{
    if (!resultCount) return;
    artTi = results[listSel];
    artOpen = true;
    artSel = db.items[artTi].art;
    artScroll = artSel - ART_ROWS + 1 > 0 ? artSel - ART_ROWS + 1 : 0;
    prevTag = -1;
    memset(artSaved, -1, sizeof(artSaved));
}

static void move_art(int d)
{
    int n = token_print_count(&db.items[artTi]);
    artSel += d;
    if (artSel < 0) artSel = 0;
    if (artSel >= n) artSel = n - 1;
    if (artSel < artScroll) artScroll = artSel;
    if (artSel >= artScroll + ART_ROWS) artScroll = artSel - ART_ROWS + 1;
}

static void use_art(void)
{
    Token *t = &db.items[artTi];
    artOpen = false;
    if (artSel == t->art) return;
    token_set_art(&db, artTi, artSel);
    art_save(&db, ART_FILE);
    dl_forget(artTi);
    if (dl_key_saved(t->key)) show_toast("Art changed");
    else { dl_want(artTi); show_toast("Downloading this art..."); }
}

static void handle_art_input(u32 down, u32 rep)
{
    if (down & (KEY_B | KEY_X)) { artOpen = false; return; }
    if (rep & KEY_DUP) move_art(-1);
    if (rep & (KEY_DDOWN | BTN_CDOWN)) move_art(1);
    if (rep & KEY_DLEFT) move_art(-ART_ROWS);
    if (rep & KEY_DRIGHT) move_art(ART_ROWS);
    if (down & KEY_A) use_art();
}

// ---- add to a deck ----
static void open_deck_edit(void)
{
    if (!resultCount) return;
    if (!deckCount) { show_toast("No decks yet (see decks/HOW_TO.md)"); return; }
    deckEditOpen = true;
    deckEditSel = deckFilter >= 0 ? deckFilter : 0;
    deckEditScroll = deckEditSel - DECK_ROWS + 1 > 0 ? deckEditSel - DECK_ROWS + 1 : 0;
}

static void move_deck_edit(int d)
{
    deckEditSel += d;
    if (deckEditSel < 0) deckEditSel = 0;
    if (deckEditSel >= deckCount) deckEditSel = deckCount - 1;
    if (deckEditSel < deckEditScroll) deckEditScroll = deckEditSel;
    if (deckEditSel >= deckEditScroll + DECK_ROWS) deckEditScroll = deckEditSel - DECK_ROWS + 1;
}

static void toggle_in_deck(void)
{
    int ti = results[listSel];
    Deck *d = &decks[deckEditSel];
    bool in = deck_toggle(d, ti);
    deck_edits_save(decks, deckCount, &db, DECK_EDITS);
    show_toast(in ? "Added to %s" : "Removed from %s", d->name);
}

static void close_deck_edit(void)
{
    deckEditOpen = false;
    if (deckFilter < 0) return;
    // the list may have changed (a token left this deck): keep the highlight if possible
    int keep = resultCount ? results[listSel] : -1;
    refilter();
    for (int i = 0; i < resultCount; i++) if (results[i] == keep) { listSel = i; break; }
    move_sel(0);
}

static void handle_deck_edit_input(u32 down, u32 rep)
{
    if (down & (KEY_B | KEY_ZL)) { close_deck_edit(); return; }
    if (rep & KEY_DUP) move_deck_edit(-1);
    if (rep & (KEY_DDOWN | BTN_CDOWN)) move_deck_edit(1);
    if (rep & KEY_DLEFT) move_deck_edit(-DECK_ROWS);
    if (rep & KEY_DRIGHT) move_deck_edit(DECK_ROWS);
    if (down & KEY_A) toggle_in_deck();
}

static u32 deck_edit_touch(int x, int y)
{
    if (y < 26) return x >= 176 ? KEY_B : 0;
    if (y >= 30 && y < 30 + DECK_ROWS * 28) {
        int i = deckEditScroll + (y - 30) / 28;
        if (i < deckCount) { deckEditSel = i; return KEY_A; }   // tap a deck to add/remove
        return 0;
    }
    for (int i = 0; i < COUNT(deckEditButtons); i++)
        if (hit(&deckEditButtons[i], x, y)) return deckEditButtons[i].key;
    return 0;
}

// ---- handwriting ----
static void open_write(void)
{
    writeOpen = true;
    snprintf(wText, sizeof(wText), "%s", query);
    hw_clear(&ink);
    penWait = 0;
    lastAlts[0] = '\0';
}

// Reads the ink as one capital letter. Prefers a letter that still leaves some
// token whose name starts with what's written.
static void recognize_now(void)
{
    penWait = 0;
    HwCandidate c[26];
    int n = hw_recognize(&ink, c);
    hw_clear(&ink);
    if (!n) return;
    size_t len = strlen(wText);
    if (len + 1 >= sizeof(wText)) return;
    int pick = 0;
    char probe[sizeof(wText) + 1];
    for (int i = 0; i < n; i++) {
        snprintf(probe, sizeof(probe), "%s%c", wText, c[i].ch);
        if (any_name_starts_with(&db, probe)) { pick = i; break; }
    }
    wText[len] = c[pick].ch;
    wText[len + 1] = '\0';
    int k = 0;
    for (int i = 0; i < n && k < 3; i++) if (i != pick) lastAlts[k++] = c[i].ch;
    lastAlts[k] = '\0';
}

static void write_done(void)
{
    if (penWait > 0 || ink.count) recognize_now();
    // trim trailing spaces
    size_t len = strlen(wText);
    while (len && wText[len - 1] == ' ') wText[--len] = '\0';
    snprintf(query, sizeof(query), "%s", wText);
    refilter();
    writeOpen = false;
}

static void handle_write_input(u32 down)
{
    size_t len = strlen(wText);
    if (down & KEY_A) { write_done(); return; }
    if (down & KEY_B) { if (len) wText[len - 1] = '\0'; lastAlts[0] = '\0'; hw_clear(&ink); penWait = 0; }
    if (down & KEY_X) { if (len && wText[len - 1] != ' ' && len + 1 < sizeof(wText)) { wText[len] = ' '; wText[len + 1] = '\0'; } lastAlts[0] = '\0'; }
    if (down & KEY_L) { wText[0] = '\0'; lastAlts[0] = '\0'; hw_clear(&ink); penWait = 0; }
}

// Touch while writing: strokes on the page, alternates, buttons.
static void write_touch(bool pressed, bool held, int x, int y)
{
    bool inPad = x >= PAD_X && x < PAD_X + PAD_W && y >= PAD_Y && y < PAD_Y + PAD_H;
    if (pressed) {
        if (inPad) {
            penDown = true;
            penWait = 0;
            hw_begin_stroke(&ink);
            hw_add_point(&ink, x, y);
            return;
        }
        if (y < 26 && x >= 176) { write_done(); return; }
        if (y >= ALTS_Y && y < ALTS_Y + 22 && lastAlts[0] && x >= 34) {
            int j = (x - 34) / 40;
            if ((x - 34) % 40 < 34 && j < (int)strlen(lastAlts)) {
                size_t len = strlen(wText);
                if (len) wText[len - 1] = lastAlts[j];
                lastAlts[0] = '\0';
            }
            return;
        }
        for (int i = 0; i < COUNT(writeButtons); i++)
            if (hit(&writeButtons[i], x, y)) { handle_write_input(writeButtons[i].key); return; }
        return;
    }
    if (held && penDown) {
        if (x < PAD_X) x = PAD_X;
        if (x > PAD_X + PAD_W) x = PAD_X + PAD_W;
        if (y < PAD_Y) y = PAD_Y;
        if (y > PAD_Y + PAD_H) y = PAD_Y + PAD_H;
        int last = ink.count - 1;
        if (last < 0 || fabsf(ink.x[last] - x) + fabsf(ink.y[last] - y) >= 1.5f) hw_add_point(&ink, x, y);
    }
}

// ---- menu ----
static u32 menu_touch(int x, int y)
{
    if (hit(&closeButton, x, y)) return KEY_B;
    if (hit(&deckButton, x, y)) return KEY_R;
    if (y >= 30 && y < 52) return KEY_Y;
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

static u32 art_touch(int x, int y)
{
    if (y < 26) return x >= 176 ? KEY_B : 0;
    if (y >= 30 && y < 30 + ART_ROWS * 28) {
        int i = artScroll + (y - 30) / 28;
        if (i < token_print_count(&db.items[artTi])) {
            if (i == artSel) return KEY_A;
            artSel = i;
        }
        return 0;
    }
    for (int i = 0; i < COUNT(artButtons); i++)
        if (hit(&artButtons[i], x, y)) return artButtons[i].key;
    return 0;
}

static void handle_menu_input(u32 down, u32 rep)
{
    if (down & KEY_B) { menuOpen = false; return; }
    if (down & (KEY_ZR | BTN_DL)) start_or_stop_downloads();
    if (down & KEY_SELECT) toggle_dice();

    if (rep & KEY_DUP)    move_sel(-1);
    if (rep & (KEY_DDOWN | BTN_CDOWN)) move_sel(1);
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
    if (down & KEY_Y) open_write();
    if (down & KEY_X) open_art();
    if (down & KEY_ZL) open_deck_edit();
    if ((down & KEY_L) && query[0]) { query[0] = '\0'; refilter(); }
}

// ---- card view ----
static void end_swipe(void)
{
    swipe.active = false;
    if (!swipe.moved) return;
    int dx = swipe.x - swipe.x0, dy = swipe.y - swipe.y0;
    if (swipe.axis == 'v') {
        if (abs(dy) >= SWIPE_MIN) { if (dy < 0) add_copy(); else down_action(); }
        return;
    }
    bool tap = dx * top_side() > 0;
    float p = fminf(1.0f, fabsf((float)dx) / SWIPE_FULL);
    bool can = tap ? untapped() > 0 : cur.tapped > 0;
    if (abs(dx) < SWIPE_MIN || !can || tapAnim > 0 || deathAnim > 0) {
        if (can) swipeBack = (SwipeBack){ true, tap, p };
        return;
    }
    // finish the slide from where the finger let go (inverse of the ease)
    if (tap) tap_one(); else untap_one();
    if (tapAnim > 0) {
        int f = (int)roundf(TAP_FRAMES * cbrtf(1 - p));
        tapAnim = f < 1 ? 1 : f;
    }
}

static void play_touch(bool pressed, bool held, bool released, int x, int y)
{
    if (pressed) {
        if (y >= BOT_H - STRIP_H) { open_menu(); return; }     // the grey bar
        swipe = (Swipe){ true, false, 0, x, y, x, y };
        swipeBack.on = false;
        return;
    }
    if (!swipe.active) return;
    if (held) {
        swipe.x = x;
        swipe.y = y;
        int dx = x - swipe.x0, dy = y - swipe.y0;
        if (!swipe.moved && dx * dx + dy * dy > 64) {
            swipe.moved = true;
            swipe.axis = abs(dx) >= abs(dy) ? 'h' : 'v';
        }
    }
    if (released) {
        if (swipe.moved) end_swipe();
        else { swipe.active = false; tap_one(); }              // a plain touch taps
    }
}

static void handle_play_input(u32 down, u32 rep)
{
    if (down & KEY_B) { open_menu(); return; }
    if (down & KEY_SELECT) toggle_dice();
    if (!in_play()) return;

    // D-pad, as seen with the console held sideways:
    //   left = tap one, right = untap one, up = add a copy,
    //   down = remove an untapped copy (sacrifice tokens: tap and use one up).
    if (down & KEY_DLEFT) tap_one();
    if (down & KEY_DRIGHT) untap_one();
    if (rep & KEY_DUP) add_copy();
    else if (rep & KEY_DDOWN) down_action();
    if (down & KEY_X) untap_all();
    if (rep & BTN_CDOWN) remove_tapped();          // circle pad down
    if (rep & (KEY_A | KEY_R)) change_counters(+1);     // A (or R): +1/+1 counter
    if (rep & (KEY_Y | KEY_ZR)) change_counters(-1);    // Y (or ZR): remove one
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
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 2);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS * 4);   // dice and ink need room
    C2D_Prepare();
    hidSetRepeatParameters(18, 5);
    sound_init();

    C3D_RenderTarget *top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    C3D_RenderTarget *bot = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    textBuf = C2D_TextBufNew(16384);

    // the token list is built into the app (romfs); an SD card copy is only a
    // fallback, for local builds without one
    bool fromRomfs = tokendb_load(&db, "romfs:/tokens.tsv");
    bool loaded = fromRomfs || tokendb_load(&db, DATA_DIR "tokens.tsv");
    if (!loaded) {
        error_loop(top, bot);
    } else {
        prints_load(&db, fromRomfs ? "romfs:/prints.tsv" : DATA_DIR "prints.tsv");
        art_load(&db, ART_FILE);
        results = malloc(db.count * sizeof(int));
        deckCount = decks_load(&decks, fromRomfs ? "romfs:/decks.tsv" : DATA_DIR "decks.tsv", &db);
        deck_edits_load(decks, deckCount, &db, DECK_EDITS);
        if (socOk) dl_init(&db);
        refilter();
        menuOpen = true; // start by picking a token
        int startHeld = 0;
        int tx = 0, ty = 0;   // last touch position (portrait)

        while (aptMainLoop()) {
            hidScanInput();
            u32 kDown = hidKeysDown(), kHeld = hidKeysHeld(), kUp = hidKeysUp();
            u32 down = remap_pads(kDown);
            u32 rep = remap_pads(hidKeysDownRepeat());

            // START opens the menu (or closes it). Hold it to quit the app.
            if (kHeld & KEY_START) {
                if (++startHeld == 30) show_toast("Keep holding START to quit");
                if (startHeld >= 90) break;
            } else {
                startHeld = 0;
            }
            if (down & KEY_START) {
                if (menuOpen) { menuOpen = false; artOpen = writeOpen = deckEditOpen = false; }
                else open_menu();
                down &= ~(u32)KEY_START;
            }

            // touch
            bool tPressed = kDown & KEY_TOUCH, tHeld = kHeld & KEY_TOUCH, tReleased = kUp & KEY_TOUCH;
            if (tPressed || tHeld) {
                touchPosition tp;
                hidTouchRead(&tp);
                touch_to_portrait(tp, &tx, &ty);
            }
            if (menuOpen && writeOpen) {
                if (tPressed || tHeld) write_touch(tPressed, tHeld, tx, ty);
                if (tReleased && penDown) { penDown = false; penWait = PEN_WAIT; }
                if (penWait > 0 && !penDown && --penWait == 0) recognize_now();
                handle_write_input(down);
            } else if (menuOpen && deckEditOpen) {
                if (tPressed) { u32 k = deck_edit_touch(tx, ty); down |= k; rep |= k; }
                handle_deck_edit_input(down, rep);
            } else if (menuOpen && artOpen) {
                if (tPressed) { u32 k = art_touch(tx, ty); down |= k; rep |= k; }
                handle_art_input(down, rep);
            } else if (menuOpen) {
                if (tPressed) { u32 k = menu_touch(tx, ty); down |= k; rep |= k; }
                handle_menu_input(down, rep);
            } else {
                if (in_play()) play_touch(tPressed, tHeld, tReleased, tx, ty);
                else if (tPressed) open_menu();
                if (!menuOpen) handle_play_input(down, rep);
            }
            if (toastTimer > 0) toastTimer--;
            tick_anim();
            frameNo++;

            C2D_TextBufClear(textBuf);
            C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
            artChecks = 2;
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
    if (prevTexReady) C3D_TexDelete(&prevTex);
    decks_free(decks, deckCount);
    tokendb_free(&db);
    C2D_TextBufDelete(textBuf);
    sound_exit();
    C2D_Fini();
    C3D_Fini();
    gfxExit();
    if (socOk) socExit();
    free(socBuf);
    romfsExit();
    return 0;
}
