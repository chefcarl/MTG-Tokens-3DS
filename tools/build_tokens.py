#!/usr/bin/env python3
"""
build_tokens.py - builds the token list and deck lists for the MTG Tokens 3DS app.

The GitHub build runs this and packs the result into the app, so you normally
never run it yourself. What it does:
  1. Pulls every Magic token printing from Scryfall (search API, paginated).
  2. Keeps real tokens (layout "token" / "double_faced_token"), splits
     double-faced tokens into one entry per face, and removes duplicate
     reprints (same name, type, P/T, colors and rules text).
  3. Writes tokens.tsv: names, types, rules text and each token's Scryfall
     image address. No images are downloaded here: the 3DS app fetches each
     token's art from Scryfall itself the first time it's shown.
     Also writes prints.tsv: every printing of each token (set, year, artist,
     image address), for the app's art picker.
  4. For each decklist in the decks folder, asks Scryfall which tokens its
     cards make, and writes decks.tsv for the app's Deck filter.
  5. Copies the sound effects (sfx/*.wav) into the app.

Requirements: Python 3.8+ and `pip install requests`.

Usage:
  python tools/build_tokens.py --out romfs      # what the GitHub build runs
  python tools/build_tokens.py --limit 50       # quick test run
  python tools/build_tokens.py --emblems        # also include emblems
  python tools/build_tokens.py --digital        # include Arena-only tokens
  python tools/build_tokens.py --json cards.json  # use a local Scryfall JSON
"""

import argparse
import glob
import hashlib
import json
import os
import re
import shutil
import sys
import time

try:
    import requests
except ImportError:
    requests = None

API = "https://api.scryfall.com"
HEADERS = {
    # Scryfall asks every client to send a descriptive User-Agent and Accept.
    "User-Agent": "MTGTokens3DS/0.1 (personal homebrew project)",
    "Accept": "application/json",
}
REQUEST_DELAY = 0.1          # Scryfall asks for 50-100 ms between requests
COLOR_ORDER = "WUBRG"


# --------------------------------------------------------------------------
# Fetching
# --------------------------------------------------------------------------

def polite(session, method, url, **kw):
    """One Scryfall request, waiting and retrying if it says "too many requests"
    (429) or has a temporary server error."""
    for attempt in range(7):
        r = session.request(method, url, timeout=60, **kw)
        if r.status_code not in (429, 500, 502, 503, 504):
            return r
        wait = r.headers.get("Retry-After")
        wait = float(wait) if wait and wait.replace(".", "").isdigit() else 2 ** attempt
        print(f"\n  Scryfall said {r.status_code}; waiting {wait:.0f}s and trying again")
        time.sleep(min(wait, 60))
    return r


def fetch_from_search(session, include_digital):
    """All token printings via the paginated search API (~20-40 requests)."""
    query = "t:token include:extras unique:prints"
    if not include_digital:
        query += " game:paper"
    url = f"{API}/cards/search"
    params = {"q": query, "order": "name"}
    cards = []
    page = 1
    while url:
        r = polite(session, "GET", url, params=params)
        if r.status_code == 404:  # Scryfall returns 404 for "no results"
            break
        r.raise_for_status()
        data = r.json()
        cards.extend(data.get("data", []))
        print(f"  page {page}: {len(cards)} printings so far", end="\r")
        url = data.get("next_page") if data.get("has_more") else None
        params = None  # next_page already carries the query
        page += 1
        time.sleep(REQUEST_DELAY)
    print()
    return cards


# --------------------------------------------------------------------------
# Filtering / de-duplication
# --------------------------------------------------------------------------

def color_code(colors):
    if not colors:
        return "C"
    return "".join(c for c in COLOR_ORDER if c in colors)


def pt_of(obj):
    p, t = obj.get("power"), obj.get("toughness")
    return f"{p}/{t}" if p is not None and t is not None else ""


def faces_of(card):
    """Yield one flat record per printable face."""
    base = {
        "sid": card.get("id"),
        "set": card.get("set", "").upper(),
        "released": card.get("released_at", ""),
        "digital": bool(card.get("digital")),
        "highres": bool(card.get("highres_image")),
        "artist": card.get("artist", ""),
    }
    faces = card.get("card_faces")
    if faces and not card.get("image_uris"):
        # Double-faced token: each face has its own image.
        for f in faces:
            img = (f.get("image_uris") or {}).get("normal")
            yield {
                **base,
                "artist": f.get("artist") or base["artist"],
                "name": f.get("name", ""),
                "type": f.get("type_line", ""),
                "pt": pt_of(f),
                "colors": color_code(f.get("colors", card.get("colors"))),
                "text": f.get("oracle_text", ""),
                "image": img,
            }
    else:
        text = card.get("oracle_text")
        if text is None and faces:
            text = "\n".join(f.get("oracle_text", "") for f in faces)
        yield {
            **base,
            "name": card.get("name", ""),
            "type": card.get("type_line", ""),
            "pt": pt_of(card),
            "colors": color_code(card.get("colors")),
            "text": text or "",
            "image": (card.get("image_uris") or {}).get("normal"),
        }


