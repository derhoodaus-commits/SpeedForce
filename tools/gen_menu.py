# Makes, from tools/settings.py and the texts in the code:
#   src/menu_items.inc   the settings menu's entries
#   tools/defaults.ini   the SpeedForce.ini that is shipped
#   lang/XX.txt          the languages (all but English from tools/texts_XX.txt)
# build.bat runs it:  python -I tools\gen_menu.py
import os, re, runpy, sys

here = os.path.dirname(os.path.abspath(__file__))
root = os.path.dirname(here)
m = runpy.run_path(os.path.join(here, "settings.py"))
S, CATS, SECTIONS = m["S"], m["CATS"], m["SECTIONS"]

def write(path, text, nl="\n", enc="utf-8"):
    data = text.replace("\n", nl).encode(enc)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if not os.path.exists(path) or open(path, "rb").read() != data:  # (an unchanged file keeps its time: nothing is built anew)
        open(path, "wb").write(data)

def esc(s):
    out = []
    for ch in s:
        if ch == '"': out.append('\\"')
        elif ch == "\\": out.append("\\\\")
        elif ord(ch) < 128: out.append(ch)
        else: out.append("\\u%04x" % ord(ch))
    return 'L"' + "".join(out) + '"'
fl = lambda v: (("%g" % v) if "." in ("%g" % v) else ("%g.0" % v)) + "f"

# ---- the menu
o = ["// made by tools/gen_menu.py from tools/settings.py: do not edit", "const wchar_t* const kCats[] = {%s};" % ", ".join(esc(en) for en in CATS), "const Item kItems[] = {"]
for cat in range(len(CATS)):
    for s in S:
        if s["cat"] != cat: continue
        ch = "|".join("%s=%s" % (v, en) for v, en in s["choices"]) if s["choices"] else ""
        o.append('    {%d, L"%s", L"%s", \'%s\', %s, %s, %s, %d, %s, %s, %s, %s, %s},' % (cat, s["sec"], s["key"], s["kind"], fl(s["lo"]), fl(s["hi"]), fl(s["step"]), s["dec"],
                 esc(s["unit"]), esc(s["en"]), esc(s["hen"]), esc(ch), esc(s["default"])))
o.append("};\n")
write(os.path.join(root, "src", "menu_items.inc"), "\n".join(o), enc="ascii")

# ---- the INI (ASCII: Windows reads it in the system's code page)
ascii_ = lambda t: t.replace("\u00b0", "deg").replace("\u00b2", "2").replace("\u201c", '"').replace("\u201d", '"').replace(" \u2026", "").replace("\u2026", "...")
version = re.search(r'kVersion = "([^"]+)"', open(os.path.join(root, "src", "common.h"), encoding="utf-8").read()).group(1)
lost = sorted({s["sec"] for s in S} - set(SECTIONS))
if lost: sys.exit("sections missing in SECTIONS (they would not be in the INI): " + ", ".join(lost))
o = ["; SpeedForce %s - settings. The settings menu in the game (key O, or hold L3+R3) writes this file too;" % version,
     "; after changes by hand press Ctrl+Page Up in the game. A value that can't be read counts as the default.", ""]
for sec, about in SECTIONS.items():
    o.append("[%s]" % sec)
    if about: o.append("; " + about)
    for s in S:
        if s["sec"] != sec: continue
        note = ""
        if s["kind"] == "H": note = s["en"]
        elif sec != "controls":
            note = s["en"]
            if s["choices"]: note += ": " + ", ".join(v if v == en.lower() else "%s = %s" % (v, en) for v, en in s["choices"])
            if s["kind"] == "F":
                num = lambda v: "%g" % v
                note += " (%s - %s%s)" % (num(s["lo"]), num(s["hi"]), " " + s["unit"] if s["unit"] not in ("", "x") else "")
            if s["hen"]: note += ". " + s["hen"]
        line = "%s = %s" % (s["key"], s["default"])
        o.append(line + (" " * max(1, 30 - len(line)) + "; " + ascii_(note) if note else ""))
    o.append("")
write(os.path.join(here, "defaults.ini"), "\n".join(o), nl="\r\n", enc="ascii")

