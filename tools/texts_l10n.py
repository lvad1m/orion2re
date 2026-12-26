#!/usr/bin/env python3
"""Helper for translating the game's own texts (data/base/texts/en.json5) into another language.

    python tools/texts_l10n.py stats                    sections of en.json5: keys, characters
    python tools/texts_l10n.py chunks [--size N]        the translation chunks (ids, keys, characters)
    python tools/texts_l10n.py show <chunk>             the English (and Russian) texts of one chunk, as JSON lines
    python tools/texts_l10n.py check <lang> <file>      checks a chunk translation (a flat JSON object key -> text)
    python tools/texts_l10n.py term <lang> <word>...    the original game's own translation of a word (glossary)
    python tools/texts_l10n.py crosscheck <lang>        consistency warnings over out/l10n/<lang>/*.json (terms, address)
    python tools/texts_l10n.py build <lang>             merges out/l10n/<lang>/*.json into data/base/texts/<lang>.json5
    python tools/texts_l10n.py verify <lang>            checks data/base/texts/<lang>.json5 in full
    python tools/texts_l10n.py glossary <game> <lbx>    caches the original game's own en/de/fr string pairs for `term`
                                                        (<game>: English 1.31 folder, <lbx>: the 1.50 patch's 150/lbx)

Rules a translation must keep (check and verify test them, tests/unit/texts_test.cpp repeats them):
- the keys of en.json5, no others;
- the same placeholders as the English text ({name}); a plural placeholder {name|form1|form2} has two forms;
- only characters the language's game font draws (German and French fonts of the original release put their
  accented letters on ASCII positions, see LANGUAGES below), so no ASCII punctuation that those positions replace.
Chunk translations live in out/l10n/<lang>/<chunk>.json (UTF-8, one flat JSON object key -> text).
"""
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TEXTS = os.path.join(ROOT, 'data', 'base', 'texts')
WORK = os.path.join(ROOT, 'out', 'l10n')

# The letters each language's game font draws besides ASCII A-Z a-z 0-9, and the ASCII positions that font
# replaces with them (bytes of the original German and French releases: estrGERM.lbx / estrFREN.lbx write
# "n[chste" for "nächste", "sup#rieur" for "supérieur"; EVENTMSF.lbx writes "l& o}" for "là où"). French capitals
# carry no accent in the original ("Etoile", "Echec"); ë, œ and capitals with accents have no glyph we know of.
LANGUAGES = {
    'de': {
        'name': 'German',
        'letters': {'ä': '[', 'ö': '}', 'ü': '#', 'Ä': ']', 'Ö': '{', 'Ü': '$', 'ß': '|'},
    },
    'fr': {
        'name': 'French',
        'letters': {'é': '#', 'è': '>', 'ê': '=', 'à': '&', 'â': '$', 'ç': '<', 'ï': '[', 'î': ']', 'ô': '{', 'û': '|',
                    'ù': '}'},
    },
}
# ASCII punctuation every translated text may use (outside placeholders). The rest of ASCII punctuation
# (# $ & < = > @ [ \ ] ^ _ ` { | } ~ *) is either replaced by an accented glyph in some localized font or unknown.
PUNCTUATION = set(' !"%\'()+,-./:;?')
FORBIDDEN_HINTS = {'—': 'em dash: use " - "', '–': 'en dash: use "-"', '„': 'low quote: use "',
                   '“': 'curly quote: use "', '”': 'curly quote: use "', '«': 'guillemet: use "',
                   '»': 'guillemet: use "', '’': "curly apostrophe: use '", ' ': 'no-break space: use a space',
                   '…': 'ellipsis: use ...', 'œ': 'oe ligature: write oe',
                   'É': 'E acute capital: write E (the original French writes Etoile)', 'ë': 'e diaeresis: no glyph'}


# ---------------------------------------------------------------- JSON5 (the subset the text files use, with spans)

class Json5Error(ValueError):
    pass


