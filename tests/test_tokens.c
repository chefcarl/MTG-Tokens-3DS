// Checks tokens.c on a PC: loading tokens.tsv, prints.tsv and decks.tsv, the
// name search, art choices and the "sacrifices itself" detection.
// Run by the GitHub build.
#include "tokens.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main(void)
{
    FILE *f = fopen("/tmp/t_tokens.tsv", "w");
    fputs("#MTGTOKENS\t2\n"
          "0001\tGoblin\tToken Creature \xE2\x80\x94 Goblin\t1/1\tR\tM19\tk1\thttps://cards.scryfall.io/x.jpg\t\n"
          "0002\tSpirit\tToken Creature \xE2\x80\x94 Spirit\t1/1\tWB\tRNA\tk1\thttps://cards.scryfall.io/x.jpg\tFlying\n"
          "0003\tTreasure\tToken Artifact \xE2\x80\x94 Treasure\t\tC\tXLN\tk1\thttps://cards.scryfall.io/x.jpg\t{T}, Sacrifice this artifact: Add one mana of any color.\n"
          "0004\tClue\tToken Artifact \xE2\x80\x94 Clue\t\tC\tMKM\tk4\t\t{2}, Sacrifice this artifact: Draw a card.\n"
          "0005\tDevil\tToken Creature \xE2\x80\x94 Devil\t1/1\tR\tSOI\tk1\thttps://cards.scryfall.io/x.jpg\tWhen this creature dies, it deals 1 damage to any target.\n"
          "0006\tHuman\tToken Creature \xE2\x80\x94 Human\t1/1\tW\tMID\tk1\thttps://cards.scryfall.io/x.jpg\tLine one\\nSacrifice this creature: Draw.\n",
          f);
    fclose(f);
    f = fopen("/tmp/t_decks.tsv", "w");
    fputs("#MTGDECKS\t1\nGoblins\t1,3\nEmpty\t\n", f);
    fclose(f);

    TokenDB db;
    CHECK(tokendb_load(&db, "/tmp/t_tokens.tsv"));
    CHECK(db.count == 6);
    CHECK(strcmp(db.items[1].name, "Spirit") == 0);
    CHECK(strcmp(db.items[0].key, "k1") == 0 && strcmp(db.items[3].key, "k4") == 0);
    CHECK(strncmp(db.items[0].url, "https://", 8) == 0 && db.items[3].url[0] == '\0');
    CHECK(strchr(db.items[5].text, '\n') != NULL);          // "\n" became a newline

    CHECK(!db.items[0].sacOnUse);                           // Goblin
    CHECK(db.items[2].sacOnUse);                            // Treasure
    CHECK(db.items[3].sacOnUse);                            // Clue
    CHECK(!db.items[4].sacOnUse);                           // Devil ("dies" is not a cost)
    CHECK(db.items[5].sacOnUse);                            // cost on the second line

    // search: the name must START with what was written
    CHECK(token_matches(&db.items[0], "G"));                // Goblin
    CHECK(token_matches(&db.items[0], "gob"));
    CHECK(!token_matches(&db.items[2], "G"));               // Treasure has no leading G
    CHECK(!token_matches(&db.items[1], "fly"));             // rules text isn't searched
    CHECK(token_matches(&db.items[1], ""));                 // empty search: everything
    CHECK(token_matches(&db.items[1], " spi"));             // leading spaces ignored
    CHECK(!token_matches(&db.items[1], "spirits"));
    CHECK(any_name_starts_with(&db, "tre") && !any_name_starts_with(&db, "trx"));

    // printings and art choices
    f = fopen("/tmp/t_prints.tsv", "w");
    fputs("#MTGPRINTS\t1\n"
          "0001\tM19\t2018\tKev Walker\tk1\thttps://a/1.jpg\n"
          "0001\tDOM\t2022\tSomeone\tk1b\thttps://a/2.jpg\n"
          "0003\tXLN\t2017\tArt Ist\tk1\thttps://a/3.jpg\n", f);
    fclose(f);
    CHECK(prints_load(&db, "/tmp/t_prints.tsv"));
    CHECK(token_print_count(&db.items[0]) == 2 && token_print_count(&db.items[1]) == 1);
    CHECK(strcmp(token_print(&db, &db.items[0], 1)->artist, "Someone") == 0);
    token_set_art(&db, 0, 1);
    CHECK(strcmp(db.items[0].key, "k1b") == 0 && strcmp(db.items[0].set, "DOM") == 0);
    remove("/tmp/t_art.tsv");
    CHECK(art_save(&db, "/tmp/t_art.tsv"));
    token_set_art(&db, 0, 0);
    CHECK(strcmp(db.items[0].key, "k1") == 0);
    art_load(&db, "/tmp/t_art.tsv");                        // the saved choice comes back
    CHECK(db.items[0].art == 1 && strcmp(db.items[0].key, "k1b") == 0);

    // deck edits made on the 3DS
    {
        f = fopen("/tmp/t_decks2.tsv", "w");
        fputs("#MTGDECKS\t1\nMine\t1\nOther\t2,3\n", f);
        fclose(f);
        Deck *dk;
        int n = decks_load(&dk, "/tmp/t_decks2.tsv", &db);
        CHECK(n == 2 && deck_has(&dk[0], 0) && !deck_has(&dk[0], 2));
        CHECK(deck_toggle(&dk[0], 2) && deck_has(&dk[0], 2));     // add Treasure
        CHECK(!deck_toggle(&dk[1], 1) && !deck_has(&dk[1], 1));   // take Spirit out
        remove("/tmp/t_edits.tsv");
        CHECK(deck_edits_save(dk, n, &db, "/tmp/t_edits.tsv"));
        decks_free(dk, n);
        n = decks_load(&dk, "/tmp/t_decks2.tsv", &db);
        CHECK(!deck_has(&dk[0], 2) && deck_has(&dk[1], 1));       // fresh from the build
        deck_edits_load(dk, n, &db, "/tmp/t_edits.tsv");
        CHECK(deck_has(&dk[0], 2) && !deck_has(&dk[1], 1) && deck_has(&dk[1], 2));
        decks_free(dk, n);
    }

    Deck *decks;
    int n = decks_load(&decks, "/tmp/t_decks.tsv", &db);
    CHECK(n == 2 && decks[1].count == 0);                   // a deck with no tokens still loads
    CHECK(n >= 1 && strcmp(decks[0].name, "Goblins") == 0);
    CHECK(n >= 1 && decks[0].count == 2);
    CHECK(n >= 1 && deck_has(&decks[0], 0) && deck_has(&decks[0], 2) && !deck_has(&decks[0], 1));
    decks_free(decks, n);
    tokendb_free(&db);

    if (fails) { printf("%d check(s) failed\n", fails); return 1; }
    printf("all token tests passed\n");
    return 0;
}
