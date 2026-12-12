#include "tokens.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NUM_FIELDS 9

static char *lower_dup3(const char *a, const char *b, const char *c)
{
    size_t la = strlen(a), lb = strlen(b), lc = strlen(c);
    char *s = malloc(la + lb + lc + 3);
    if (!s) return NULL;
    char *p = s;
    for (size_t i = 0; i < la; i++) *p++ = (char)tolower((unsigned char)a[i]);
    *p++ = ' ';
    for (size_t i = 0; i < lb; i++) *p++ = (char)tolower((unsigned char)b[i]);
    *p++ = ' ';
    for (size_t i = 0; i < lc; i++) *p++ = (char)tolower((unsigned char)c[i]);
    *p = '\0';
    return s;
}

// Case-insensitive search for `needle` in the first `len` chars of `s`.
static bool contains_ci(const char *s, size_t len, const char *needle)
{
    size_t n = strlen(needle);
    if (!n || n > len) return false;
    for (size_t i = 0; i + n <= len; i++) {
        size_t j = 0;
        while (j < n && tolower((unsigned char)s[i + j]) == tolower((unsigned char)needle[j])) j++;
        if (j == n) return true;
    }
    return false;
}

// True if one of the token's abilities sacrifices the token itself as part of
// its cost: the part of a line before ':' says "Sacrifice this ..." (current
// Oracle wording) or "Sacrifice <its name>" (older wording).
// Matches Treasure, Clue, Food, Blood, Map, Eldrazi Spawn and similar.
static bool sacrifices_itself(const char *name, const char *text)
{
    char byName[96];
    snprintf(byName, sizeof(byName), "Sacrifice %s", name);
    const char *line = text;
    while (*line) {
        const char *end = strchr(line, '\n');
        size_t len = end ? (size_t)(end - line) : strlen(line);
        const char *colon = memchr(line, ':', len);
        if (colon) {
            size_t costLen = (size_t)(colon - line);
            if (contains_ci(line, costLen, "Sacrifice this") ||
                contains_ci(line, costLen, byName))
                return true;
        }
        if (!end) break;
        line = end + 1;
    }
    return false;
}

// Turns the two characters "\n" into a real newline, in place.
static void unescape(char *s)
{
    char *w = s;
    for (char *r = s; *r; r++) {
        if (r[0] == '\\' && r[1] == 'n') { *w++ = '\n'; r++; }
        else *w++ = *r;
    }
    *w = '\0';
}

bool tokendb_load(TokenDB *db, const char *path)
{
    memset(db, 0, sizeof(*db));
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size <= 0) { fclose(f); return false; }

    db->data = malloc(size + 1);
    if (!db->data) { fclose(f); return false; }
    if (fread(db->data, 1, size, f) != (size_t)size) {
        fclose(f); free(db->data); db->data = NULL; return false;
    }
    fclose(f);
    db->data[size] = '\0';

    int lines = 0;
    for (long i = 0; i < size; i++) if (db->data[i] == '\n') lines++;
    db->items = calloc(lines + 1, sizeof(Token));
    if (!db->items) { free(db->data); db->data = NULL; return false; }

    char *line = db->data;
    bool first = true;
    while (line && *line) {
        char *next = strchr(line, '\n');
        if (next) *next++ = '\0';
        size_t len = strlen(line);
        if (len && line[len - 1] == '\r') line[len - 1] = '\0';

        if (first) {
            first = false;
            if (strncmp(line, "#MTGTOKENS\t2", 12) != 0) { tokendb_free(db); return false; }
            line = next;
            continue;
        }
        if (!*line) { line = next; continue; }

        char *field[NUM_FIELDS] = {0};
        int n = 0;
        char *p = line;
        while (n < NUM_FIELDS) {
            field[n++] = p;
            char *tab = (n < NUM_FIELDS) ? strchr(p, '\t') : NULL;
            if (!tab) break;
            *tab = '\0';
            p = tab + 1;
        }
        if (n == NUM_FIELDS) {
            Token *t = &db->items[db->count++];
            t->id = atoi(field[0]);
            t->name = field[1];
            t->type = field[2];
            t->pt = field[3];
            t->colors = field[4];
            t->set = field[5];
            t->key = field[6];
            t->url = field[7];
            unescape(field[8]);
            t->text = field[8];
            t->hay = lower_dup3(t->name, t->type, t->text);
            t->sacOnUse = sacrifices_itself(t->name, t->text);
        }
        line = next;
    }
    return db->count > 0;
}