class _Parser:
    def __init__(self, text):
        self.t = text
        self.i = 0
        self.spans = []  # (key, start, end) of every string value, end exclusive

    def ws(self):
        t = self.t
        while self.i < len(t):
            c = t[self.i]
            if c in ' \t\r\n﻿':
                self.i += 1
            elif t.startswith('//', self.i):
                j = t.find('\n', self.i)
                self.i = len(t) if j < 0 else j + 1
            elif t.startswith('/*', self.i):
                j = t.find('*/', self.i + 2)
                if j < 0:
                    raise Json5Error('unterminated comment')
                self.i = j + 2
            else:
                break

    def error(self, msg):
        line = self.t.count('\n', 0, self.i) + 1
        raise Json5Error('%s at line %d' % (msg, line))

    def string(self):
        t = self.t
        quote = t[self.i]
        self.i += 1
        out = []
        while True:
            if self.i >= len(t):
                self.error('unterminated string')
            c = t[self.i]
            if c == quote:
                self.i += 1
                return ''.join(out)
            if c == '\n':
                self.error('newline in string')
            if c == '\\':
                self.i += 1
                e = t[self.i]
                self.i += 1
                if e == 'n':
                    out.append('\n')
                elif e == 't':
                    out.append('\t')
                elif e == 'r':
                    out.append('\r')
                elif e == 'b':
                    out.append('\b')
                elif e == 'f':
                    out.append('\f')
                elif e == '0':
                    out.append('\0')
                elif e == 'u':
                    out.append(chr(int(t[self.i:self.i + 4], 16)))
                    self.i += 4
                elif e == 'x':
                    out.append(chr(int(t[self.i:self.i + 2], 16)))
                    self.i += 2
                elif e == '\n':
                    pass
                else:
                    out.append(e)
            else:
                out.append(c)
                self.i += 1

    def key(self):
        c = self.t[self.i]
        if c in '"\'':
            return self.string()
        m = re.compile(r'[A-Za-z_$][A-Za-z0-9_$]*').match(self.t, self.i)  # as the game reads it: a number wants quotes
        if not m:
            self.error('bad key')
        self.i = m.end()
        return m.group(0)

    def value(self, path):
        self.ws()
        t = self.t
        c = t[self.i]
        if c == '{':
            self.i += 1
            obj = {}
            while True:
                self.ws()
                if t[self.i] == '}':
                    self.i += 1
                    return obj
                k = self.key()
                if k in obj:
                    self.error('duplicate key ' + k)
                self.ws()
                if t[self.i] != ':':
                    self.error('expected :')
                self.i += 1
                obj[k] = self.value(path + [k])
                self.ws()
                if t[self.i] == ',':
                    self.i += 1
                elif t[self.i] != '}':
                    self.error('expected , or }')
        if c == '[':
            self.i += 1
            arr = []
            while True:
                self.ws()
                if t[self.i] == ']':
                    self.i += 1
                    return arr
                arr.append(self.value(path + [str(len(arr))]))
                self.ws()
                if t[self.i] == ',':
                    self.i += 1
                elif t[self.i] != ']':
                    self.error('expected , or ]')
        if c in '"\'':
            start = self.i
            s = self.string()
            self.spans.append(('.'.join(path), start, self.i))
            return s
        m = re.compile(r'true|false|null|[-+]?[0-9][0-9a-fA-FxX.eE+-]*').match(t, self.i)
        if not m:
            self.error('bad value')
        self.i = m.end()
        w = m.group(0)
        return {'true': True, 'false': False, 'null': None}.get(w, w)


def parse_json5(text):
    p = _Parser(text)
    v = p.value([])
    p.ws()
    if p.i != len(text):
        p.error('trailing text')
    return v, p.spans


def flatten(value, prefix='', out=None):
    if out is None:
        out = {}
    if isinstance(value, dict):
        for k, v in value.items():
            flatten(v, prefix + '.' + k if prefix else k, out)
    else:
        out[prefix] = value
    return out


def read_text(path):
    with open(path, encoding='utf-8') as f:
        return f.read()


def load_flat(lang):
    path = os.path.join(TEXTS, lang + '.json5')
    if not os.path.exists(path):
        return {}
    value, _ = parse_json5(read_text(path))
    return flatten(value)


# ---------------------------------------------------------------- checks

PLACEHOLDER = re.compile(r'\{([^{}]*)\}')


def placeholders(text):
    """The placeholders of a text: name -> number of plural forms (0 for a plain one), in order of appearance."""
    out = []
    for m in PLACEHOLDER.finditer(text):
        body = m.group(1)
        parts = body.split('|')
        out.append((parts[0], len(parts) - 1))
    return out


