#pragma once
#include <stdbool.h>

// One token from tokens.tsv. All strings point into TokenDB.data.
typedef struct {
    int id;          // position in tokens.tsv (1-based)
    const char *name;
    const char *type;
    const char *pt;      // "2/2", "*/*" or "" for non-creatures
    const char *colors;  // "W", "UB", "C" (colorless) ...
    const char *set;
    const char *text;    // rules text, real newlines
    const char *key;     // image file name on the SD card (img/<key>.tex)
    const char *url;     // Scryfall image address, downloaded the first time it's shown
    char *hay;           // lowercase name+type+text, for searching
    bool sacOnUse;       // has an ability whose cost sacrifices it (Treasure, Clue, Food...)
} Token;

typedef struct {
    Token *items;
    int count;
    char *data;      // whole file, fields are split in place
} TokenDB;

enum {
    CF_ALL, CF_W, CF_U, CF_B, CF_R, CF_G, CF_COLORLESS, CF_MULTI, CF_COUNT
};

// A deck: its name and the db.items indexes of the tokens it makes.
typedef struct {
    char name[48];
    int *tokens;
    int count;
} Deck;

bool tokendb_load(TokenDB *db, const char *path);
// Loads decks.tsv (written by build_tokens.py). Returns the number of decks.
int decks_load(Deck **out, const char *path, const TokenDB *db);
void decks_free(Deck *decks, int count);
bool deck_has(const Deck *d, int tokenIdx);
void tokendb_free(TokenDB *db);

// query: space separated words, all must appear (case-insensitive).
bool token_matches(const Token *t, const char *query, int colorFilter);
const char *color_filter_name(int cf);
