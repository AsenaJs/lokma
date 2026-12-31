#!/usr/bin/env python3
"""make.py <src/quickjs>: writes jsc/builtins/builtin_texts.h out of jsc/builtins/*.js.

A text of the library is a function with its marks in front of it, as in JavaScriptCore:
    @alwaysInline            merged whatever it costs (InlineAttribute::Always)
    @linkTimeConstant        no property of a program's object: `@name` in another text reads it
The function becomes a method of a literal, so it has no `prototype` and is no constructor. All of them are strict code.
The spaces at the beginning of a line are left out; names stay, because a name costs nothing once the text is read.
"""
import re
import sys
from pathlib import Path

here = Path(sys.argv[1]).resolve() / "jsc/builtins"
MARKS = {"alwaysInline": 1, "linkTimeConstant": 2}
rows = []
for file in sorted(here.glob("*.js")):
    text = file.read_text()
    for unwanted in ("//", "/*", "\\\n", "`"):
        if unwanted in text:
            sys.exit(f"{file.name}: {unwanted!r} has no place in a text of the library")
    end = 0
    for found in re.finditer(r"((?:@\w+\n)*)function (\w+)(\(.*?\)\n\{\n.*?\n\})\n", text, re.S):
        if text[end:found.start()].strip():
            sys.exit(f"{file.name}: not read: {text[end:found.start()].strip()[:80]}")
        end = found.end()
        marks = [m[1:] for m in found[1].split()]
        flags = sum(MARKS[m] for m in marks)
        body = re.sub(r"\n\s*", "\n", found[3]).replace(")\n{\n", "){", 1).replace("\n}", "}").replace("{\n", "{")
        rows.append((file.stem, found[2], flags, "({" + found[2] + body + "})." + found[2]))
    if text[end:].strip():
        sys.exit(f"{file.name}: not read: {text[end:].strip()[:80]}")

out = ["/// The texts of the library that are written in JavaScript. Made by make.py out of *.js; a change belongs there.", "#pragma once",
       "enum { BuiltinText_alwaysInline = 1, BuiltinText_isLinkTimeConstant = 2 };",
       "typedef struct BuiltinText { const char *name, *text; uint16_t size; uint8_t flags; } BuiltinText;", "typedef enum BuiltinTextID {"]
out += [f"    BuiltinText_{file}_{name}," for file, name, _, _ in rows] + ["    numberOfBuiltinTexts", "} BuiltinTextID;", "static const BuiltinText builtinTexts[] = {"]
for file, name, flags, text in rows:
    quoted = text.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n")
    out.append(f'    {{ "{name}", "{quoted}", {len(text.encode())}, {flags} }},')
(here / "builtin_texts.h").write_text("\n".join(out + ["};", ""]))
print(len(rows), "functions,", sum(len(r[3].encode()) for r in rows), "bytes of text")
