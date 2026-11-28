#!/usr/bin/env python3
"""
Convert EncounterPlus / Fight Club 5 compendiums (.compendium: a zip holding
compendium.xml) into deck-dm's text data:

  monsters.idx, spells.idx,  one entry per line, tab-separated:
  items.idx                  name, summary, cr (monsters; spells: level;
                             items: 0), env, keys (lowercase words), offset,
                             length
  monsters.txt, spells.txt,  the entries' text at those byte offsets: one
  items.txt
  tables/magic-item-<rarity>.txt  item names by rarity (common ... legendary),
                             random tables for the loot tables to roll on
                             paragraph per line; "## " starts a heading and
                             "**Name.** text" a named paragraph

Usage: ttrpg-convert.py <compendium dir> <output dir>
Takes bestiary-all-combined.compendium (or every bestiary-*.compendium if it
is missing), every spells-*.compendium and items.compendium. The output is for personal use on
the Brain only: the content is the owner's purchased books, not ours to ship.
"""
import glob
import html
import os
import re
import sys
import unicodedata
import xml.etree.ElementTree as ET
import zipfile

SIZES = {"T": "Tiny", "S": "Small", "M": "Medium", "L": "Large", "H": "Huge", "G": "Gargantuan"}
SCHOOLS = {"A": "abjuration", "C": "conjuration", "D": "divination", "EN": "enchantment",
           "EV": "evocation", "I": "illusion", "N": "necromancy", "T": "transmutation"}
XP = {"0": 10, "1/8": 25, "1/4": 50, "1/2": 100, "1": 200, "2": 450, "3": 700, "4": 1100,
      "5": 1800, "6": 2300, "7": 2900, "8": 3900, "9": 5000, "10": 5900, "11": 7200,
      "12": 8400, "13": 10000, "14": 11500, "15": 13000, "16": 15000, "17": 18000,
      "18": 20000, "19": 22000, "20": 25000, "21": 33000, "22": 41000, "23": 50000,
      "24": 62000, "25": 75000, "26": 90000, "27": 105000, "28": 120000, "29": 135000,
      "30": 155000}
# Item type codes (Fight Club 5 format), damage types, weapon properties.
ITEM_TYPES = {"M": "Melee weapon", "R": "Ranged weapon", "A": "Ammunition", "LA": "Light armor",
              "MA": "Medium armor", "HA": "Heavy armor", "S": "Shield", "P": "Potion", "RD": "Rod",
              "RG": "Ring", "ST": "Staff", "SC": "Scroll", "W": "Wondrous item", "WD": "Wand",
              "G": "Adventuring gear", "$": "Treasure"}
DAMAGE = {"S": "slashing", "P": "piercing", "B": "bludgeoning", "N": "necrotic", "R": "radiant",
          "F": "fire", "C": "cold", "L": "lightning", "T": "thunder", "A": "acid", "O": "force",
          "I": "poison", "Y": "psychic"}
PROPERTIES = {"A": "ammunition", "F": "finesse", "H": "heavy", "L": "light", "LD": "loading",
              "R": "reach", "S": "special", "T": "thrown", "2H": "two-handed", "V": "versatile",
              "M": "martial", "RLD": "reload", "BF": "burst fire"}
# General monster books: the encounter generator only picks from these (the
# adventures' monsters are mostly their named characters). Key "bestiary".
BESTIARIES = {"Monster Manual", "Volo's Guide to Monsters", "Mordenkainen's Tome of Foes",
              "Mordenkainen Presents: Monsters of the Multiverse", "Fizban's Treasury of Dragons",
              "Bigby Presents: Glory of the Giants"}
# The console fonts cover ASCII reliably; everything else is spelled out.
ASCII = {"•": "*", "—": " - ", "–": "-", "−": "-", "\xa0": " ", "‘": "'", "’": "'",
         "“": '"', "”": '"', "×": "x", "½": "1/2", "¼": "1/4", "¾": "3/4", "⅕": "1/5",
         "æ": "ae", "…": "..."}


def clean(s):
    """Markup off, entities decoded, ASCII only, whitespace tidied per line."""
    s = html.unescape(s or "")
    s = re.sub(r"<b>(.*?)</b>", r"\1", s)
    s = re.sub(r"<[^>]+>", "", s)
    s = "".join(ASCII.get(c, c) for c in s)
    s = unicodedata.normalize("NFKD", s).encode("ascii", "ignore").decode()
    return "\n".join(re.sub(r"[ \t]+", " ", l).strip() for l in s.split("\n")).strip()


def one_line(s):
    return re.sub(r"\s+", " ", clean(s))


