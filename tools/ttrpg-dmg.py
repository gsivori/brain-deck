#!/usr/bin/env python3
"""
Treasure tables from the owner's Dungeon Master's Guide (2014, PDF) for
deck-dm (Tools > Game master > Tables):

  hoard-cr0-4, hoard-cr5-10, hoard-cr11-16, hoard-cr17   treasure hoards:
      coins, then the d100 row (gems or art objects, magic items)
  individual-cr0-4 ... individual-cr17                   individual treasure
  gems-10 ... gems-5000, art-25 ... art-7500             by value
  magic-item-table-a ... magic-item-table-i              d100 with the
      book's ranges (G's figurine and I's magic armor roll on sub-tables)

Tables starting with "_" are parts the list hides. The coin and d100 rows
are the DMG's numbers (chapter 7), written here; the gem, art and magic
item lists are read from the PDF, its OCR mistakes corrected against the
item names in items.idx (ttrpg-convert.py) where the match is certain.
For personal use on the Brain: the output is the owner's book.

Usage: ttrpg-dmg.py <DMG.pdf> <items.idx> <output tables dir>   (needs pypdf)
"""
import difflib
import os
import re
import sys

from pypdf import PdfReader

# ---- hoards and individual treasure: the DMG's numbers ---------------------
# Rows: (d100 low, high, gems or art, magic items). "g10" = gems worth
# 10 gp each, "a25" = art objects worth 25 gp; dice is how many.
# Magic items: [(dice, table letter), ...]; "1" = once.
HOARD_COINS = {
    "cr0-4": "{6d6}00 cp, {3d6}00 sp, {2d6}0 gp",
    "cr5-10": "{2d6}00 cp, {2d6},000 sp, {6d6}00 gp, {3d6}0 pp",
    "cr11-16": "{4d6},000 gp, {5d6}00 pp",
    "cr17": "{12d6},000 gp, {8d6},000 pp",
}


def rows(spec):
    """Expand compact rows "lo-hi value magic" into tuples."""
    out = []
    for line in spec.strip().splitlines():
        rng, val, *magic = line.split()
        lo, hi = (rng.split("-") + [rng])[:2]
        items = []
        for m in magic:
            dice, table = m.split(":")
            items.append((dice, table))
        out.append((int(lo), int(hi), val, items))
    return out


