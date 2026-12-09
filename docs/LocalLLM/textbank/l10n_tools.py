# -*- coding: utf-8 -*-
"""Helpers for translating the bank into German and French, so no translator reads a whole race file.

The English lines are the source: German (de) and French (fr) translate them variant by variant, so variant i of
de and fr says what English variant i says. A translator works one unit (race x personality) at a time:

  python l10n_tools.py show <race> <personality>    the unit's English lines, numbered, with the race and personality notes
  python l10n_tools.py check <race> <personality>   check bank/<race>.more.<personality>.json before the merge:
                                                    18 situations x (10 de + 10 fr) aligned with the English variants,
                                                    flags (refusal, acceptance, peace, war, ...), alphabet, length,
                                                    near-duplicates, lines that still read as English
  python l10n_tools.py status                       units done: merged into the bank or waiting in a .more file
  python l10n_tools.py crossdupes <out.json>        de and fr lines of different races too close to each other
                                                    (same situation and language, word overlap > 0.6), to rewrite
                                                    through bank_build.py --apply-fixes

The unit file: {"race": "<race>", "lines": {"<personality>": {"<situation>": {"de": [10 lines], "fr": [10 lines]}}}}.
Merge (the orchestrator): python bank_build.py --merge <race>.
"""
import itertools
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import textbank as tb  # noqa: E402

BANK = os.path.join(HERE, "bank")
ALPHABET = {lang: re.compile(p) for lang, p in tb.PATTERN.items()}
TARGETS = ("de", "fr")
# Recurring self-names of the races (capitalised in English), one German and one French form for all units of a race.
NAMES = {
    "alkari": [("Empire", "das Imperium", "l'Empire"), ("flock", "die Schar", "la volée"), ("nest, eyrie", "der Horst", "le nid"),
               ("talons", "die Fänge", "les serres")],
    "bulrathi": [("clan", "der Clan", "le clan"), ("den", "der Bau", "la tanière")],
    "darloks": [("Shadow", "der Schatten", "l'Ombre")],
    "elerians": [("Matriarchy", "das Matriarchat", "le Matriarcat"), ("Matriarch", "die Matriarchin", "la Matriarche"),
                 ("sisters", "die Schwestern", "les soeurs"), ("seers", "die Seherinnen", "les voyantes"),
                 ("pattern", "das Gewebe", "la trame")],
    "gnolams": [("Clans", "die Clans", "les Clans"), ("ledger", "das Hauptbuch", "le registre"), ("broker", "der Makler", "le courtier")],
    "humans": [("Senate", "der Senat", "le Sénat"), ("Federation", "die Föderation", "la Fédération"),
               ("Speaker", "der Sprecher", "le Président")],
    "klackons": [("Queen", "die Königin", "la Reine"), ("hive", "der Stock", "la ruche"), ("swarm", "der Schwarm", "l'essaim")],
    "meklars": [("Conglomerate", "das Konglomerat", "le Conglomérat")],
    "mrrshan": [("Pride", "das Rudel", "la Meute"), ("Empire", "das Imperium", "l'Empire"),
                ("den", "der Bau", "la tanière")],
    "psilons": [("Conclave", "das Konklave", "le Conclave")],
    "sakkra": [("Dominion", "das Dominion", "le Dominion"), ("brood", "die Brut", "la couvée"), ("clutch", "das Gelege", "la ponte"),
               ("nest", "das Nest", "le nid")],
    "silicoids": [("Collective", "das Kollektiv", "le Collectif"), ("soft things, soft ones", "weiche Wesen", "les êtres mous")],
    "trilarians": [("Nation", "die Nation", "la Nation")],
}
# Agreement and voice rules a race keeps in all its units.
NOTES = {
    "elerians": "French: the Elerians speak of themselves in the feminine plural (nous sommes patientes, convaincues); "
                "the listener stays masculine plural (vous êtes brisés).",
}
MUST = {"reject": "a clear refusal", "accept": "an acceptance", "peace": "the word for peace", "war": "the word for war",
        "spy": "spy / agent", "council": "council or vote", "treaty": "treaty / pact / agreement / alliance",
        "gift": "thanks or gift", "amount": "{AMOUNT} exactly once"}


def load(race):
    with open(os.path.join(BANK, f"{race}.json"), encoding="utf-8") as f:
        return json.load(f)["lines"]


def more_path(race, pers):
    return os.path.join(BANK, f"{race}.more.{pers}.json")


def show(race, pers):
    _, name, style = tb.RACES[race]
    print(f"RACE {name}: {style}")
    print(f"PERSONALITY {pers}: {tb.PERSONALITIES[pers]}")
    for en, de, fr in NAMES.get(race, []):
        print(f"NAME (use these forms in every unit): {en} = de {de}, fr {fr}")
    print("Galactic Council = de der Galaktische Rat, fr le Conseil galactique")
    if race in NOTES:
        print(f"NOTE: {NOTES[race]}")
    lines = load(race)[pers]
    for sit in tb.SITUATIONS:
        decision, check = tb.SITUATIONS[sit]
        must = f" | must contain: {MUST[check]}" if check else ""
        print(f"\n[{sit}] {decision}{must}")
        for i, text in enumerate(lines[sit]["en"]):
            print(f"  {i}: {text}")


