"""Code comments are not allowed in the port. usage: comments.py [file or folder]..., without words jsc/ and tests/jsc/

Allowed: doc comments (`///`, `//!`, `/** */`), the first line of a script (`#!`), a head with a licence."""
import io, pathlib, re, shlex, sys, tokenize
from bisect import bisect_right

top = pathlib.Path(__file__).resolve().parents[2]
C = re.compile(r"(?:\d|\.\d)(?:[eEpP][+-]|[\w.]|'[\w])*|" r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|`(?:\\.|[^`\\])*`|/\*.*?\*/|//[^\n]*', re.S)
JS_TOKEN = re.compile(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|/\*.*?\*/|//[^\n]*|\.\.\.|\+\+|--|[\w$]+|\s+|.', re.S)
JS_REGEXP = re.compile(r"/(?![/*])(?:\\[^\n]|\[(?:\\[^\n]|[^\]\\\n])*\]|[^/\\\n\[])+/[a-z]*")
JS_TEMPLATE = re.compile(r"\\.|\$\{|`|[^\\`$]+|.", re.S)
HEREDOC = re.compile(r"""<<(-?)[ \t]*((?:[^ \t;&|()<>'"\\]|\\.|'[^']*'|"(?:\\.|[^"\\])*")+)""")


def js_comments(text, pos):
    substitutions = []
    template = False
    expression = True
    after_dot = False
    parentheses = []
    control = ""
    while pos < len(text):
        if template:
            token = JS_TEMPLATE.match(text, pos)
            if token[0] == "`":
                template = False
                expression = False
            elif token[0] == "${":
                substitutions.append(0)
                template = False
                expression = True
            pos = token.end()
            continue
        if expression and text[pos] == "/" and (literal := JS_REGEXP.match(text, pos)):
            pos = literal.end()
            expression = False
            continue
        token = JS_TOKEN.match(text, pos)
        pos = token.end()
        word = token[0]
        if word.isspace():
            continue
        if word.startswith(("//", "/*")):
            yield token
            continue
        if word == "`":
            template = True
        elif substitutions and word == "{":
            substitutions[-1] += 1
        elif substitutions and word == "}":
            if substitutions[-1]:
                substitutions[-1] -= 1
            else:
                substitutions.pop()
                template = True
        if word == "(":
            parentheses.append(control)
        if word == ")" and parentheses:
            expression = bool(parentheses.pop())
        elif word not in ("++", "--", "!"):
            keyword = not after_dot and word in ("return", "throw", "case", "yield", "await", "typeof", "void", "delete", "in", "else", "do", "instanceof", "default")
            for_of = word == "of" and not after_dot and parentheses and parentheses[-1] == "for" and not expression
            expression = keyword or for_of or word == "..." or word in "=(:,;&|?{[~^%*<>+-/"
        if not (control == "for" and word == "await"):
            control = word if not after_dot and word in ("if", "while", "for", "with", "switch", "catch") else ""
        after_dot = word == "."


def shell_comments(text):
    """A hash starts a comment only at the beginning of an unquoted shell word."""
    posix = re.match(r"^#![^\n]*\b(?:sh|dash)(?:\s|$)", text)
    stack = []
    pending = []
    bodies = []
    boundary = True
    for number, line in enumerate(text.split("\n"), 1):
        if bodies:
            delimiter, strip_tabs = bodies[0]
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
            if char == context or (context == "ansi" and char == "'"):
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
            elif line.startswith("$((", i) or (not posix and context not in ('"', "}") and line.startswith("((", i)):
                stack.extend(["arithmetic", "arithmetic"])
                i += 2 if char == "$" else 1
            elif line.startswith("$(", i):
                stack.append(")")
                boundary = True
                i += 1
            elif line.startswith("${", i):
                stack.append("}")
                i += 1
            elif char == "`":
                stack.append(char)
                boundary = True
            elif context == '"':
                pass
            elif char in "'\"":
                stack.append(char)
            elif context == "}":
                pass
            elif context == "arithmetic":
                if char == "(":
                    stack.append("arithmetic")
                elif char == ")":
                    stack.pop()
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
            elif line.startswith("<<", i) and (match := HEREDOC.match(line, i)) and not match[2].startswith("#"):
                pending.append((shlex.split(match[2])[0], bool(match[1])))
                i = match.end() - 1
                boundary = False
            else:
                boundary = char in " \t;&|()<>"
            i += 1
        if not continued:
            boundary = True
            if pending and (not stack or stack[-1] in (")", "`", "group")):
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



def found_in(path):
    text = path.read_text(errors="replace")
    if path.suffix in (".c", ".h", ".def", ".ts", ".js", ".mjs"):
        javascript = path.suffix in (".js", ".ts", ".mjs")
        splices = []
        if not javascript:
            splices = [match.start() - 2 * i for i, match in enumerate(re.finditer(r"\\\n", text))]
            text = text.replace("\\\n", "")
        header = len(text.partition("\n")[0]) if javascript and text.startswith("#!") else 0
        tokens = js_comments(text, header) if javascript else C.finditer(text)
        for each in tokens:
            word = each[0]
            if not word.startswith(("//", "/*")):
                continue
            if header is not None and not text[header:each.start()].strip() and notice(word):
                header = each.end()
                continue
            header = None
            if not word.startswith(("///", "//!", "/**")):
                yield text.count("\n", 0, each.start()) + bisect_right(splices, each.start()) + 1, word
    elif path.suffix == ".py":
        for token in tokenize.generate_tokens(io.StringIO(text).readline):
            if token.type == tokenize.COMMENT and not (token.start == (1, 0) and token.string.startswith("#!")):
                yield token.start[0], token.string
    elif path.suffix == ".sh":
        yield from shell_comments(text)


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
