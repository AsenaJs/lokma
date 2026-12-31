"""Code comments are not allowed in the port. usage: comments.py [file or folder]..., without words jsc/ and tests/jsc/

Allowed: doc comments (`///`, `//!`, `/** */`), the first line of a script (`#!`), a head with a licence."""
import io, pathlib, re, sys, tokenize

top = pathlib.Path(__file__).resolve().parents[2]
C = re.compile(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|`(?:\\.|[^`\\])*`|/\*.*?\*/|//[^\n]*', re.S)


def found_in(path):
    text = path.read_text(errors="replace")
    if path.suffix in (".c", ".h", ".def", ".ts", ".js", ".mjs"):
        for each in C.finditer(text):
            word = each[0]
            if word.startswith(("//", "/*")) and not word.startswith(("///", "//!", "/**")) and not re.search("copyright|licen[cs]e|SPDX", word, re.I):
                if not (path.suffix in (".js", ".ts", ".mjs") and re.search(r"[(=,:]\s*$", text[max(0, each.start() - 3):each.start()])):
                    yield text.count("\n", 0, each.start()) + 1, word
    elif path.suffix == ".py":
        for token in tokenize.generate_tokens(io.StringIO(text).readline):
            if token.type == tokenize.COMMENT and not token.string.startswith("#!"):
                yield token.start[0], token.string
    elif path.suffix == ".sh":
        for number, line in enumerate(text.splitlines(), 1):
            if re.match(r"\s*#(?!!|include|define|undef|if|else|endif|pragma)", line):
                yield number, line.strip()


files = []
for each in [pathlib.Path(name) for name in sys.argv[1:]] or [top / "jsc", top / "tests/jsc"]:
    files += sorted(path for path in each.rglob("*") if path.is_file() and "__pycache__" not in path.parts) if each.is_dir() else [each]
wrong = 0
for path in files:
    for number, word in found_in(path):
        wrong += 1
        print(f"error: a comment: {path.relative_to(top) if path.is_relative_to(top) else path}:{number}: {word.splitlines()[0][:120]}")
print(f"{len(files)} files, {wrong} comments")
sys.exit(1 if wrong else 0)
