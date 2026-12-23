"""Mantiene cierto lo que AGENTS.md promete. Con --write rehace el mapa de archivos."""
import re
import sys
from pathlib import Path

src = Path("src")
files = sorted(f for f in src.glob("*/*.c") if f.parent.name != "vendor") + [src/"msg.c", src/"thunar.c"]
bad = []

# 1. la primera linea de cada .c dice su ruta y para que sirve; de ahi sale el mapa
rows, folder = [], None
for f in files:
    rel = f.relative_to(src)
    first = f.read_text().split("\n", 1)[0]
    m = re.fullmatch(r"/\* (\S+): (.+?) ?\*/", first)
    if not m or m[1] != str(rel):
        bad.append(f"{f}: la primera linea debe ser /* {rel}: para que sirve */")
        continue
    if rel.parent != folder:
        folder = rel.parent
        rows.append(f"\n**src/{folder}/**" if str(folder) != "." else "\n**src/** (programas aparte)")
    rows.append(f"- `{rel.name}`: {m[2]}")
    if len(f.read_text().split("\n")) > 650:
        bad.append(f"{f}: mas de 650 lineas, partelo por funcion")
guide = Path("AGENTS.md")
text = guide.read_text()
a, b = "<!-- mapa: ./dev.sh map -->\n", "<!-- fin del mapa -->"
new = text[:text.index(a) + len(a)] + "\n".join(rows).strip() + "\n" + text[text.index(b):]
if "--write" in sys.argv:
    guide.write_text(new)
elif new != text:
    bad.append("AGENTS.md: mapa viejo, corre ./dev.sh map")

# 2. las cabeceras dicen en que archivo esta cada funcion, y es verdad
for h in [src/"shell.h", *src.glob("*/*.h")]:
    if h.parent.name == "vendor":
        continue
    where = None
    for line in h.read_text().split("\n"):
        if m := re.fullmatch(r"/\* (\w+/\w+\.c) \*/", line):
            where = src/m[1]
            code = where.read_text() if where.is_file() else ""
            if not code:
                bad.append(f"{h}: {m[1]} no existe")
        elif where and (m := re.match(r"(?!typedef|extern)[A-Za-z_][\w \*]*?\b(\w+)\([^{]*\);", line)):
            if not re.search(rf"^(?!static)[\w \*]+\b{m[1]}\([^;]*\) ?\{{", code, re.M):
                bad.append(f"{h}: {m[1]} no esta en {where}")

# 3. la barra y Settings tienen el mismo valor de fabrica para cada ajuste
table = {}
for kind, args in re.findall(r"^(BOOL|NUM|TEXT|IS)\((.*?)\)(?: |$)", (src/"core/settings.def").read_text(), re.M):
    p = [x.strip().strip('"') for x in args.split(",")]
    if kind == "TEXT":
        p.pop(1)
    table[p[1], p[2]] = (kind, p[3])
shown = 0
for f in src.glob("settings/*.c"):
    code = f.read_text()
    for sec, key, val in re.findall(r'ui_(?:switch|spin)\(\w+, "[^"]*",\s*(?:NULL|"(?:[^"\\]|\\.)*"),\s*"(\w+)", "(\w+)", (\w+)', code):
        if (sec, key) in table:
            shown += 1
            if table[sec, key][1].lower() != val.lower():
                bad.append(f"{f}: {sec}.{key} de fabrica es {val}, pero en core/settings.def es {table[sec, key][1]}")
assert shown > 25, "la prueba ya no reconoce las filas de Settings"

# 4. toda orden "labwc-msg X" que usan los archivos existe
names = set(re.findall(r'^ +\{"([\w-]+)", ', (src/"core/commands.c").read_text(), re.M)) | set(re.findall(r'\}, \{"([\w-]+)", ', (src/"core/commands.c").read_text()))
used = 0
for f in [p for d in ("config/labwc", "applications", "bin") for p in Path(d).rglob("*") if p.is_file()]:
    for cmd in re.findall(r'labwc-msg"? ([a-z][\w-]*)', f.read_text(errors="replace")):
        used += 1
        if cmd not in names | {"close"}:
            bad.append(f"{f}: la orden {cmd} no esta en core/commands.c")
assert used > 25 and len(names) > 20

# 5. todo archivo de @CFG@ que se menciona viene en el paquete (o se compila)
built = {"labwc-shell", "labwc-settings", "labwc-msg", "labwsex-thunar.so"}
for f in [p for d in ("config", "applications") for p in Path(d).rglob("*") if p.is_file()]:
    for ref in re.findall(r"@CFG@/([\w./-]*\w)", f.read_text(errors="replace")):
        ok = ref[4:] in built if ref.startswith("bin/") else (Path("config/labwc")/ref).exists() or ref in ("settings.ini", "lockscreen")
        if not ok:
            bad.append(f"{f}: @CFG@/{ref} no existe")

if bad:
    sys.exit("\n".join(bad))
print(f"{len(files)} archivos, {len(table)} ajustes y {len(names)} ordenes en regla")