def drop_source_line(s):
    return "\n".join(l for l in s.split("\n") if not l.startswith("Source: ")).strip()


def words(*parts):
    return " ".join(sorted({w for p in parts for w in re.findall(r"[a-z0-9/]+", p.lower())}))


def mod(score):
    try:
        m = (int(score) - 10) // 2
    except ValueError:
        return ""
    return " (%+d)" % m


def cr_value(cr):
    if not cr:
        return -1
    if "/" in cr:
        a, b = cr.split("/")
        return int(a) / int(b)
    return float(cr)


def ordinal(n):
    return {1: "1st", 2: "2nd", 3: "3rd"}.get(n, "%dth" % n)


def blocks(el, tag, out):
    """<trait>/<action>/... elements as named paragraphs."""
    for b in el.findall(tag):
        name = one_line(b.findtext("name"))
        texts = [clean(t.text) for t in b.findall("text") if clean(t.text)]
        if name and not texts:
            out.append("## " + name.title())
            continue
        first = True
        for t in texts:
            for para in t.split("\n"):
                if not para:
                    continue
                out.append("**%s.** %s" % (name, para) if first and name else para)
                first = False


def monster(m):
    g = lambda t: one_line(m.findtext(t))
    name, cr, typ = g("name"), g("cr"), g("type")
    size = SIZES.get(g("size"), g("size"))
    src = g("source")
    out = [name, "%s %s, %s" % (size, typ, g("alignment").lower())]
    out.append("AC %s   HP %s   Speed %s" % (g("ac"), g("hp"), g("speed")))
    out.append("   ".join("%s %s%s" % (a.upper(), g(a), mod(g(a)))
                          for a in ("str", "dex", "con", "int", "wis", "cha")))
    for label, tag in (("Saves", "save"), ("Skills", "skill"), ("Vulnerable", "vulnerable"),
                       ("Resist", "resist"), ("Immune", "immune"),
                       ("Condition immune", "conditionImmune")):
        if g(tag):
            out.append("%s %s" % (label, g(tag)))
    senses = ", ".join(s for s in (g("senses"), "passive Perception " + g("passive")) if s)
    out.append("Senses " + senses)
    out.append("Languages " + (g("languages") or "-"))
    xp = XP.get(cr)
    out.append("CR %s%s   %s" % (cr or "-", " (%s XP)" % format(xp, ",") if xp else "", src))
    for head, tag in (("Traits", "trait"), ("Actions", "action"), ("Bonus actions", "bonus"),
                      ("Reactions", "reaction"), ("Legendary actions", "legendary"),
                      ("Mythic actions", "mythic")):
        if m.find(tag) is not None:
            out.append("## " + head)
            blocks(m, tag, out)
    desc = drop_source_line(clean(m.findtext("description")))
    if desc:
        out.append("## Description")
        out += [p for p in desc.split("\n") if p]
    env = ",".join(e.strip() for e in g("environment").lower().split(",") if e.strip())
    book = re.sub(r"\s+p\.\s*\d+.*$", "", src)
    summary = "CR %-4s %s %s, %s" % (cr or "-", size, typ, book)
    keys = words(typ, size, env.replace(",", " "), book, "cr" + cr if cr else "",
                 "bestiary" if book in BESTIARIES else "")
    return name, summary, cr_value(cr), env, keys, out


def spell(s):
    g = lambda t: one_line(s.findtext(t))
    name, school = g("name"), SCHOOLS.get(g("school"), g("school").lower())
    try:
        level = int(g("level"))
    except ValueError:
        level = 0
    ritual = g("ritual").upper() == "YES"
    kind = ("%s cantrip" % school.capitalize() if level == 0
            else "%s-level %s" % (ordinal(level), school))
    out = [name, kind + (" (ritual)" if ritual else "")]
    for label, tag in (("Casting time", "time"), ("Range", "range"), ("Components", "components"),
                       ("Duration", "duration")):
        out.append("%s: %s" % (label, g(tag)))
    classes = g("classes")
    base = sorted({c.strip() for c in classes.split(",") if c.strip() and "(" not in c})
    out.append("Classes: " + ", ".join(base))
    out.append(g("source"))
    out.append("## Description")
    for para in drop_source_line(clean(s.findtext("text"))).split("\n"):
        if para.startswith("At Higher Levels:"):
            out.append("## At higher levels")
            para = para[len("At Higher Levels:"):].strip()
        if para:
            out.append(para)
    duration = g("duration").lower()
    lvl = "cantrip" if level == 0 else "lvl%d" % level
    summary = "%-7s %-13s %s" % (lvl if level else "cantrip", school,
                                ("ritual " if ritual else "") +
                                ("conc." if "concentration" in duration else ""))
    keys = words(school, lvl, " ".join(base), "ritual" if ritual else "",
                 "concentration" if "concentration" in duration else "")
    return name, summary.rstrip(), level, "", keys, out