HOARD_ROWS = {
    "cr0-4": rows("""
        1-6 -
        7-16 2d6:g10
        17-26 2d4:a25
        27-36 2d6:g50
        37-44 2d6:g10 1d6:A
        45-52 2d4:a25 1d6:A
        53-60 2d6:g50 1d6:A
        61-65 2d6:g10 1d4:B
        66-70 2d4:a25 1d4:B
        71-75 2d6:g50 1d4:B
        76-78 2d6:g10 1d4:C
        79-80 2d4:a25 1d4:C
        81-85 2d6:g50 1d4:C
        86-92 2d4:a25 1d4:F
        93-97 2d6:g50 1d4:F
        98-99 2d4:a25 1:G
        100-100 2d6:g50 1:G
    """),
    "cr5-10": rows("""
        1-4 -
        5-10 2d4:a25
        11-16 3d6:g50
        17-22 3d6:g100
        23-28 2d4:a250
        29-32 2d4:a25 1d6:A
        33-36 3d6:g50 1d6:A
        37-40 3d6:g100 1d6:A
        41-44 2d4:a250 1d6:A
        45-49 2d4:a25 1d4:B
        50-54 3d6:g50 1d4:B
        55-59 3d6:g100 1d4:B
        60-63 2d4:a250 1d4:B
        64-66 2d4:a25 1d4:C
        67-69 3d6:g50 1d4:C
        70-72 3d6:g100 1d4:C
        73-74 2d4:a250 1d4:C
        75-76 2d4:a25 1:D
        77-78 3d6:g50 1:D
        79-79 3d6:g100 1:D
        80-80 2d4:a250 1:D
        81-84 2d4:a25 1d4:F
        85-88 3d6:g50 1d4:F
        89-91 3d6:g100 1d4:F
        92-94 2d4:a250 1d4:F
        95-96 3d6:g100 1d4:G
        97-98 2d4:a250 1d4:G
        99-99 3d6:g100 1:H
        100-100 2d4:a250 1:H
    """),
    "cr11-16": rows("""
        1-3 -
        4-6 2d4:a250
        7-9 2d4:a750
        10-12 3d6:g500
        13-15 3d6:g1000
        16-19 2d4:a250 1d4:A 1d6:B
        20-23 2d4:a750 1d4:A 1d6:B
        24-26 3d6:g500 1d4:A 1d6:B
        27-29 3d6:g1000 1d4:A 1d6:B
        30-35 2d4:a250 1d6:C
        36-40 2d4:a750 1d6:C
        41-45 3d6:g500 1d6:C
        46-50 3d6:g1000 1d6:C
        51-54 2d4:a250 1d4:D
        55-58 2d4:a750 1d4:D
        59-62 3d6:g500 1d4:D
        63-66 3d6:g1000 1d4:D
        67-68 2d4:a250 1:E
        69-70 2d4:a750 1:E
        71-72 3d6:g500 1:E
        73-74 3d6:g1000 1:E
        75-76 2d4:a250 1:F 1d4:G
        77-78 2d4:a750 1:F 1d4:G
        79-80 3d6:g500 1:F 1d4:G
        81-82 3d6:g1000 1:F 1d4:G
        83-85 2d4:a250 1d4:H
        86-88 2d4:a750 1d4:H
        89-90 3d6:g500 1d4:H
        91-92 3d6:g1000 1d4:H
        93-94 2d4:a250 1:I
        95-96 2d4:a750 1:I
        97-98 3d6:g500 1:I
        99-100 3d6:g1000 1:I
    """),
    "cr17": rows("""
        1-2 -
        3-5 3d6:g1000 1d8:C
        6-8 1d10:a2500 1d8:C
        9-11 1d4:a7500 1d8:C
        12-14 1d8:g5000 1d8:C
        15-22 3d6:g1000 1d6:D
        23-30 1d10:a2500 1d6:D
        31-38 1d4:a7500 1d6:D
        39-46 1d8:g5000 1d6:D
        47-52 3d6:g1000 1d6:E
        53-58 1d10:a2500 1d6:E
        59-63 1d4:a7500 1d6:E
        64-68 1d8:g5000 1d6:E
        69-69 3d6:g1000 1d4:G
        70-70 1d10:a2500 1d4:G
        71-71 1d4:a7500 1d4:G
        72-72 1d8:g5000 1d4:G
        73-74 3d6:g1000 1d4:H
        75-76 1d10:a2500 1d4:H
        77-78 1d4:a7500 1d4:H
        79-80 1d8:g5000 1d4:H
        81-85 3d6:g1000 1d4:I
        86-90 1d10:a2500 1d4:I
        91-95 1d4:a7500 1d4:I
        96-100 1d8:g5000 1d4:I
    """),
}

INDIVIDUAL = {
    "cr0-4": [(1, 30, "{5d6} cp"), (31, 60, "{4d6} sp"), (61, 70, "{3d6} ep"),
              (71, 95, "{3d6} gp"), (96, 100, "{1d6} pp")],
    "cr5-10": [(1, 30, "{4d6}00 cp, {1d6}0 ep"), (31, 60, "{6d6}0 sp, {2d6}0 gp"),
               (61, 70, "{3d6}0 ep, {2d6}0 gp"), (71, 95, "{4d6}0 gp"),
               (96, 100, "{2d6}0 gp, {3d6} pp")],
    "cr11-16": [(1, 20, "{4d6}00 sp, {1d6}00 gp"), (21, 35, "{1d6}00 ep, {1d6}00 gp"),
                (36, 75, "{2d6}00 gp, {1d6}0 pp"), (76, 100, "{2d6}00 gp, {2d6}0 pp")],
    "cr17": [(1, 15, "{2d6},000 ep, {8d6}00 gp"), (16, 55, "{1d6},000 gp, {1d6}00 pp"),
             (56, 100, "{1d6},000 gp, {2d6}00 pp")],
}

# ---- lists read from the PDF ------------------------------------------------
GEM_VALUES = ["10", "50", "100", "500", "1,000", "5,000"]
ART_VALUES = ["25", "250", "750", "2,500", "7,500"]
# OCR slips in those pages, fixed by hand.
OCR_FIXES = {"steellongsword": "steel longsword", "wit~": "with", "Bra ss": "Brass",
             "Pai nted": "Painted", "wh ite": "white", "fier y": "fiery", "yellow· ": "yellow-",
             " ,": ",", "ofValhalla": "of Valhalla", "ofthe": "of the", "(roll dl2)": "(roll d12)",
             "Cube afforce": "Cube of force", "Clamoured": "Glamoured",
             "fl y": "fly", "Ivor y": "Ivory"}