def strip_placeholders(text):
    """The text with the placeholder names removed (the plural forms stay: they are drawn)."""
    def repl(m):
        parts = m.group(1).split('|')
        return ' '.join(parts[1:])
    return PLACEHOLDER.sub(repl, text)


def worst_case(text):
    """The text with every placeholder at its widest value (names 14 characters, numbers 5 digits), as the unit test."""
    def repl(m):
        parts = m.group(1).split('|')
        if len(parts) > 1:
            return '99999 ' + 'W' * max(len(p) for p in parts[1:])
        return 'W' * 14 if parts[0] in ('place', 'name', 'race') else '99999'
    return PLACEHOLDER.sub(repl, text)


# Byte capacity of the choice texts (choices::s_text in src/game/choices.h), terminating NUL included.
CHOICE_CAPACITY = (('.title', 80), ('.body', 640), ('.option', 96))
IDENTIFIER = re.compile(r'[A-Za-z0-9]+(?:_[A-Za-z0-9]+)+')


def check_text(lang, key, english, text):
    """Problems of one translated text, a list of strings (empty when it is fine)."""
    problems = []
    if not isinstance(text, str):
        return ['not a string']
    if key.startswith('choices.'):
        for suffix, capacity in CHOICE_CAPACITY:
            if key.endswith(suffix) or (suffix == '.option' and suffix in key):
                size = len(worst_case(text).encode('latin-1', 'replace'))
                if size >= capacity:
                    problems.append('too long for the window: %d bytes at worst, the limit is %d: shorten it' % (size, capacity - 1))
                break
    if not text.strip() and english.strip():
        problems.append('empty')
    en_ph = placeholders(english)
    tr_ph = placeholders(text)
    if sorted(n for n, _ in en_ph) != sorted(n for n, _ in tr_ph):
        problems.append('placeholders %s, English has %s' % (sorted(n for n, _ in tr_ph), sorted(n for n, _ in en_ph)))
    for name, forms in tr_ph:
        english_forms = [f for n, f in en_ph if n == name]
        if english_forms and forms != english_forms[0]:
            problems.append('{%s} has %d forms, English %d (plural: {%s|singular|plural})' % (name, forms, english_forms[0], name))
    if text.count('{') != text.count('}'):
        problems.append('unbalanced braces')
    if english.count('\n') != text.count('\n'):
        problems.append('%d line breaks, English %d' % (text.count('\n'), english.count('\n')))
    letters = LANGUAGES[lang]['letters']
    bad = []
    # Setting names copied from the English text (diplomacy council_bribery) keep their underscores.
    drawn = strip_placeholders(text)
    for ident in set(IDENTIFIER.findall(english)):
        drawn = drawn.replace(ident, '')
    for ch in drawn:
        if ch.isascii() and (ch.isalnum() or ch in PUNCTUATION or ch == '\n'):
            continue
        if ch in letters:
            continue
        bad.append(ch)
    for ch in sorted(set(bad)):
        if ch.isascii():
            default = 'the %s game font draws an accented letter (or nothing known) at this ASCII position: rephrase' % LANGUAGES[lang]['name']
        else:
            default = 'no glyph in the %s game font' % LANGUAGES[lang]['name']
        hint = FORBIDDEN_HINTS.get(ch, default)
        problems.append('character %r (U+%04X): %s' % (ch, ord(ch), hint))
    # The English text uses some punctuation of the forbidden set? Then the translation may keep it.
    return problems


def check_table(lang, table, english, full):
    problems = []
    for key, text in table.items():
        if key not in english:
            problems.append((key, ['not a key of en.json5']))
            continue
        p = check_text(lang, key, english[key], text)
        if p:
            problems.append((key, p))
    if full:
        for key in english:
            if key not in table:
                problems.append((key, ['missing']))
    return problems


def report(problems, count):
    for key, p in problems:
        for line in p:
            print('%s: %s' % (key, line))
    print('%d texts, %d with problems' % (count, len(problems)))
    return 1 if problems else 0


# ---------------------------------------------------------------- chunks

