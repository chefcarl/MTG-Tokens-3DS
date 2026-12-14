# MTG Tokens for 3DS

A Magic: The Gathering token viewer for the 3DS / New 3DS XL, held sideways like a
book. Pick one token type, and it fills the touch screen like a real card. Keep track
of how many copies you have, tap them (they slide to the top screen), and add +1/+1
or -1/-1 counters.

## Installing

Everything goes through GitHub and FBI. There's nothing to copy to the SD card.

1. Create a new **public** repository on github.com (for example `MTG-Tokens-3ds`).
   It's separate from any other project, so nothing else is affected.
2. Upload everything in this folder ("Add file -> Upload files"). The file
   `.github/workflows/build.yml` must end up inside the `.github/workflows` folder,
   or GitHub won't run the build. (On a Mac, press Cmd+Shift+. in Finder to see the
   hidden `.github` folder.)
3. Open the **Actions** tab and wait for "Build CIA" to finish (a few minutes).
4. Open **Releases**. The newest release shows a QR code. On the 3DS:
   **FBI -> Remote Install -> Scan QR Code**.

The QR code always points to the newest build, so after any change, scanning the same
code installs the update. GitHub also rebuilds every Monday, so new sets' tokens show
up after a rescan.

## Card art

The token list (names, rules text, your decks) is built into the app. The art is
downloaded from Scryfall on the 3DS:

- The first time you show a token, the app downloads its image in the background,
  shrinks it to fit the screen and saves it to `sdmc:/3ds/mtgtokens/img/`. After
  that it loads from the SD card, with or without internet.
- While it downloads, or if there's no internet, the token shows a plain card frame
  with its name, type, rules text and P/T. Everything else works the same.
- **Download art** in the token menu (or ZR) downloads every token in the list at
  once: pick a deck first to get just that deck's tokens. Tap again to stop.
- **Choosing art**: most tokens have several printings. Highlight a token in the
  menu and press X to see them all, with small previews (about 15 KB each, never
  saved). Press A on the one you like: only that art is downloaded, and the app
  remembers your choice (`sdmc:/3ds/mtgtokens/art.tsv`).

Nothing is republished: the GitHub repo holds no card art, and each 3DS fetches the
images straight from Scryfall.

## How to hold it

Hold the console sideways, like a book, with the touch screen on the right (the
console turned counter-clockwise). The D-pad and circle pad are remapped so "up" is
always up from where you're looking.

## Controls

One token type is in play at a time. Choosing a different token in the menu replaces
it (copies, taps and counters start over). Copies stack into a pile: with more than
one, the cards underneath peek out around the top card.

**Card view** (the token fills the touch screen, above the grey bar)

| Button | Action |
|---|---|
| D-pad left, touch the card, or swipe toward the top screen | tap one copy: it slides onto the top screen, turned 45° to the left |
| D-pad right, or swipe back the other way | untap one copy: it slides back |
| D-pad up, or swipe up | add a copy; it's summoned in |
| D-pad down, or swipe down | remove an untapped copy (it dies). Treasure, Clue, Food and other tokens that sacrifice themselves are tapped and used up instead |
| Circle pad down | remove a tapped copy (it dies on the top screen) |
| X | untap everything; the tapped cards slide back together |
| A / Y (or R / ZR) | add / remove a +1/+1 counter (creatures; applies to every copy). A green "+2/+2" box appears above the P/T |
| SELECT | dice on/off: counters become 3D d6s on the card, and a d20 on each screen counts the copies in that pile |
| B or START, or touch the bar under the card | open the token menu |

A short swipe springs back and does nothing. In dice mode the dice take the token's
colors, are true to size (a 16 mm d6 and a 20 mm d20 against a 63 x 88 mm card) and
roll in place whenever their number changes. Dice never overlap, not even mid-roll:
the d20s sit in a row across the top of the card, the d6s in a 2 x 2 grid below
(up to 24 counters shown as dice; the grey bar always has the total). Each d20 counts up to 20 copies; a bigger
pile gets another d20 (23 copies = a 20 and a 3), up to three per screen.

**Token menu**

| Button | Action |
|---|---|
| D-pad up/down | move through the list (left/right pages) |
| A, or tap the selected row | choose that token |
| Y, or tap the search bar | write to search: one capital letter at a time with the stylus on the notebook page. Shows tokens whose name starts with what you wrote. B erases, X adds a space, L clears, A is done |
| X | pick the art for the highlighted token |
| R, or tap the header | filter by deck: All tokens, then each of your decks |
| ZL | add the highlighted token to a deck (or take it out): pick the deck, press A. Saved on the 3DS (`sdmc:/3ds/mtgtokens/deck_edits.tsv`), not in the decklists on GitHub |
| L | clear the search |
| B or START, or the Close button | back to the card |

**Tokens that sacrifice themselves** (Treasure, Clue, Food, Blood, Map, Eldrazi Spawn
and the like) are spotted automatically: any ability whose cost includes "Sacrifice
this ..." counts. Down (or swipe down) taps one and uses it up: it slides to the top
screen, then dies. Left just taps it, like any other token.

**Animations** are inspired by Inscryption: a removed copy darkens to black, shudders,
then shrinks and fades while ash scatters. New copies are summoned in: flecks gather,
then the card grows in from small, overshoots a touch and settles.

**Sound effects** play for adding, tapping, untapping, removing and counters. They
need `sdmc:/3ds/dspfirm.cdc`, which most modded consoles already have (the DSP1 app
makes it). Without it the app works silently.

**To quit**, hold START for about 1.5 seconds (or use the HOME button).

While the menu is open, the top screen shows a large preview of the token you're on.
The token in play is highlighted in the list.

## Decks

The menu's Deck filter shows only the tokens a deck makes. Decklists live in the
`decks` folder (one `.txt` per deck, pasted from Moxfield, Archidekt, Arena and so
on). Add or change one on GitHub, and the next build works out each deck's tokens
from Scryfall. Details in `decks/HOW_TO.md`.

## Files

```
source/main.c          UI, input, drawing
source/tokens.c/.h     loads the token, printing and deck lists, search, art choices
source/dice.c/.h       the 3D d6 and d20 dice
source/hw.c/.h         handwriting recognizer ($P), hw_templates.h = its letters
source/sound.c/.h      sound effects
source/download.c/.h   downloads, converts and saves card art (background thread)
tools/build_tokens.py  builds the token list and deck lists (run by the GitHub build)
tools/serve_cia.py     installs a locally built CIA over Wi-Fi (optional)
tests/test_tokens.c    checks the token loader (run by the GitHub build)
meta/                  HOME menu icon, banner, banner sound, CIA settings
sfx/                   sound effects (packed into the app)
.github/workflows/     the GitHub build
decks/                 your decklists, one .txt per deck
```

## Note on card images

The token art belongs to Wizards of the Coast, and the images and data come from
Scryfall. This is free, unofficial fan content under WotC's Fan Content Policy. The
repo and its releases contain no card art; each 3DS downloads images from Scryfall
for its own use. Don't charge for the app.
