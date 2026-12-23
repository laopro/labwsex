"""Regenerate emoji.h from Unicode data (Unicode-3.0 license). usage: emoji.py DIR > emoji.h
DIR: t.txt (unicode.org/Public/emoji/15.1/emoji-test.txt) and, from cldr/common, annotations/{en,es}.xml
as en.xml and es.xml, and annotationsDerived/{en,es}.xml as den.xml and des.xml."""
import re
import sys
import unicodedata
import xml.etree.ElementTree as ET
from pathlib import Path

src = Path(sys.argv[1])
bare = lambda s: s.replace('\ufe0f', '')
def fold(s):
    return ''.join(c for c in unicodedata.normalize('NFD', s.lower()) if not unicodedata.combining(c))
words = {}
for name in ('en', 'den', 'es', 'des'):
    for a in ET.parse(src/f'{name}.xml').iter('annotation'):
        words.setdefault(bare(a.get('cp')), []).extend(fold(a.text).replace('|', ' ').split())

out = []
def cat(): out.append('\1')
def entry(text, name, keys='', tone=False):
    out.append(('T' if tone else '-') + text + '\0' + name + '\0' + keys + '\0')

# the six categories of Windows 10
cats = [[] for _ in range(6)]
group = sub = ''
rows = []
for line in (src/'t.txt').read_text().splitlines():
    if line.startswith('# group:'): group = line[9:]
    elif line.startswith('# subgroup:'): sub = line[12:]
    elif '; fully-qualified' in line:
        cps, rest = line.split(';')
        text = ''.join(chr(int(c, 16)) for c in cps.split())
        rows.append((text, group, sub, re.search(r'# \S+ E[\d.]+ (.*)', rest).group(1)))
every = {r[0] for r in rows}
TONES = '\U0001f3fb\U0001f3fc\U0001f3fd\U0001f3fe\U0001f3ff'
def toned(t, tone):  # what emoji.c does: after the first letter, in place of its variation selector
    return t[0] + tone + t[1:].removeprefix('\ufe0f')
for text, group, sub, name in rows:
    if group == 'Component' or any(c in TONES for c in text): continue
    n = (5 if sub == 'heart' or group in ('Symbols', 'Flags') else 1 if group.startswith('People') else
         3 if group.startswith('Food') or sub.startswith('plant') else 4 if group.startswith('Travel') else
         2 if group in ('Activities', 'Objects') else 0)
    keys = dict.fromkeys(fold(name).replace(':', ' ').split() + words.get(bare(text), []))
    title = name[0].upper() + name[1:]
    cats[n].append((text, title, ' '.join(k for k in keys if len(k) > 1), all(toned(text, t) in every for t in TONES)))
for c in cats:
    cat()
    for e in c: entry(*e)

print('/* generado por emoji.py; datos de Unicode y CLDR, Copyright (c) 1991-2024 Unicode, Inc. Licencia Unicode-3.0:')
print(' * https://www.unicode.org/license.txt */')
print('/* 6 categorias que empiezan con \\1; cada elemento: T (admite tono de piel) o -, texto, nombre y palabras, con \\0 al final */')
print('static const char EMOJI[] =')
for e in out:
    s = ''.join({'"': '\\"', '\\': '\\\\', '\0': '\\0" "', '\1': '\\1" "', '?': '\\?'}.get(c, c) for c in e)
    print('"' + s.removesuffix(' "') if s.endswith(' "') else '"' + s + '"')
print(';')