def chunk_list(size):
    """Consecutive runs of en.json5 keys, split at section boundaries, about `size` characters each."""
    english = load_flat('en')
    chunks = []
    current, chars, section = [], 0, None
    for key, text in english.items():
        sec = '.'.join(key.split('.')[:2])
        if current and (chars + len(text) > size and sec != section or chars > size * 1.5):
            chunks.append(current)
            current, chars = [], 0
        current.append(key)
        chars += len(text)
        section = sec
    if current:
        chunks.append(current)
    return [('c%02d' % (i + 1), keys) for i, keys in enumerate(chunks)]


DEFAULT_CHUNK = 9000


def find_chunk(cid, size):
    for c, keys in chunk_list(size):
        if c == cid:
            return keys
    sys.exit('no chunk ' + cid)


# ---------------------------------------------------------------- glossary of the original game

LANGUAGE_INDEX = {'en': 0, 'de': 1, 'fr': 2}


def lbx_entries(path):
    import struct
    with open(path, 'rb') as f:
        data = f.read()
    n = struct.unpack_from('<H', data, 0)[0]
    offsets = struct.unpack_from('<%dI' % (n + 1), data, 8)
    return [data[offsets[i]:offsets[i + 1]] for i in range(n)]


def decode_game_bytes(raw, lang):
    """Game bytes of a German or French original text as Unicode: the font's ASCII positions become their letters."""
    reverse = {v: k for k, v in LANGUAGES[lang]['letters'].items()} if lang in LANGUAGES else {}
    out = []
    for b in raw:
        c = chr(b)
        if c in reverse:
            out.append(reverse[c])
        elif 0x80 <= b <= 0x9F:
            out.append('<%d>' % (b - 0x80))  # a placeholder of the original texts
        elif b in (0x08, 0x0D, 0x0A):
            out.append(' ' if b != 0x08 else '')
        elif 32 <= b < 127:
            out.append(c)
        else:
            out.append('?')
    return ' '.join(''.join(out).split())


def record_text(entry):
    """The text of a fixed-size message record (\\x01\\x00, size, text, NUL padding)."""
    return entry[4:].split(b'\0', 1)[0]


def cmd_glossary(args):
    """glossary <game dir with the English 1.31 LBX files> <folder with 1.50 lbx/en, lbx/de, lbx/fr>"""
    game, patch = args[0], args[1]
    os.makedirs(WORK, exist_ok=True)
    for lang in ('de', 'fr'):
        li = LANGUAGE_INDEX[lang]
        pairs = []

        def add(en_raw, tr_raw):
            e = decode_game_bytes(en_raw, 'en')
            t = decode_game_bytes(tr_raw, lang)
            if e and t and re.search('[A-Za-z]{3}', e):
                pairs.append((e, t))

        # The packed runtime strings: the same order in every language.
        # (one record after the count and size words, 812 strings one after another)
        en_strings = lbx_entries(os.path.join(patch, 'en', 'ESTRINGS.LBX'))[0][4:].split(b'\0')[:812]
        tr_strings = lbx_entries(os.path.join(patch, lang, 'ESTRINGS.LBX'))[0][4:].split(b'\0')[:812]
        for e, t in zip(en_strings, tr_strings):
            add(e, t)
        # Technology names and race options: one entry per language.
        for name, en_index, tr_index in (('TECHNAME.LBX', 0, li), ('RACESTUF.LBX', 0, li), ('RACESTUF.LBX', 8, 8 + li)):
            entries = lbx_entries(os.path.join(game, name))
            for e, t in zip(entries[en_index].split(b'\0'), entries[tr_index].split(b'\0')):
                add(e, t)
        # Messages: six language records per message.
        for name in ('KENTEXT.LBX', 'KENTEXT1.LBX', 'BILLTEXT.LBX', 'BILLTEX2.LBX', 'JIMTEXT.LBX', 'JIMTEXT2.LBX'):
            entries = lbx_entries(os.path.join(game, name))
            for base in range(0, len(entries) - 5, 6):
                add(record_text(entries[base]), record_text(entries[base + li]))
        council = lbx_entries(os.path.join(game, 'COUNCMSG.LBX'))
        for i in range(14):
            add(record_text(council[i]), record_text(council[li * 14 + i]))
        antaran = lbx_entries(os.path.join(game, 'ANTARMSG.LBX'))
        for i in range(8):
            add(record_text(antaran[i]), record_text(antaran[li * 8 + i]))
        # Event messages: the German and French originals ship with the basic mod (the game folder's are English copies).
        events = os.path.join(ROOT, 'data', 'mods', 'basic', 'data', 'EVENTMS%s.LBX' % {'de': 'G', 'fr': 'F'}[lang])
        if os.path.exists(events):
            for e, t in zip(lbx_entries(os.path.join(game, 'EVENTMSE.LBX')), lbx_entries(events)):
                add(record_text(e), record_text(t))
        seen = set()
        unique = [p for p in pairs if not (p in seen or seen.add(p))]
        path = os.path.join(WORK, 'glossary_%s.json' % lang)
        with open(path, 'w', encoding='utf-8') as f:
            json.dump(unique, f, ensure_ascii=False, indent=0)
        print('%s: %d pairs' % (path, len(unique)))


