# Decks for the Deck filter

Put one decklist per `.txt` file in this folder. The file name is the deck name
shown in the app, so `Krenko Goblins.txt` shows up as "Krenko Goblins".

Upload the file to the `decks` folder of your GitHub repo. The next build asks
Scryfall which tokens each card makes and builds the deck into the app; rescan the
QR code in FBI to get it. The build log (Actions tab, "Build the token list" step)
lists each deck's tokens and which cards make them, so you can check the result.

## Format

Paste a list straight from Moxfield, Archidekt, MTG Arena or most other sites:

```
Commander
1 Krenko, Mob Boss (DDT) 52
Deck
1 Goblin Instigator
1x Dockside Extortionist
```

- Counts (`1`, `1x`), set codes like `(DDT) 52`, foil markers like `*F*`, and
  headings like `Deck`, `Sideboard` or `Commander` are all fine.
- Lines starting with `#` or `//` are ignored.

## Adding a token by hand

If a card makes a token that Scryfall doesn't link to it, add a line like:

```
token: Treasure
token: Spirit 1/1 W
```

You can add a P/T and colors (W U B R G, or C for colorless) to pick one version
when several tokens share a name.