def fix(s):
    for a, b in OCR_FIXES.items():
        s = s.replace(a, b)
    s = re.sub(r"\bloun\b", "Ioun", s)
    s = re.sub(r",\s*\+\s*(\d)", r", +\1", s)
    s = re.sub(r"\s+", " ", s).strip()
    return s[:1].upper() + s[1:]


def pages(pdf, first, last):
    r = PdfReader(pdf)
    return "\n".join("=== page %d\n%s" % (i, r.pages[i].extract_text() or "")
                     for i in range(first, last + 1))


def value_lists(text):
    """Gem and art tables: entries by numbered/capitalized lines, wrapped
    lines (lowercase, unnumbered) joined to the one before."""
    found = {}
    pat = re.compile(r"^\s*([0-9lO, ]*?)\s*(GP GEMSTONES|GP ART OBJECTS)\s*$", re.M)
    marks = list(pat.finditer(text))
    for n, m in enumerate(marks):
        kind = "gems" if "GEM" in m.group(2) else "art"
        raw = m.group(1).replace(" ", "").replace(",", "").replace("O", "0").replace("l", "1")
        values = GEM_VALUES if kind == "gems" else ART_VALUES
        digits = lambda v: v.replace(",", "")
        done = {k.split("-")[1] for k in found if k.startswith(kind)}
        # Exact, else the value its tail fits that is not taken yet (",500": 7,500).
        value = next((v for v in values if digits(v) == raw), None) or \
            next((v for v in reversed(values) if raw and digits(v).endswith(raw)
                  and digits(v) not in done), None)
        if value is None:
            continue
        body = text[m.end():marks[n + 1].start() if n + 1 < len(marks) else len(text)]
        size = re.search(r"^d\s*([0-9lO]+\s*[0-9lO]?)\s", body, re.M)
        size = int(size.group(1).replace("l", "1").replace("O", "0").replace(" ", ""))
        body = body.split("\n", 2)[2] if body.startswith("\n") else body.split("\n", 1)[1]
        entries = []
        for line in body.splitlines():
            line = line.strip()
            if not line or line.startswith("===") or "CHAPTER" in line or re.fullmatch(r"\d+", line):
                continue
            if line.isupper() and len(line) > 3:
                break                   # the next section's heading
            m2 = re.match(r"^(\d+)\s+(.*)$", line)
            if m2:
                entries.append(m2.group(2))
            elif line[0].isupper() or (entries and entries[-1].endswith(")")):
                entries.append(line)
            elif entries:
                entries[-1] += " " + line
            if len(entries) > size:
                break
        entries = [fix(e) for e in entries[:size]]
        if len(entries) != size:
            sys.exit("%s %s gp: %d entries, expected %d" % (kind, value, len(entries), size))
        found["%s-%s" % (kind, value.replace(",", ""))] = entries
    return found


RNG = r"[0-9lOo]{1,2}(?:\s*-\s*[0-9lOo]{1,2})?"


def num(s):
    s = s.replace("l", "1").replace("O", "0").replace("o", "0").replace(" ", "")
    return 100 if s in ("00", "0") else int(s)


def rng(r):
    if "-" in r:
        a, b = r.split("-")
        return num(a), num(b)
    return num(r), num(r)


def magic_tables(text):
    """Magic Item Tables A-I: {letter: (d100 rows, sub-table rows)}."""
    secs = re.split(r"MAGIC\s*ITEM\s*TABLE\s*([A-Ia-i])\s*\n", text)
    out = {}
    for t, body in zip(secs[1::2], secs[2::2]):
        entries, bare, names = [], [], []

        def flush():
            entries.extend((a, b, n) for (a, b), n in zip(bare, names))
            bare.clear()
            names.clear()
        for line in body.splitlines():
            line = re.sub(r"\+\s+([0-9l])\b", r"+\1", line.strip())
            if (not line or line.startswith("dlOO") or line.startswith("Magic Item") or
                    line.startswith("===") or "CHAPTER" in line or re.fullmatch(r"\d{3}", line) or
                    (line.upper() == line and re.search(r"[A-Z]{3}", line)) or
                    re.search(r"[A-Z]{2}[a-z][A-Z]", line)):
                continue
            if re.fullmatch(RNG, line):
                if names:
                    flush()
                bare.append(rng(line))
                continue
            parts = re.split(r"(?:^|\s)(" + RNG + r")\s+(?=[A-Za-z+])", " " + line)
            if len(parts) > 1:
                for r, n in zip(parts[1::2], parts[2::2]):
                    entries.append((*rng(r), n.strip()))
            elif bare:
                names.append(line)
        flush()
        chain, want = [], 1
        while want <= 100:
            c = [e for e in entries if e[0] == want]
            if not c:
                sys.exit("Magic Item Table %s: no row at %d" % (t.upper(), want))
            e = max(c, key=lambda e: e[1])
            chain.append(e)
            want = e[1] + 1
        sub = sorted((e for e in entries if e not in chain), key=lambda e: e[0])
        out[t.upper()] = (chain, sub)
    if sorted(out) != list("ABCDEFGHI"):
        sys.exit("Magic Item Tables found: %s" % "".join(sorted(out)))
    return out