def item(it):
    g = lambda t: one_line(it.findtext(t))
    name, rarity, attune = g("name"), g("rarity"), g("attunement")
    kind = ITEM_TYPES.get(g("type"), "Item")
    rare = "" if rarity.lower() in ("", "none", "unknown") else rarity.lower()
    out = [name, ", ".join(x for x in (kind, rare, attune.lower()) if x)]
    props = [PROPERTIES.get(p.strip(), p.strip()) for p in g("property").split(",") if p.strip()]
    if g("dmg1"):
        dmg = "Damage %s %s" % (g("dmg1"), DAMAGE.get(g("dmgType"), g("dmgType")))
        if g("dmg2"):
            dmg += " (two hands %s)" % g("dmg2")
        if g("range"):
            dmg += ", range %s ft." % g("range")
        out.append(dmg)
    if props:
        out.append("Properties " + ", ".join(props))
    if g("ac"):
        armor = "AC %s" % g("ac")
        if g("strength"):
            armor += "   Strength %s" % g("strength")
        if g("stealth") == "1":
            armor += "   Stealth disadvantage"
        out.append(armor)
    worth = "   ".join(x for x in (g("value") and "Value " + g("value"),
                                   g("weight") not in ("", "0") and "Weight %s lb." % g("weight")) if x)
    if worth:
        out.append(worth)
    out.append(g("source"))
    text = drop_source_line(clean(it.findtext("text")))
    if text:
        out.append("## Description")
        out += [p for p in text.split("\n") if p]
    magic = g("magic") == "1" or bool(rare)
    book = re.sub(r"\s+p\.\s*\d+.*$", "", g("source"))
    summary = "%-18s %-10s %s" % (kind, rare or "-", "attune" if attune else "")
    keys = words(kind, rare, " ".join(props), book, "attunement" if attune else "",
                 "magic" if magic else "mundane")
    return name, summary.rstrip(), 0, "", keys, out


def read(path, tag):
    with zipfile.ZipFile(path) as z:
        root = ET.fromstring(z.read("compendium.xml"))
    return root.findall(tag)


def write(outdir, base, entries):
    entries.sort(key=lambda e: (e[0].lower(), e[1]))
    with open(os.path.join(outdir, base + ".txt"), "wb") as txt, \
         open(os.path.join(outdir, base + ".idx"), "w", encoding="ascii") as idx:
        for name, summary, cr, env, keys, lines in entries:
            body = ("\n".join(lines) + "\n").encode("ascii")
            off = txt.tell()
            txt.write(body)
            crs = "%g" % cr
            idx.write("\t".join((name, summary, crs, env, keys, str(off), str(len(body)))) + "\n")
    print("%s: %d entries" % (base, len(entries)))


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    src, outdir = sys.argv[1:]
    os.makedirs(outdir, exist_ok=True)
    combined = os.path.join(src, "bestiary-all-combined.compendium")
    files = [combined] if os.path.exists(combined) else sorted(glob.glob(os.path.join(src, "bestiary-*.compendium")))
    if not files:
        sys.exit("no bestiary-*.compendium in " + src)
    write(outdir, "monsters", [monster(m) for f in files for m in read(f, "monster")])
    seen, spells = set(), []
    for f in sorted(glob.glob(os.path.join(src, "spells-*.compendium"))):
        for s in read(f, "spell"):
            e = spell(s)
            if e[0].lower() not in seen:
                seen.add(e[0].lower())
                spells.append(e)
    write(outdir, "spells", spells)
    items = os.path.join(src, "items.compendium")
    if os.path.exists(items):
        all_items = read(items, "item")
        write(outdir, "items", [item(i) for i in all_items])
        tables = os.path.join(outdir, "tables")
        os.makedirs(tables, exist_ok=True)
        for rarity in ("common", "uncommon", "rare", "very rare", "legendary"):
            names = sorted({one_line(i.findtext("name")) for i in all_items
                            if one_line(i.findtext("rarity")).lower() == rarity})
            with open(os.path.join(tables, "magic-item-%s.txt" % rarity.replace(" ", "-")), "w",
                      encoding="ascii") as f:
                f.write("# Made by make ttrpg from your items: rewritten each time.\n")
                f.write("".join(n + "\n" for n in names))
            print("magic-item-%s: %d" % (rarity.replace(" ", "-"), len(names)))


main()
