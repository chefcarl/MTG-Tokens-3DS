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

Nothing is republished: the GitHub repo holds no card art, and each 3DS fetches the
images straight from Scryfall.

## How to hold it

Hold the console sideways, like a book. By default the touch screen is on the
right (the console turned counter-clockwise). Press SELECT in card view, or use
**Flip screens** in the menu, to put the touch screen on the left. The D-pad is
remapped so "up" is always up from where you're looking.

## Controls

One token type is in play at a time. Choosing a different token in the menu replaces
it (copies, taps and counters start over).

**Card view** (the token fills the touch screen)

| Button | Action |
|---|---|
| D-pad left (or A, or touch the card) | tap one copy: it slides onto the top screen, full size, turned 45° to the left. Tokens that sacrifice themselves (see below) are used up instead |
| D-pad right (or Y) | untap one copy: it slides back from the top screen and straightens out |
| D-pad up | add a copy to the untapped pile; it's summoned in (see below) |
| D-pad down | remove a copy from the untapped pile |
| X | untap everything; the tapped cards slide back together |
| ZR / ZL (New 3DS) | add a +1/+1 / -1/-1 counter (applies to every copy) |
| B or START, or touch the bar under the card | open the token menu |
| SELECT | flip screens for left-handed play |

**Token menu**

| Button | Action |
|---|---|
| D-pad up/down | move through the list (left/right pages) |
| A, or tap the selected row | choose that token |
| Y, or tap the search bar | search by name, type or rules text, e.g. `goblin`, `spirit flying` |
| X | cycle the color filter: All, White, Blue, Black, Red, Green, Colorless, Multi |
| R, or tap the header | filter by deck: All tokens, then each of your decks |
| L | clear the search and color filter |
| B or START, or the Close button | back to the card |

**Tokens that sacrifice themselves** (Treasure, Clue, Food, Blood, Map, Eldrazi Spawn
and the like) are spotted automatically: any ability whose cost includes "Sacrifice
this ..." counts. Tapping one slides it to the top screen like any other tap, then it
dies: a white flash and a shudder, then it shrinks and fades while flecks scatter
(inspired by Inscryption's card deaths). One copy is removed. At 0 copies the token
stays chosen and the bottom screen says "None left"; press Up to add more.

**New copies are summoned in**, whether you press Up or pick a token from the menu:
flecks gather in from around the card, then it grows in from small and washed-out
white, overshoots a touch and settles with a small jolt. It's the death animation
played backwards.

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
source/tokens.c/.h     loads the token and deck lists, search
source/download.c/.h   downloads, converts and saves card art (background thread)
tools/build_tokens.py  builds the token list and deck lists (run by the GitHub build)
tools/serve_cia.py     installs a locally built CIA over Wi-Fi (optional)
tests/test_tokens.c    checks the token loader (run by the GitHub build)
meta/                  HOME menu icon, banner, banner sound, CIA settings
.github/workflows/     the GitHub build
decks/                 your decklists, one .txt per deck
```

## Note on card images

The token art belongs to Wizards of the Coast, and the images and data come from
Scryfall. This is free, unofficial fan content under WotC's Fan Content Policy. The
repo and its releases contain no card art; each 3DS downloads images from Scryfall
for its own use. Don't charge for the app.