def item_namer(idx):
    """OCR'd name -> the compendium's spelling, when certain."""
    key = lambda s: re.sub(r"[^a-z0-9+]", "", s.lower())
    names = {}
    for l in open(idx, encoding="ascii"):
        n = l.split("\t", 1)[0]
        names.setdefault(key(n), n)

    def name(s):
        s = fix(s)
        k = key(s)
        m = difflib.get_close_matches(k, names, 1, 0.92)
        if m and re.findall(r"\d", m[0]) == re.findall(r"\d", k):
            return names[m[0]]
        return s
    return name


def write(outdir, name, lines, comment):
    with open(os.path.join(outdir, name + ".txt"), "w", encoding="utf-8") as f:
        f.write("# %s\n# Made by make ttrpg from your DMG: rewritten each time.\n" % comment)
        f.write("".join(l + "\n" for l in lines))


def d100(lo, hi):
    return "%02d-%02d." % (lo, hi % 100) if lo != hi else "%02d." % (lo % 100)


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    pdf, idx, outdir = sys.argv[1:]
    os.makedirs(outdir, exist_ok=True)
    text = pages(pdf, 132, 148)
    name = item_namer(idx)

    lists = value_lists(text)
    for t, entries in lists.items():
        kind, value = t.split("-")
        write(outdir, t, entries, "%s worth %s gp each (DMG chapter 7)" % (
            "Gemstones" if kind == "gems" else "Art objects", format(int(value), ",")))

    for letter, (chain, sub) in magic_tables(text).items():
        t = "magic-item-table-" + letter.lower()
        lines = []
        for lo, hi, n in chain:
            n = name(n)
            if re.search(r"\(roll d\d+\)", n) and sub:
                n = re.sub(r"\s*\(roll d\d+\)", ": {_%s-sub}" % t, n)
            lines.append("%s %s" % (d100(lo, hi), n))
        write(outdir, t, lines, "Magic Item Table %s (DMG chapter 7)" % letter)
        if sub:
            write(outdir, "_%s-sub" % t, ["%d%s. %s" % (lo, "-%d" % hi if hi != lo else "", name(n))
                                          for lo, hi, n in sub],
                  "Magic Item Table %s, the roll within one row" % letter)
        print("%s: %d rows%s" % (t, len(chain), ", sub-table %d" % len(sub) if sub else ""))

    for tier, coins in HOARD_COINS.items():
        lines = []
        for lo, hi, val, magic in HOARD_ROWS[tier]:
            parts = []
            if val != "-":
                dice, what = val.split(":")
                kind, value = ("gems", what[1:]) if what[0] == "g" else ("art", what[1:])
                parts.append("%s (%s gp each): {%s*%s-%s}" % (
                    "Gems" if kind == "gems" else "Art", format(int(value), ","), dice, kind, value))
            for dice, letter in magic:
                parts.append("Magic items: {%s*magic-item-table-%s}" % (dice, letter.lower()))
            lines.append("%s %s" % (d100(lo, hi), ". ".join(parts) + "." if parts else "No gems, art or magic items."))
        write(outdir, "_hoard-%s-d100" % tier, lines, "Treasure hoard, challenge %s: the d100 row" % tier)
        write(outdir, "hoard-%s" % tier, ["Coins: %s. {_hoard-%s-d100}" % (coins, tier)],
              "Treasure hoard, challenge %s (DMG chapter 7)" % tier.replace("cr", "").replace("17", "17+"))
        write(outdir, "individual-%s" % tier, ["%s %s" % (d100(lo, hi), c) for lo, hi, c in INDIVIDUAL[tier]],
              "Individual treasure, challenge %s (DMG chapter 7)" % tier.replace("cr", "").replace("17", "17+"))
    print("gems/art: %s" % ", ".join("%s %d" % (k, len(v)) for k, v in sorted(lists.items())))


main()