def select_tokens(cards, include_emblems=False, include_digital=False):
    layouts = {"token", "double_faced_token"}
    if include_emblems:
        layouts.add("emblem")

    best = {}
    prints = {}    # token key -> every printing of it (one per distinct image)
    id_keys = {}   # Scryfall printing id -> keys of its faces (for deck lookups)
    for card in cards:
        if card.get("layout") not in layouts:
            continue
        if card.get("digital") and not include_digital:
            continue
        for face in faces_of(card):
            if not face["image"] or not face["name"]:
                continue
            # skip helper cards like "Copy" (type line just "Token"): not real tokens
            if face["type"].strip() in ("Token", "Card", ""):
                continue
            key = (face["name"], face["type"], face["pt"],
                   face["colors"], face["text"])
            face["key"] = key
            id_keys.setdefault(face["sid"], []).append(key)
            # Prefer paper, high-res, then the newest printing.
            rank = (not face["digital"], face["highres"], face["released"])
            if key not in best or rank > best[key][0]:
                best[key] = (rank, face)
            prints.setdefault(key, {})[face["image"]] = face

    tokens = [v[1] for v in best.values()]
    tokens.sort(key=lambda t: (t["name"].lower(), t["pt"], t["colors"], t["type"]))
    for t in tokens:
        # the default art first, then the other printings, newest first
        others = [f for url, f in prints[t["key"]].items() if url != t["image"]]
        others.sort(key=lambda f: (f["released"], f["set"]), reverse=True)
        t["prints"] = [t] + others
    return tokens, id_keys


# --------------------------------------------------------------------------
# Index
# --------------------------------------------------------------------------

def clean(s):
    return (s or "").replace("\t", " ").replace("\r", "").replace("\n", "\\n")


def image_key(url):
    """Short stable name for a token's image file on the SD card."""
    return hashlib.sha1(url.encode()).hexdigest()[:16]


def write_index(path, rows):
    """tokens.tsv: header line, then one token per line, tab-separated:
    id  name  type  pt  colors  set  image_key  image_url  text   (text: \\n = newline)
    """
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("#MTGTOKENS\t2\n")
        for r in rows:
            f.write("\t".join([
                f"{r['id']:04d}", clean(r["name"]), clean(r["type"]),
                clean(r["pt"]), r["colors"], clean(r["set"]),
                image_key(r["image"]), clean(r["image"]), clean(r["text"]),
            ]) + "\n")


def write_prints(path, rows):
    """prints.tsv: header line, then one printing per line, tab-separated:
    token_id  set  year  artist  image_key  image_url
    Each token's lines are together; its first line is the default art."""
    n = 0
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("#MTGPRINTS\t1\n")
        for r in rows:
            for p in r["prints"]:
                f.write("\t".join([
                    f"{r['id']:04d}", clean(p["set"]), (p["released"] or "")[:4],
                    clean(p.get("artist", "")), image_key(p["image"]), clean(p["image"]),
                ]) + "\n")
                n += 1
    return n


# --------------------------------------------------------------------------
# Decks
# --------------------------------------------------------------------------

SECTION_WORDS = {"deck", "mainboard", "main", "sideboard", "commander", "companion",
                 "maybeboard", "considering", "about", "tokens"}
LINE_RE = re.compile(
    r"^(?:(\d+)x?\s+)?"                 # optional count: "1 " or "1x "
    r"(.+?)"                               # card name
    r"(?:\s+\([A-Za-z0-9]+\)(?:\s+\S+)?)?"  # optional "(SET) 123" from Arena/Moxfield
    r"(?:\s+\*[A-Z]+\*)?\s*$")           # optional "*F*" foil marker


def parse_decklist(path):
    """Returns (card names, forced tokens). A line "token: Treasure" adds a token
    by hand, optionally with P/T and colors: "token: Spirit 1/1 W"."""
    cards, forced = [], []
    with open(path, encoding="utf-8-sig") as f:
        for raw in f:
            line = raw.strip()
            if not line or line.startswith(("#", "//")):
                continue
            if line.lower().startswith("token:"):
                forced.append(line.split(":", 1)[1].strip())
                continue
            if line.lower().rstrip(":").split(" (")[0] in SECTION_WORDS:
                continue
            m = LINE_RE.match(line)
            if m:
                cards.append(m.group(2).strip())
    return cards, forced


def lookup_cards(session, names):
    """Scryfall /cards/collection, 75 names per request. Returns (found, missing)."""
    found, missing = [], []
    unique = list(dict.fromkeys(names))
    for i in range(0, len(unique), 75):
        chunk = unique[i:i + 75]
        r = polite(session, "POST", f"{API}/cards/collection",
                   json={"identifiers": [{"name": n.split(" // ")[0]} for n in chunk]})
        r.raise_for_status()
        data = r.json()
        found.extend(data.get("data", []))
        missing.extend(nf.get("name", "?") for nf in data.get("not_found", []))
        time.sleep(0.5)   # Scryfall limits this endpoint more strictly
    return found, missing


