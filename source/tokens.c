#include "tokens.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NUM_FIELDS 9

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
            t->printFirst = -1;
            t->printCount = 0;
            t->art = 0;
            t->sacOnUse = sacrifices_itself(t->name, t->text);
        }
        line = next;
    }
    return db->count > 0;
}

void tokendb_free(TokenDB *db)
{
    if (db->items) {
        free(db->items);
    }
    free(db->data);
    free(db->prints);
    free(db->printData);
    memset(db, 0, sizeof(*db));
}

// Search rule: the name starts with the query (case-insensitive, leading spaces ignored).
static bool starts_with_ci(const char *s, const char *prefix)
{
    while (*prefix) {
        if (!*s || tolower((unsigned char)*s) != tolower((unsigned char)*prefix)) return false;
        s++; prefix++;
    }
    return true;
}

bool token_matches(const Token *t, const char *query)
{
    if (!query) return true;
    while (*query == ' ') query++;
    return starts_with_ci(t->name, query);
}

bool any_name_starts_with(const TokenDB *db, const char *prefix)
{
    for (int i = 0; i < db->count; i++)
        if (starts_with_ci(db->items[i].name, prefix)) return true;
    return false;
}

// ---------------------------------------------------------------------------
// Printings: "#MTGPRINTS\t1", then token_id set year artist key url, one per line.
// A token's printings are next to each other; the first is its default art.
// ---------------------------------------------------------------------------
static int index_of_id(const TokenDB *db, int id);

static char *read_all(const char *path, long *sizeOut)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *data = size > 0 ? malloc(size + 1) : NULL;
    if (data && fread(data, 1, size, f) != (size_t)size) { free(data); data = NULL; }
    fclose(f);
    if (data) data[size] = '\0';
    *sizeOut = size;
    return data;
}

bool prints_load(TokenDB *db, const char *path)
{
    long size;
    char *data = read_all(path, &size);
    if (!data) return false;
    if (strncmp(data, "#MTGPRINTS\t1", 12) != 0) { free(data); return false; }
    int lines = 0;
    for (long i = 0; i < size; i++) if (data[i] == '\n') lines++;
    Print *prints = calloc(lines + 1, sizeof(Print));
    if (!prints) { free(data); return false; }

    int n = 0;
    char *line = strchr(data, '\n');
    if (line) line++;
    while (line && *line) {
        char *next = strchr(line, '\n');
        if (next) *next++ = '\0';
        size_t len = strlen(line);
        if (len && line[len - 1] == '\r') line[len - 1] = '\0';
        char *f[6];
        int k = 0;
        char *p = line;
        while (k < 6) {
            f[k++] = p;
            char *tab = k < 6 ? strchr(p, '\t') : NULL;
            if (!tab) break;
            *tab = '\0';
            p = tab + 1;
        }
        if (k == 6) {
            int idx = index_of_id(db, atoi(f[0]));
            if (idx >= 0) {
                Token *t = &db->items[idx];
                if (t->printFirst < 0) t->printFirst = n;
                // printings of one token are contiguous; ignore strays
                if (t->printFirst + t->printCount == n) {
                    prints[n] = (Print){ f[1], f[2], f[3], f[4], f[5] };
                    t->printCount++;
                    n++;
                }
            }
        }
        line = next;
    }
    db->prints = prints;
    db->printTotal = n;
    db->printData = data;
    return n > 0;
}

int token_print_count(const Token *t) { return t->printCount > 0 ? t->printCount : 1; }

const Print *token_print(const TokenDB *db, const Token *t, int p)
{
    static Print fallback;
    if (t->printCount > 0 && p >= 0 && p < t->printCount) return &db->prints[t->printFirst + p];
    // no prints.tsv: just the default art
    fallback = (Print){ t->set, "", "", t->key, t->url };
    return &fallback;
}

void token_set_art(TokenDB *db, int idx, int p)
{
    Token *t = &db->items[idx];
    if (t->printCount <= 0 || p < 0 || p >= t->printCount) return;
    const Print *pr = &db->prints[t->printFirst + p];
    t->art = p;
    t->key = pr->key;
    t->url = pr->url;
    t->set = pr->set;
}

// art.tsv on the SD card: "name|type|pt|colors<TAB>image_key" for each token
// whose art was changed. Names are used (not ids) so choices survive updates.
static void identity(const Token *t, char *out, size_t n)
{
    snprintf(out, n, "%s|%s|%s|%s", t->name, t->type, t->pt, t->colors);
}

