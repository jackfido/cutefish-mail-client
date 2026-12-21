#!/usr/bin/env python3
"""Verifica el catalogo de traducciones contra el codigo fuente.

- Toda cadena tr("...") debe tener entrada en core/i18n_es.cpp.
- Los marcadores %1..%9 deben ser los mismos en el original y en la traduccion.
- Avisa de entradas del catalogo que ya no se usan.
Uso: python3 tools/check_translations.py   (desde la raiz del proyecto; sale con 1 si hay errores)
"""
import re, glob, sys

def unescape(lit):
    return bytes(lit, 'utf-8').decode('unicode_escape').encode('latin-1').decode('utf-8')

def first_arg_literal(text, start):
    """Concatena los literales adyacentes del primer argumento de tr( ... ) que empieza en `start`."""
    i, parts = start, []
    while True:
        while i < len(text) and text[i] in ' \t\r\n': i += 1
        if i < len(text) and text[i] == '"':
            j = i + 1
            while text[j] != '"':
                j += 2 if text[j] == '\\' else 1
            parts.append(text[i+1:j]); i = j + 1
        else:
            return ''.join(parts), i

used = {}
for f in sorted(glob.glob('core/*.cpp') + glob.glob('core/*.h') + glob.glob('src/*.cpp') + glob.glob('src/*.h')):
    if f.endswith('i18n_es.cpp'): continue
    # se ignoran las lineas de comentario (documentan tr("...") sin usarlo)
    text = '\n'.join('' if l.lstrip().startswith('//') else l for l in open(f, encoding='utf-8').read().split('\n'))
    for m in re.finditer(r'(?<![A-Za-z0-9_:.>])(?:mailcore::)?tr\(\s*"', text):
        lit, _ = first_arg_literal(text, m.end() - 1)
        used.setdefault(unescape(lit), f)

cat = open('core/i18n_es.cpp', encoding='utf-8').read()
entries = {}
for m in re.finditer(r'\{"((?:[^"\\]|\\.)*)",\s*"((?:[^"\\]|\\.)*)"\}', cat):
    entries[unescape(m.group(1))] = unescape(m.group(2))

errors = 0
for key, f in sorted(used.items()):
    if key not in entries:
        print(f"FALTA traduccion al espanol ({f}): {key!r}"); errors += 1; continue
    a = sorted(re.findall(r'%[1-9]', key)); b = sorted(re.findall(r'%[1-9]', entries[key]))
    if a != b:
        print(f"MARCADORES distintos ({f}): {key!r} -> {entries[key]!r}"); errors += 1
    if not entries[key].strip():
        print(f"VACIA: {key!r}"); errors += 1
unused = [k for k in entries if k not in used]
for k in unused: print(f"aviso: entrada sin uso: {k!r}")
print(f"{len(used)} cadenas en el codigo, {len(entries)} traducciones, {errors} errores, {len(unused)} sin uso")
sys.exit(1 if errors else 0)