# ---- the languages
code = {}
for name in sorted(os.listdir(os.path.join(root, "src"))):
    if not name.endswith((".cpp", ".h")): continue
    text = open(os.path.join(root, "src", name), encoding="utf-8").read()
    for k, en in re.findall(r'\bTRA?\("([\w.]+)",\s*"((?:[^"\\]|\\.)*)"\)', text): code.setdefault(k, set()).add(en)
    if name == "menu.cpp":
        for k, en in re.findall(r'"((?:key|pad)\.\w+)", L"((?:[^"\\]|\\.)*)"', text): code.setdefault(k, set()).add(en)
plain = lambda t: re.sub(r"\\u([0-9A-Fa-f]{4})", lambda x: chr(int(x.group(1), 16)), t).replace('\\"', '"').replace("\\\\", "\\")
bad = [k for k, v in code.items() if len(v) > 1]
if bad: sys.exit("one key, two English texts: %s" % bad)
en = {k: plain(next(iter(v))) for k, v in code.items()}
places = lambda t: re.findall(r"%[0-9.\-+#lh]*[a-zA-Z%]", t)
note = ["; SpeedForce - texts. For another language copy this file (fr.txt), give it a language.name and translate what is right of the =.",
        "; Keep things like %d and %.0f as they are. A line that is missing stays English. Choose the language in the settings menu."]

# English is what stands in the code and in settings.py. tools/texts_XX.txt has everything for one other language, the settings menu too. Nothing may
# be missing, and every % place and every value of a choice has to be the English one.
def english():  # key -> text, in the order of the file
    out = {k: en[k] for k in sorted(en)}
    for n, c in enumerate(CATS): out["menu.category%d" % n] = c
    for cat in range(len(CATS)):
        for s in S:
            if s["cat"] != cat: continue
            k = "menu.%s.%s" % (s["sec"], s["key"])
            out[k] = s["en"]
            if s["hen"]: out[k + ".help"] = s["hen"]
            if s["choices"]: out[k + ".choices"] = "|".join("%s=%s" % (c[0], c[1]) for c in s["choices"])
    return out
want = english()
def language(lang, head, texts):
    o = note + ["language.name = " + head[0], "language.comma = " + head[1], ""]
    for k, e in want.items():
        if k == "menu.category0": o += ["", "; the settings menu"]
        o.append("%s = %s" % (k, texts.get(k, e)))
    write(os.path.join(root, "lang", lang + ".txt"), "\n".join(o) + "\n", nl="\r\n", enc="utf-8-sig")
language("en", ("English", "0"), want)
for lang in ("de", "fr", "es", "ru", "zh-CN"):
    raw = {}
    for line in open(os.path.join(here, "texts_%s.txt" % lang), encoding="utf-8"):
        if " = " not in line or line.startswith("#"): continue
        k, v = line.rstrip("\r\n").split(" = ", 1)
        if k in raw: sys.exit("texts_%s.txt: %s twice" % (lang, k))
        raw[k] = v
    colours, used, out = raw.pop("colours"), {"language.name", "language.comma", "suffix.pad", "suffix.key"}, {}
    for k in want:
        m = re.match(r"(menu\.controls\.\w+)_(pad|key)(\.help)?$", k)
        src = m[1] + (m[3] or "") if m else k
        if src not in raw: continue
        used.add(src)
        out[k] = raw[src].replace("{colours}", colours) + (" " + raw["suffix." + m[2]] if m and not m[3] else "")
    miss, old = [k for k in want if k not in out], [k for k in raw if k not in used]
    wrong = [k for k in out if not k.endswith(".help") and places(out[k]) != places(want[k]) and not k.startswith("menu.") or (k in en and places(out[k]) != places(en[k]))]
    values = lambda t: [c.split("=")[0] for c in t.split("|")]
    wrong += [k for k in out if k.endswith(".choices") and values(out[k]) != values(want[k])]
    if miss or old or wrong: print("texts_%s.txt: missing" % lang, miss, "not used", old, "wrong places or values", wrong)
    if (miss or old or wrong) and "--strict" in sys.argv: sys.exit(1)
    language(lang, (raw["language.name"], raw["language.comma"]), out)
print("menu: %d entries in %d categories; %d texts" % (sum(1 for s in S if s["cat"] >= 0), len(CATS), len(en)))