void tokendb_free(TokenDB *db)
{
    if (db->items) {
        for (int i = 0; i < db->count; i++) free(db->items[i].hay);
        free(db->items);
    }
    free(db->data);
    memset(db, 0, sizeof(*db));
}

static bool color_ok(const Token *t, int cf)
{
    const char *c = t->colors;
    switch (cf) {
    case CF_W: return strchr(c, 'W') != NULL;
    case CF_U: return strchr(c, 'U') != NULL;
    case CF_B: return strchr(c, 'B') != NULL;
    case CF_R: return strchr(c, 'R') != NULL;
    case CF_G: return strchr(c, 'G') != NULL;
    case CF_COLORLESS: return strcmp(c, "C") == 0;
    case CF_MULTI: return strlen(c) >= 2;
    default: return true;
    }
}

bool token_matches(const Token *t, const char *query, int colorFilter)
{
    if (!color_ok(t, colorFilter)) return false;
    if (!query || !*query || !t->hay) return true;

    char word[64];
    const char *q = query;
    while (*q) {
        while (*q == ' ') q++;
        int n = 0;
        while (*q && *q != ' ' && n < (int)sizeof(word) - 1)
            word[n++] = (char)tolower((unsigned char)*q++);
        while (*q && *q != ' ') q++;
        word[n] = '\0';
        if (n && !strstr(t->hay, word)) return false;
    }
    return true;
}

const char *color_filter_name(int cf)
{
    static const char *names[CF_COUNT] = {
        "All", "White", "Blue", "Black", "Red", "Green", "Colorless", "Multi"
    };
    return (cf >= 0 && cf < CF_COUNT) ? names[cf] : "?";
}

// ---------------------------------------------------------------------------
// Decks: "#MTGDECKS\t1", then one line per deck: name<TAB>id,id,id
// (ids are the 4-digit token numbers from tokens.tsv)
// ---------------------------------------------------------------------------
static int index_of_id(const TokenDB *db, int id)
{
    if (id >= 1 && id <= db->count && db->items[id - 1].id == id) return id - 1;
    for (int i = 0; i < db->count; i++) if (db->items[i].id == id) return i;
    return -1;
}

int decks_load(Deck **out, const char *path, const TokenDB *db)
{
    *out = NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;

    char line[4096];
    int count = 0, cap = 0;
    Deck *decks = NULL;
    bool first = true;
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (first) {
            first = false;
            if (strncmp(line, "#MTGDECKS", 9) != 0) break;
            continue;
        }
        char *tab = strchr(line, '\t');
        if (!tab || tab == line) continue;
        *tab = '\0';

        if (count == cap) {
            cap = cap ? cap * 2 : 8;
            Deck *grown = realloc(decks, cap * sizeof(Deck));
            if (!grown) break;
            decks = grown;
        }
        Deck *d = &decks[count];
        snprintf(d->name, sizeof(d->name), "%.47s", line);
        d->count = 0;

        int n = 1;
        for (char *p = tab + 1; *p; p++) if (*p == ',') n++;
        d->tokens = malloc(n * sizeof(int));
        if (!d->tokens) break;
        for (char *p = tab + 1; *p; ) {
            int idx = index_of_id(db, atoi(p));
            if (idx >= 0) d->tokens[d->count++] = idx;
            char *comma = strchr(p, ',');
            if (!comma) break;
            p = comma + 1;
        }
        count++;
    }
    fclose(f);
    *out = decks;
    return count;
}

void decks_free(Deck *decks, int count)
{
    for (int i = 0; i < count; i++) free(decks[i].tokens);
    free(decks);
}

bool deck_has(const Deck *d, int tokenIdx)
{
    for (int i = 0; i < d->count; i++) if (d->tokens[i] == tokenIdx) return true;
    return false;
}