def unit_flags(race, sit, lang, lines, english):
    out = []
    if len(lines) != len(english):
        out.append(f"COUNT {sit}/{lang}: {len(lines)} lines for {len(english)} English variants")
    for i, text in enumerate(lines):
        fl = tb.flags_for(text, race, sit, lang)
        if text != text.strip():
            fl.append("leading or trailing space")
        if not ALPHABET[lang].match(text):
            fl.append("outside the alphabet: " + "".join(sorted({c for c in text if not ALPHABET[lang].match(c)})))
        for j in range(i):
            if tb.jaccard(text, lines[j]) > 0.6:
                fl.append(f"near-duplicate of #{j}")
        if i < len(english) and tb.jaccard(text, english[i]) > 0.5:
            fl.append("reads like the English line")
        if fl:
            out.append(f"FLAG {sit}/{lang} #{i}: {text}\n     -> " + "\n     -> ".join(fl))
    return out


def check(race, pers):
    path = more_path(race, pers)
    if not os.path.exists(path):
        print(f"no file {path}")
        return 1
    with open(path, encoding="utf-8") as f:
        data = json.load(f)
    if data.get("race") != race or list(data.get("lines", {})) != [pers]:
        print(f"STRUCTURE: expected race {race!r} and one personality {pers!r}")
        return 1
    more = data["lines"][pers]
    english = load(race)[pers]
    problems = []
    extra = sorted(set(more) - set(tb.SITUATIONS))
    problems += [f"UNKNOWN situation {s}" for s in extra]
    for sit in tb.SITUATIONS:
        cell = more.get(sit)
        if not cell:
            problems.append(f"MISSING {sit}")
            continue
        problems += [f"UNKNOWN language {sit}/{k}" for k in cell if k not in TARGETS]
        for lang in TARGETS:
            problems += unit_flags(race, sit, lang, cell.get(lang, []), english[sit]["en"])
    for p in problems:
        print(p)
    print(f"{race}/{pers}: {len(problems)} problems")
    return 1 if problems else 0


def status():
    done = waiting = 0
    for race in tb.RACES:
        row = []
        lines = load(race)
        for pers in tb.PERSONALITIES:
            if all(lang in lines[pers][sit] for sit in tb.SITUATIONS for lang in TARGETS):
                row.append("M")
                done += 1
            elif os.path.exists(more_path(race, pers)):
                row.append("w")
                waiting += 1
            else:
                row.append(".")
        print(f"{race:12s} {' '.join(row)}")
    total = len(tb.RACES) * len(tb.PERSONALITIES)
    print(f"units: {done} merged, {waiting} waiting, {total - done - waiting} to do (M merged, w waiting, . to do; "
          f"columns: {', '.join(tb.PERSONALITIES)})")


def crossdupes(out_path):
    banks = {r: load(r) for r in tb.RACES}
    chosen = {}
    for sit in tb.SITUATIONS:
        for lang in TARGETS:
            items = [(r, p, t) for r, b in banks.items() for p, by in b.items() for t in by[sit].get(lang, [])]
            for a, b in itertools.combinations(items, 2):
                if a[0] == b[0] or tb.jaccard(a[2], b[2]) <= 0.6:
                    continue
                ka, kb = (a[0], a[1], sit, lang, a[2]), (b[0], b[1], sit, lang, b[2])
                if ka in chosen:
                    chosen[ka].append(f"{b[0]}/{b[1]}: {b[2]}")
                elif kb in chosen:
                    chosen[kb].append(f"{a[0]}/{a[1]}: {a[2]}")
                else:
                    chosen[kb] = [f"{a[0]}/{a[1]}: {a[2]}"]
    todo = []
    for k, v in sorted(chosen.items()):
        english = banks[k[0]][k[1]][k[2]]["en"]
        index = banks[k[0]][k[1]][k[2]][k[3]].index(k[4])
        todo.append({"race": k[0], "personality": k[1], "situation": k[2], "lang": k[3], "old": k[4],
                     "english": english[index] if index < len(english) else "", "conflicts": v})
    with open(out_path, "w", encoding="utf-8") as f:
        json.dump(todo, f, ensure_ascii=False, indent=1)
    print(f"{len(todo)} lines to rewrite -> {out_path}")


if __name__ == "__main__":
    command = sys.argv[1] if len(sys.argv) > 1 else ""
    if command == "show" and len(sys.argv) == 4:
        show(sys.argv[2], sys.argv[3])
    elif command == "check" and len(sys.argv) == 4:
        sys.exit(check(sys.argv[2], sys.argv[3]))
    elif command == "status":
        status()
    elif command == "crossdupes" and len(sys.argv) == 3:
        crossdupes(sys.argv[2])
    else:
        print(__doc__)
        sys.exit(2)
