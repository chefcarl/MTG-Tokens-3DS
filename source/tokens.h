#pragma once
#include <stdbool.h>

// One printing (art) of a token, from prints.tsv.
typedef struct {
    const char *set;     // "M19"
    const char *year;    // "2018"
    const char *artist;
    const char *key;     // image file name on the SD card (img/<key>.tex)
    const char *url;     // Scryfall "normal" image address
} Print;

// One token from tokens.tsv. All strings point into the loaded files.
typedef struct {
    int id;          // position in tokens.tsv (1-based)
    const char *name;
    const char *type;
    const char *pt;      // "2/2", "*/*" or "" for non-creatures
    const char *colors;  // "W", "UB", "C" (colorless) ...
    const char *set;
    const char *text;    // rules text, real newlines
    const char *key;     // the art in use: image file name on the SD card
    const char *url;     // the art in use: Scryfall image address
    int printFirst;      // its printings in TokenDB.prints (count 0 = only the default)
    int printCount;
    int art;             // which printing is in use (index into its printings)
    bool sacOnUse;       // has an ability whose cost sacrifices it (Treasure, Clue, Food...)
} Token;

typedef struct {
    Token *items;
    int count;
    char *data;          // tokens.tsv, fields are split in place
    Print *prints;
    int printTotal;
    char *printData;     // prints.tsv
} TokenDB;

// A deck: its name and the db.items indexes of the tokens it makes.
typedef struct {
    char name[48];
    int *tokens;
    int count;
    int cap;
    int *orig;           // as built (decks.tsv), to save only your changes
    int origCount;
} Deck;

bool tokendb_load(TokenDB *db, const char *path);
// prints.tsv (optional): every printing of each token, for the art picker.
bool prints_load(TokenDB *db, const char *path);
// The art chosen for each token, kept on the SD card between sessions.
void art_load(TokenDB *db, const char *path);
bool art_save(const TokenDB *db, const char *path);
// Switches token idx to printing p (updates its key/url).
void token_set_art(TokenDB *db, int idx, int p);
// Printing p of token t (p = 0 is the default art).
const Print *token_print(const TokenDB *db, const Token *t, int p);
int token_print_count(const Token *t);

// Loads decks.tsv (written by build_tokens.py). Returns the number of decks.
int decks_load(Deck **out, const char *path, const TokenDB *db);
void decks_free(Deck *decks, int count);
bool deck_has(const Deck *d, int tokenIdx);
// Adds the token to the deck, or takes it out if it's already there.
// Returns true if it's in the deck afterwards.
bool deck_toggle(Deck *d, int tokenIdx);
// Your additions/removals, kept on the SD card ("+"/"-", deck name, token).
void deck_edits_load(Deck *decks, int count, const TokenDB *db, const char *path);
bool deck_edits_save(const Deck *decks, int count, const TokenDB *db, const char *path);
void tokendb_free(TokenDB *db);

// Search rule: the token's name starts with the query (case-insensitive).
// Spaces count, so "ELF K" finds Elf Knight but not Elf Warrior.
bool token_matches(const Token *t, const char *query);
// Is `prefix` the start of any token's name? (handwriting uses it to pick letters)
bool any_name_starts_with(const TokenDB *db, const char *prefix);