def match_forced(spec, rows):
    """"Spirit 1/1 W" -> ids of tokens named Spirit with that P/T and colors."""
    parts = spec.split()
    colors = parts.pop() if parts and re.fullmatch(r"[WUBRGC]+", parts[-1]) and len(parts) > 1 else None
    pt = parts.pop() if parts and re.fullmatch(r"[\d*X+-]+/[\d*X+-]+", parts[-1]) else None
    name = " ".join(parts).lower()
    return [r["id"] for r in rows
            if r["name"].lower() == name
            and (pt is None or r["pt"] == pt)
            and (colors is None or r["colors"] == colors)]


def build_decks(session, deck_files, rows, id_keys, out_path):
    key_to_id = {r["key"]: r["id"] for r in rows}
    lines = []
    print("Decks:")
    for path in deck_files:
        name = os.path.splitext(os.path.basename(path))[0]
        cards, forced = parse_decklist(path)
        found, missing = lookup_cards(session, cards) if cards else ([], [])
        ids, makers = set(), {}
        for card in found:
            for part in card.get("all_parts", []):
                if part.get("component") != "token":
                    continue
                for key in id_keys.get(part.get("id"), []):
                    if key in key_to_id:
                        ids.add(key_to_id[key])
                        makers.setdefault(key_to_id[key], set()).add(card["name"])
        for spec in forced:
            got = match_forced(spec, rows)
            if not got:
                print(f"  ! {name}: no token matches 'token: {spec}'")
            ids.update(got)
        ordered = sorted(ids, key=lambda i: rows[i - 1]["name"].lower())
        print(f"  {name}: {len(cards)} cards, {len(ordered)} tokens")
        for i in ordered:
            r = rows[i - 1]
            who = ", ".join(sorted(makers.get(i, {"(added by hand)"})))
            print(f"      {r['name']} {r['pt']} {r['colors']}  <- {who}")
        for m in missing:
            print(f"      ? card not found on Scryfall: {m}")
        lines.append(f"{clean(name)}\t{','.join(str(i) for i in ordered)}")
    with open(out_path, "w", encoding="utf-8", newline="\n") as f:
        f.write("#MTGDECKS\t1\n")
        f.write("\n".join(lines) + "\n")
    print(f"Wrote {out_path} ({len(lines)} decks)")


# --------------------------------------------------------------------------

def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", default="romfs", help="output folder (default: romfs)")
    ap.add_argument("--json", help="use a local Scryfall card JSON list instead of the API")
    ap.add_argument("--limit", type=int, default=0, help="only keep the first N tokens")
    ap.add_argument("--emblems", action="store_true", help="include emblems")
    ap.add_argument("--digital", action="store_true", help="include digital-only tokens")
    ap.add_argument("--decks", default="decks", help="folder of decklist .txt files (default: decks)")
    ap.add_argument("--sfx", default="sfx", help="folder of sound effect .wav files (default: sfx)")
    args = ap.parse_args()

    deck_files = sorted(glob.glob(os.path.join(args.decks, "*.txt")))
    session = None
    if not args.json or deck_files:
        if requests is None:
            sys.exit("Please `pip install requests` first.")
        session = requests.Session()
        session.headers.update(HEADERS)

    print("Fetching token list...")
    if args.json:
        with open(args.json, encoding="utf-8") as f:
            cards = json.load(f)
        if isinstance(cards, dict):
            cards = cards.get("data", [])
    else:
        cards = fetch_from_search(session, args.digital)
    print(f"  {len(cards)} printings fetched")

    tokens, id_keys = select_tokens(cards, args.emblems, args.digital)
    if args.limit:
        tokens = tokens[: args.limit]
    print(f"  {len(tokens)} unique tokens after de-duplication")
    rows = [{**t, "id": i} for i, t in enumerate(tokens, start=1)]

    os.makedirs(args.out, exist_ok=True)
    index_path = os.path.join(args.out, "tokens.tsv")
    write_index(index_path, rows)
    print(f"Wrote {index_path} ({len(rows)} tokens)")
    prints_path = os.path.join(args.out, "prints.tsv")
    n = write_prints(prints_path, rows)
    print(f"Wrote {prints_path} ({n} printings)")

    if deck_files:
        build_decks(session, deck_files, rows, id_keys, os.path.join(args.out, "decks.tsv"))

    # sound effects: the repo's sfx folder goes into the app as romfs:/sfx/
    if os.path.isdir(args.sfx):
        os.makedirs(os.path.join(args.out, "sfx"), exist_ok=True)
        wavs = sorted(glob.glob(os.path.join(args.sfx, "*.wav")))
        for w in wavs:
            shutil.copy(w, os.path.join(args.out, "sfx", os.path.basename(w)))
        print(f"Copied {len(wavs)} sound effects")


if __name__ == "__main__":
    main()
