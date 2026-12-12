// Checks tokens.c on a PC: loading tokens.tsv and decks.tsv, search, color
// filters and the "sacrifices itself" detection. Run by the GitHub build.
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

    CHECK(token_matches(&db.items[1], "spirit fly", CF_ALL));
    CHECK(!token_matches(&db.items[0], "flying", CF_ALL));
    CHECK(token_matches(&db.items[1], "", CF_MULTI));
    CHECK(token_matches(&db.items[1], "", CF_B));
    CHECK(token_matches(&db.items[2], "", CF_COLORLESS));
    CHECK(!token_matches(&db.items[0], "", CF_COLORLESS));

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