void art_load(TokenDB *db, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return;
    char line[512], id[400];
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        char *tab = strrchr(line, '\t');
        if (!tab) continue;
        *tab = '\0';
        const char *key = tab + 1;
        for (int i = 0; i < db->count; i++) {
            Token *t = &db->items[i];
            identity(t, id, sizeof(id));
            if (strcmp(id, line) != 0) continue;
            for (int p = 0; p < t->printCount; p++)
                if (strcmp(db->prints[t->printFirst + p].key, key) == 0) { token_set_art(db, i, p); break; }
            break;
        }
    }
    fclose(f);
}

bool art_save(const TokenDB *db, const char *path)
{
    char tmp[200];
    snprintf(tmp, sizeof(tmp), "%s.part", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    char id[400];
    for (int i = 0; i < db->count; i++) {
        const Token *t = &db->items[i];
        if (t->art <= 0) continue;
        identity(t, id, sizeof(id));
        fprintf(f, "%s\t%s\n", id, t->key);
    }
    bool ok = fclose(f) == 0;
    if (ok) { remove(path); ok = rename(tmp, path) == 0; }
    return ok;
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
        d->orig = malloc(n * sizeof(int));
        d->cap = n;
        if (!d->tokens || !d->orig) { free(d->tokens); free(d->orig); break; }
        for (char *p = tab + 1; *p; ) {
            int idx = index_of_id(db, atoi(p));
            if (idx >= 0 && !deck_has(d, idx)) d->tokens[d->count++] = idx;
            char *comma = strchr(p, ',');
            if (!comma) break;
            p = comma + 1;
        }
        memcpy(d->orig, d->tokens, d->count * sizeof(int));
        d->origCount = d->count;
        count++;
    }
    fclose(f);
    *out = decks;
    return count;
}

void decks_free(Deck *decks, int count)
{
    for (int i = 0; i < count; i++) { free(decks[i].tokens); free(decks[i].orig); }
    free(decks);
}

bool deck_has(const Deck *d, int tokenIdx)
{
    for (int i = 0; i < d->count; i++) if (d->tokens[i] == tokenIdx) return true;
    return false;
}

static bool list_has(const int *a, int n, int v)
{
    for (int i = 0; i < n; i++) if (a[i] == v) return true;
    return false;
}

static bool deck_add(Deck *d, int idx)
{
    if (deck_has(d, idx)) return true;
    if (d->count == d->cap) {
        int cap = d->cap ? d->cap * 2 : 8;
        int *grown = realloc(d->tokens, cap * sizeof(int));
        if (!grown) return false;
        d->tokens = grown;
        d->cap = cap;
    }
    d->tokens[d->count++] = idx;
    return true;
}

static void deck_remove(Deck *d, int idx)
{
    for (int i = 0; i < d->count; i++)
        if (d->tokens[i] == idx) { memmove(&d->tokens[i], &d->tokens[i + 1], (d->count - i - 1) * sizeof(int)); d->count--; return; }
}

bool deck_toggle(Deck *d, int idx)
{
    if (deck_has(d, idx)) { deck_remove(d, idx); return false; }
    return deck_add(d, idx);
}

// deck_edits.tsv: "+" or "-", deck name, token identity (name|type|pt|colors).
// Names are used (not ids) so edits survive app updates.
void deck_edits_load(Deck *decks, int count, const TokenDB *db, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return;
    char line[512], id[400];
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if ((line[0] != '+' && line[0] != '-') || line[1] != '\t') continue;
        char *name = line + 2, *tab = strchr(name, '\t');
        if (!tab) continue;
        *tab = '\0';
        const char *who = tab + 1;
        Deck *d = NULL;
        for (int i = 0; i < count; i++) if (strcmp(decks[i].name, name) == 0) { d = &decks[i]; break; }
        if (!d) continue;
        for (int i = 0; i < db->count; i++) {
            identity(&db->items[i], id, sizeof(id));
            if (strcmp(id, who) != 0) continue;
            if (line[0] == '+') deck_add(d, i); else deck_remove(d, i);
            break;
        }
    }
    fclose(f);
}

bool deck_edits_save(const Deck *decks, int count, const TokenDB *db, const char *path)
{
    char tmp[200], id[400];
    snprintf(tmp, sizeof(tmp), "%s.part", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    for (int k = 0; k < count; k++) {
        const Deck *d = &decks[k];
        for (int i = 0; i < d->count; i++)
            if (!list_has(d->orig, d->origCount, d->tokens[i])) {
                identity(&db->items[d->tokens[i]], id, sizeof(id));
                fprintf(f, "+\t%s\t%s\n", d->name, id);
            }
        for (int i = 0; i < d->origCount; i++)
            if (!list_has(d->tokens, d->count, d->orig[i])) {
                identity(&db->items[d->orig[i]], id, sizeof(id));
                fprintf(f, "-\t%s\t%s\n", d->name, id);
            }
    }
    bool ok = fclose(f) == 0;
    if (ok) { remove(path); ok = rename(tmp, path) == 0; }
    return ok;
}
