"""Code comments are not allowed in the port. usage: comments.py [file or folder]..., without words jsc/ and tests/jsc/

Allowed: doc comments (`///`, `//!`, `/** */`), the first line of a script (`#!`), a head with a licence."""
import io, json, os, pathlib, re, subprocess, sys, tokenize
from bisect import bisect_right

top = pathlib.Path(__file__).resolve().parents[2]
C = re.compile(r"(?:\b\d|\.\d)(?:[eEpP][+-]|[\w.]|'[\w])*|" r'"(?:\\.|[^"\\\n])*"|(?:u8|[uUL])?\'(?:\\.|[^\'\\\n])*\'|`(?:\\.|[^`\\])*`|/\*.*?\*/|//[^\n]*', re.S)
HEREDOC = re.compile(r"""<<(-?)[ \t]*((?:[^ \t;&|()<>'"\\]|\\.|'[^']*'|"(?:\\.|[^"\\])*")+)""")


def js_comments(files):
    paths = [path for path in files if path.suffix in (".js", ".mjs", ".ts")]
    if not paths:
        return {}
    inputs = [(str(path), path.read_text(errors="replace")) for path in paths]
    cmd = ["bun", "--no-install", str(top / "tools/jsc-comments.ts")]
    if "LOKMA" in os.environ:
        cmd[:0] = [str(pathlib.Path(os.environ["LOKMA"]) / "tools/limited"), "run"]
    ranges = json.loads(subprocess.check_output(cmd, input=json.dumps(inputs).encode()))
    return dict(zip(paths, ranges, strict=True))


def delimiter_word(word):
    def unquote(match):
        if match[1] is not None:
            return match[1]
        if match[2] is not None:
            return match[2]
        return re.sub(r'\\([$`"\\])', r'\1', match[3])

    return re.sub(r'''\\(.)|'([^']*)'|"((?:\\.|[^"\\])*)"''', unquote, word)


def shell_comments(text):
    """A hash starts a comment only at the beginning of an unquoted shell word."""
    posix = re.match(r"^#![^\n]*\b(?:sh|dash)(?:\s|$)", text)
    stack = []
    pending = []
    bodies = []
    boundary = True
    lines = enumerate(text.split("\n"), 1)
    for number, line in lines:
        if bodies:
            delimiter, strip_tabs, quoted = bodies[0]
            while not quoted and (len(line) - len(line.rstrip("\\"))) % 2:
                number, tail = next(lines, (number, ""))
                line = line[:-1] + tail
            if (line.lstrip("\t") if strip_tabs else line) == delimiter:
                bodies.pop(0)
            continue
        if number == 1 and line.startswith("#!"):
            continue
        i = 0
        continued = False
        while i < len(line):
            char = line[i]
            context = stack[-1] if stack else None
            if char == context or (context == "quoted_default" and char == "}") or (context == "ansi" and char == "'"):
                stack.pop()
                boundary = False
            elif context == "'":
                pass
            elif char == "\\":
                i += 1
                continued = i == len(line)
                if not continued:
                    boundary = False
            elif context == "ansi":
                pass
            elif context != '"' and line.startswith("$'", i):
                stack.append("ansi")
                i += 1
            elif line.startswith("$((", i) or (not posix and context not in ('"', "}", "quoted_default") and line.startswith("((", i)):
                stack.extend(["arithmetic", "arithmetic"])
                i += 2 if char == "$" else 1
            elif line.startswith("$(", i):
                stack.append(")")
                boundary = True
                i += 1
            elif line.startswith("${", i):
                quoted = context in ('"', "quoted_default")
                default = re.match(r"(?:[a-zA-Z_]\w*|\d+|[@*#?$!-]):?[-+=?]", line[i + 2:])
                stack.append("quoted_default" if quoted and default else "}")
                i += 1
            elif char == "`":
                stack.append(char)
                boundary = True
            elif context == '"' or (context == "quoted_default" and char == "'"):
                pass
            elif char in "'\"":
                stack.append(char)
            elif context in ("}", "quoted_default"):
                pass
            elif context == "]":
                if char == "[":
                    stack.append("]")
            elif char == "[" and not posix and re.search(r"(?:^|[\s;&|()])[a-zA-Z_]\w*$", line[:i]) and re.match(r"\[[^\]]+\]\+?=", line[i:]):
                stack.append("]")
            elif context == "arithmetic":
                if char == "(":
                    stack.append("arithmetic")
                elif char == ")":
                    stack.pop()
                    boundary = False
            elif context in (")", "case") and boundary and line.startswith("case", i) and re.match(r"case\s", line[i:]) and re.search(r"(?:^|[();&|]|\bthen|\bdo|\belse)\s*$", line[:i]):
                stack.append("case")
                i += 3
                boundary = False
            elif context == "case" and boundary and line.startswith("esac", i) and re.match(r"esac(?:$|[\s);&|])", line[i:]):
                stack.pop()
                i += 3
                boundary = False
            elif char == "(":
                stack.append("group")
                boundary = True
            elif char == ")" and context == "group":
                stack.pop()
                boundary = True
            elif char == "#" and boundary:
                yield number, line[i:].rstrip()
                break
            elif line.startswith("<<<", i):
                i += 2
                boundary = True
            elif line.startswith("<<", i) and re.fullmatch(r"<<-?[ \t]*\\", line[i:]):
                number, tail = next(lines, (number, ""))
                line = line[:-1] + tail
                continue
            elif line.startswith("<<", i) and (match := HEREDOC.match(line, i)) and not match[2].startswith("#"):
                while line[match.end():] == "\\":
                    number, tail = next(lines, (number, ""))
                    line = line[:-1] + tail
                    match = HEREDOC.match(line, i)
                delimiter = delimiter_word(match[2])
                pending.append((delimiter, bool(match[1]), delimiter != match[2]))
                i = match.end() - 1
                boundary = False
            else:
                boundary = char in " \t;&|()<>"
            i += 1
        if not continued:
            boundary = True
            if pending and (not stack or stack[-1] in ("case", ")", "`", "group")):
                bodies, pending = pending, []