def glossary_pairs(lang):
    """(English, translation) string pairs of the original game, from the cached out/l10n/glossary_<lang>.json."""
    path = os.path.join(WORK, 'glossary_%s.json' % lang)
    if not os.path.exists(path):
        sys.exit('%s is missing: run `texts_l10n.py glossary <game dir> <1.50 lbx dir>` first' % path)
    with open(path, encoding='utf-8') as f:
        return json.load(f)


# ---------------------------------------------------------------- commands

def cmd_stats(args):
    english = load_flat('en')
    depth = int(args[0]) if args else 2
    stats = {}
    for key, text in english.items():
        sec = '.'.join(key.split('.')[:depth])
        k, c = stats.get(sec, (0, 0))
        stats[sec] = (k + 1, c + len(text))
    for sec, (k, c) in stats.items():
        print('%-48s %5d keys %7d chars' % (sec, k, c))
    print('total: %d keys, %d characters, %d words' % (
        len(english), sum(len(t) for t in english.values()), sum(len(t.split()) for t in english.values())))


def size_arg(args):
    if '--size' in args:
        i = args.index('--size')
        return int(args[i + 1]), args[:i] + args[i + 2:]
    return DEFAULT_CHUNK, args


def cmd_chunks(args):
    size, args = size_arg(args)
    english = load_flat('en')
    for cid, keys in chunk_list(size):
        print('%s %4d keys %6d chars  %s .. %s' % (cid, len(keys), sum(len(english[k]) for k in keys), keys[0], keys[-1]))


def cmd_show(args):
    size, args = size_arg(args)
    keys = find_chunk(args[0], size)
    english = load_flat('en')
    russian = load_flat('ru')
    for key in keys:
        row = {'k': key, 'en': english[key]}
        if key in russian:
            row['ru'] = russian[key]
        print(json.dumps(row, ensure_ascii=False))


def cmd_check(args):
    lang, path = args[0], args[1]
    english = load_flat('en')
    with open(path, encoding='utf-8') as f:
        table = json.load(f)
    problems = check_table(lang, table, english, False)
    if len(args) > 2:  # a chunk id: every key of the chunk must be there
        size, rest = size_arg(args[2:])
        for key in find_chunk(rest[0], size):
            if key not in table:
                problems.append((key, ['missing']))
    return report(problems, len(table))


def cmd_term(args):
    lang = args[0]
    pairs = glossary_pairs(lang)
    for word in args[1:]:
        pattern = re.compile(r'\b' + re.escape(word), re.I)
        hits = [(e, t) for e, t in pairs if pattern.search(e)]
        hits.sort(key=lambda p: len(p[0]))
        print('== %s: %d hits' % (word, len(hits)))
        for e, t in hits[:12]:
            print('  %s  =>  %s' % (e[:110], t[:130]))


HEADERS = {
    'de': ['// Die neuen Texte des Spiels, Deutsch. Dieselben Schlüssel wie en.json5; fehlt einer, gilt der englische Text.',
           '// Gezeichnet mit der Schrift der deutschen Originalversion: nur ASCII-Buchstaben, Ziffern, einfache Satzzeichen',
           '// und ä ö ü Ä Ö Ü ß (Prüfung: tools/texts_l10n.py verify de). Begriffe wie im Original: MC, Spielzug, Moral.',
           '// Die Platzhalter {name} füllt das Spiel; ihre Reihenfolge darf sich in der Übersetzung ändern.'],
    'fr': ['// Les nouveaux textes du jeu, en français. Les mêmes clés que en.json5 ; une clé absente prend le texte anglais.',
           '// Dessiné avec la police de la version française d\'origine : lettres ASCII, chiffres, ponctuation simple',
           '// et é è ê à â ç ï î ô û, majuscules sans accent (contrôle : tools/texts_l10n.py verify fr). Termes de l\'original.',
           '// Les marques {name} sont remplies par le jeu ; la traduction peut en changer l\'ordre.'],
}


