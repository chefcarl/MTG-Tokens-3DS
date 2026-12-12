#pragma once
// Background downloading of token art from Scryfall.
//
// A worker thread downloads a token's JPEG, decodes it, shrinks it to fit the
// card size, rearranges it into the 3DS texture layout and saves it as
// sdmc:/3ds/mtgtokens/img/<key>.tex. The main loop just loads that file.

#include <stdbool.h>
#include <stddef.h>
#include "tokens.h"

#define IMG_DIR       "sdmc:/3ds/mtgtokens/img"
#define CARD_PX_W     230      // card size in the texture (fills the bottom screen)
#define CARD_PX_H     320
#define TEX_PX_W      256      // texture size (power of two)
#define TEX_PX_H      512
// .tex file: 4-byte header (u16 width, u16 height of the card), then the top
// 320 rows of the texture in tiled RGB565.
#define TEX_HEADER    4
#define TEX_DATA_SIZE (TEX_PX_W * CARD_PX_H * 2)

bool dl_init(const TokenDB *db);
void dl_exit(void);

void dl_image_path(const Token *t, char *out, size_t n);
void dl_key_path(const char *key, char *out, size_t n);   // img/<key>.tex for any printing
bool dl_key_saved(const char *key);                         // that file is on the SD card

// Forget what's known about a token's image (after its art was changed).
void dl_forget(int tokenIdx);

// The token on screen: downloaded first. Ignored if it failed in the last 15 s.
void dl_want(int tokenIdx);
// Downloads a list in the background (replaces any list still running).
void dl_queue(const int *tokenIdx, int count);
void dl_cancel_queue(void);
// Progress of the list: done / total (total 0 = no list running).
void dl_progress(int *done, int *total);

bool dl_busy_with(int tokenIdx);   // downloading or about to
// Returns a token whose image just finished (successfully or not), or -1.
int dl_take_finished(void);

// Small previews for the art picker: Scryfall's "small" image (about 15 KB),
// kept in memory only, never saved. One at a time; a new request replaces the old.
#define PREV_TEX 256            // preview texture is 256x256 RGB565, tiled
void dl_preview(const char *normalUrl, int tag);
// 1: ready (copied into tiled, a PREV_TEX x PREV_TEX buffer; *w,*h set), -1: failed,
// 0: not yet (or a different tag).
int dl_preview_take(int tag, unsigned short *tiled, int *w, int *h);