def notice(word):
    body = word[2:-2] if word.startswith("/*") else word[2:]
    body = body.strip().lstrip("*").lstrip()
    if re.match(r"Licen[cs]ed under (?:the )?(?:Apache Licen[cs]e(?:,? Version)? 2\.0|MIT Licen[cs]e|(?:2|3)-Clause BSD Licen[cs]e)\b", body, re.I):
        return True
    identifier = r"[A-Za-z0-9][A-Za-z0-9.+-]*"
    if re.fullmatch(rf"SPDX-License-Identifier:[ \t]*\(*{identifier}\)*(?:[ \t]+(?:AND|OR|WITH)[ \t]+\(*{identifier}\)*)*", body):
        return True
    return re.match(
        r"(?:SPDX-FileCopyrightText:\s*(?:Copyright\s+)?|Copyright\s+)(?:\(c\)\s*|©\s*)?\d{4}\b[^\n]*[ \t]+\S+",
        body, re.I,
    )



def c_comments(text):
    splices = [match.start() - 2 * i for i, match in enumerate(re.finditer(r"\\\n", text))]
    text = text.replace("\\\n", "")
    previous = 0
    for each in C.finditer(text):
        if each[0].startswith(("//", "/*")):
            line = text.count("\n", 0, each.start()) + bisect_right(splices, each.start()) + 1
            yield line, each[0], bool(text[previous:each.start()].strip())
            previous = each.end()


def found_in(path, javascript):
    text = path.read_text(errors="replace") if path not in javascript else ""
    if path.suffix in (".c", ".h", ".def") or path in javascript:
        header = True
        for line, word, gap in javascript.get(path, c_comments(text)):
            if header and not gap and notice(word):
                continue
            header = False
            if not word.startswith(("///", "//!", "/**")):
                yield line, word
    elif path.suffix == ".py":
        for token in tokenize.generate_tokens(io.StringIO(text).readline):
            if token.type == tokenize.COMMENT and not (token.start == (1, 0) and token.string.startswith("#!")):
                yield token.start[0], token.string
    elif path.suffix == ".sh":
        yield from shell_comments(text)


files = []
for each in [pathlib.Path(name) for name in sys.argv[1:]] or [top / "jsc", top / "tests/jsc"]:
    files += sorted(path for path in each.rglob("*") if path.is_file() and "__pycache__" not in path.parts) if each.is_dir() else [each]
javascript = js_comments(files)
wrong = 0
for path in files:
    for number, word in found_in(path, javascript):
        wrong += 1
        print(f"error: a comment: {path.relative_to(top) if path.is_relative_to(top) else path}:{number}: {word.splitlines()[0][:120]}")
print(f"{len(files)} files, {wrong} comments")
sys.exit(1 if wrong else 0)
