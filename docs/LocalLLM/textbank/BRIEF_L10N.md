# Brief: translating the diplomacy text bank into German and French

Project: **orion2re**, a fork that restores and extends Master of Orion II (1996). On the diplomacy screen the
leaders of computer empires speak to the player. The engine has **already decided** what the leader does (reject a
treaty, declare war, ...); a line of the bank only **says it**, in the voice of the race and its personality. The
bank (`bank/<race>.json`) has Russian and English, written independently; you add **German (de)** and
**French (fr)**, translated from the English.

## Your work: one unit at a time

A unit is one race and one personality: 18 situations × 10 English variants = 180 lines, which you translate into
both German and French (360 lines). For each unit, in this order:

1. `cd F:\github\orion2re\docs\LocalLLM\textbank` and
   `PYTHONIOENCODING=utf-8 python l10n_tools.py show <race> <personality>`: the English lines, numbered per situation,
   with the race's and the personality's notes and what each situation must contain. Never read `bank/<race>.json`
   itself (it is large); `show` is all you need.
2. Write the unit file `bank/<race>.more.<personality>.json` with the Write tool, UTF-8, exactly this structure:
   ```json
   {"race": "<race>", "lines": {"<personality>": {
     "first_contact": {"de": ["10 lines"], "fr": ["10 lines"]},
     "...": {}
   }}}
   ```
   all 18 situations, 10 German and 10 French lines each, **in the order of the English variants**: de[i] and fr[i]
   translate en[i]. Write the file as soon as the unit is translated, before anything else.
3. `PYTHONIOENCODING=utf-8 python l10n_tools.py check <race> <personality>`; fix every real problem with the Edit
   tool and check again until it prints `0 problems`. A flag you are sure is a false positive may stay: name it in
   your report. Then go on to the next unit.

Do not edit any other file: not `bank/<race>.json`, not the tools, not other races' files. Do not run
`bank_build.py --merge` (the orchestrator merges). Write no scripts of your own.

## How to translate

1. Translate the **meaning, the decision and the voice**, not the words. Each line must read as if a German or French
   writer had written it for this leader: natural word order, idioms of the target language, no calques.
2. The decision must stay exactly what it is: a refusal stays a refusal, an acceptance an acceptance, war is war.
   Keep the word the check looks for (`check` lists it): refusal (de nein / nicht / nie / kein / ablehnen,
   fr non / ne ... pas / jamais / refuser / rejeter), acceptance (de ja / einverstanden / annehmen / akzeptieren /
   zustimmen, fr oui / accepter / d'accord / volontiers), peace (Frieden / paix), war (Krieg / guerre), spy (Spion,
   Agent / espion, agent), council or vote (Rat, stimmen / Conseil, voter, voix), treaty (Vertrag, Pakt, Abkommen,
   Bündnis / traité, pacte, accord, alliance), thanks or gift (Dank, Geschenk / merci, cadeau, présent).
   A refusal must not contain an acceptance phrase (wir akzeptieren, wir stimmen zu, wir willigen ein / nous
   acceptons, nous sommes d'accord, nous consentons), not even negated: the check reads it as an acceptance.
3. Keep the race's imagery and the personality audible (the race and personality notes are at the top of `show`).
   The race's recurring self-names have fixed German and French forms: `show` prints them as NAME lines; use them
   in every unit. Other recurring nouns of the race (the flock, the brood, ...) keep one form in all its units too.
4. The ten variants of a cell must stay different from each other, as the English ones are.
5. One or two sentences, 15 to 220 characters. German runs longer than English: tighten rather than exceed.
   Mind the grammar a native reader would notice first: plurals (der Stachel, die Stacheln), cases after
   prepositions, adjective endings, French agreement of participles.
6. **Klackons only:** every line says "we" (wir / uns / unser...; nous / notre / nos).

## Address, terms, alphabet

- **German addresses the listener as "Ihr / Euch / Euer"**, capitalised, as the original German game does on the
  diplomacy and council screens ("Wen wählt Ihr?", "Ihr schlagt einen Vertrag vor"). Verbs agree: "Ihr habt",
  "Ihr seid", "Zahlt", "Hört". Never "Sie", never "du".
- **French addresses the listener as "vous", agreeing in the plural**: the listener speaks for a whole empire,
  and the plural gives the player's ruler no gender ("vous êtes fatigués", "vous voilà prévenus").
- Terms of the original German and French releases:

  | English | German | French |
  |---|---|---|
  | trade treaty | Handelsvertrag | traité commercial |
  | research treaty | Forschungsvertrag | traité scientifique |
  | alliance | Allianz, Bündnis | alliance |
  | non-aggression pact | Nichtangriffspakt | pacte de non-agression |
  | peace (treaty) | Frieden (Friedensvertrag) | paix (traité de paix) |
  | declare war | den Krieg erklären | déclarer la guerre |
  | tribute | Abgaben, Tribut | tribut |
  | spy | Spion | espion |
  | Galactic Council | Galaktischer Rat, der Rat | Conseil galactique, le Conseil |
  | vote for / against | für / gegen ... stimmen | voter pour / contre |
  | gift | Geschenk | cadeau, présent |
  | empire | Imperium, Reich | empire |

- `demand_tribute`: the placeholder `{AMOUNT}` exactly once, as is, in both languages. It already holds the sum
  **with the currency** ("200 BC"), so never write a currency after it; put it where its form does not matter
  ("Zahlt {AMOUNT}", "Versez {AMOUNT}"). No braces anywhere else.
- **Alphabet** (the original German and French game fonts draw nothing else):
  - de: Latin letters, ä ö ü Ä Ö Ü ß, digits, space and `. , : ; ! ? ( ) ' - %`;
  - fr: Latin letters, à â ç é è ê î ï ô û ù, digits, space and `. , : ; ! ? ( ) ' - %`. **French capitals carry no
    accent** (the font has none): write "A vous", "Etes-vous", "Ecoutez", or turn the sentence so it does not start
    with an accented letter. No œ (write "oe": "coeur", "oeuvre"), no ë.
  - Neither language: no quotation marks of any kind, no dashes — or – (use a comma, a colon or a semicolon), no
    ellipsis character … (write three dots ...). The apostrophe is the straight `'`.
- French typography: **no space before** `: ; ! ?` (the game's French texts write "Acceptez-vous?").
- As in English: no stage directions or narration, no asterisks, no numbers, no names of the listener's race or
  leader, no invented planets or people.

## Report

First line: your exact model ID. Then, at most 15 lines: the units finished (with `check` at 0 problems or the false
positives left and why), the German and French forms you chose for the race's self-names, and anything unclear.
No file contents in the report.