def merged_table(lang):
    table = {}
    folder = os.path.join(WORK, lang)
    for name in sorted(os.listdir(folder)) if os.path.isdir(folder) else []:
        if name.endswith('.json'):
            with open(os.path.join(folder, name), encoding='utf-8') as f:
                table.update(json.load(f))
    return table


def cmd_build(args):
    lang = args[0]
    source = read_text(os.path.join(TEXTS, 'en.json5'))
    _, spans = parse_json5(source)
    english = load_flat('en')
    table = merged_table(lang)
    problems = check_table(lang, table, english, True)
    out = source
    missing = 0
    for key, start, end in reversed(spans):
        if key in table:
            out = out[:start] + json.dumps(table[key], ensure_ascii=False) + out[end:]
        else:
            missing += 1
    lines = out.split('\n')
    while lines and lines[0].startswith('//'):
        lines.pop(0)
    out = '\n'.join(HEADERS[lang] + lines)
    path = os.path.join(TEXTS, lang + '.json5')
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write(out)
    print('%s: %d of %d texts translated, %d missing (left English)' % (path, len(spans) - missing, len(spans), missing))
    return report(problems, len(table))


STYLE_WARNINGS = {
    'de': [(r'\bBC\b', 'BC: the German release says MC'), (r'\b(du|dich|dir|dein\w*|euch|euer|eure\w*)\b', 'informal or plural address: use Sie'),
           (r'\bdaß\b|\bmuß\b|\bläßt\b', 'old spelling'), (r'\b[Rr]unden?\b', 'Runde: the game says Spielzug'),
           (r'\bZ[üu]ge?n?\b', 'Zug: the game says Spielzug')],
    'fr': [(r'\b(tu|toi|ton|ta|tes)\b', 'informal address: use vous'), (r'\bMC\b', 'MC: the French release says BC'),
           (r'\btours?\s+de\s+jeu\b', 'tour de jeu: the game says tour')],
}


def cmd_crosscheck(args):
    """crosscheck <lang>: consistency over the merged chunk files (warnings, not errors)."""
    lang = args[0]
    english = load_flat('en')
    table = merged_table(lang)
    by_english = {}
    for key, text in table.items():
        if key in english:
            by_english.setdefault(english[key], {}).setdefault(text, []).append(key)
    print('== the same English text, different translations')
    for en_text, variants in by_english.items():
        if len(variants) > 1:
            print('EN %s' % en_text[:100])
            for text, keys in variants.items():
                print('   %s  [%s]' % (text[:100], ', '.join(keys[:3])))
    print('== style')
    for pattern, why in STYLE_WARNINGS[lang]:
        regex = re.compile(pattern)
        hits = [(k, t) for k, t in table.items() if regex.search(t)]
        if hits:
            print('%s: %d texts' % (why, len(hits)))
            for k, t in hits[:15]:
                print('   %s: %s' % (k, t[:110]))
    print('== left English (same as the source, three words or more)')
    for key, text in table.items():
        if key in english and text == english[key] and len(text.split()) >= 3:
            print('   %s: %s' % (key, text[:100]))
    print('%d texts of %d' % (len(table), len(english)))


def cmd_verify(args):
    lang = args[0]
    english = load_flat('en')
    table = load_flat(lang)
    return report(check_table(lang, table, english, True), len(table))


def main(argv):
    if not argv or argv[0] in ('-h', '--help'):
        print(__doc__)
        return 0
    if hasattr(sys.stdout, 'reconfigure'):
        sys.stdout.reconfigure(encoding='utf-8')
    command = {'stats': cmd_stats, 'chunks': cmd_chunks, 'show': cmd_show, 'check': cmd_check, 'term': cmd_term,
               'build': cmd_build, 'verify': cmd_verify, 'glossary': cmd_glossary, 'crosscheck': cmd_crosscheck}.get(argv[0])
    if command is None:
        print(__doc__)
        return 2
    return command(argv[1:]) or 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
