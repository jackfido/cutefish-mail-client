#!/usr/bin/env python3
"""Verifica que todo icono "mail-..." usado en el codigo este definido en src/glyphs.cpp,
que cada glifo sea XML valido y que no haya glifos sin usar.
Uso: python3 tools/check_glyphs.py   (desde la raiz del proyecto; sale con 1 si hay errores)"""
import re, glob, sys
import xml.dom.minidom as minidom

table = open('src/glyphs.cpp', encoding='utf-8').read()
defined = dict(re.findall(r'\{"(mail-[a-z-]+)", R"svg\((.*?)\)svg"\}', table, flags=re.S))
errors = 0
for name, body in defined.items():
    try:
        minidom.parseString('<svg xmlns="http://www.w3.org/2000/svg"><g>' + body + '</g></svg>')
    except Exception as e:
        print(f"SVG invalido en {name}: {e}"); errors += 1
used = {}
for f in sorted(glob.glob('src/*.h') + glob.glob('src/*.cpp')):
    if f.endswith('glyphs.cpp'): continue
    for line in open(f, encoding='utf-8'):
        if line.lstrip().startswith('//'): continue
        for n in re.findall(r'"(mail-[a-z-]+)"', line):
            used.setdefault(n, f)
for n, f in sorted(used.items()):
    if n not in defined:
        print(f"ICONO INEXISTENTE ({f}): {n}"); errors += 1
for n in sorted(set(defined) - set(used)):
    print(f"aviso: glifo sin uso: {n}")
print(f"{len(defined)} glifos definidos, {len(used)} usados, {errors} errores")
sys.exit(1 if errors else 0)
