import pathlib
import subprocess
import sys
import tempfile
import unittest


class ShellComments(unittest.TestCase):
    def check_script(self, source, expected=(), suffix=".sh"):
        with tempfile.TemporaryDirectory() as directory:
            script = pathlib.Path(directory) / ("example" + suffix)
            script.write_text(source)
            checker = pathlib.Path(__file__).with_name("comments.py")
            result = subprocess.run([sys.executable, "-I", checker, script], capture_output=True, text=True)
            self.assertEqual(result.returncode, int(bool(expected)), result.stderr or result.stdout)
            self.assertEqual(result.stdout.splitlines(), [
                *(f"error: a comment: {script}:{line}: {comment}" for line, comment in expected),
                f"1 files, {len(expected)} comments",
            ])

    def test_leading_notices(self):
        for suffix in (".c", ".js"):
            self.check_script("/* Copyright (C) 2024 Example Corp. */\n// SPDX-License-Identifier: MIT\n", suffix=suffix)
            self.check_script("// SPDX-FileCopyrightText: 2025 Example\n// SPDX-License-Identifier: MIT OR Apache-2.0\n", suffix=suffix)
            self.check_script("// SPDX-License-Identifier: MIT check later", [(1, "// SPDX-License-Identifier: MIT check later")], suffix)
            self.check_script("// check license later\n", [(1, "// check license later")], suffix)
            self.check_script("int n; // check license later\n", [(1, "// check license later")], suffix)
            self.check_script("int n;\n/* Copyright 2024 Example */", [(2, "/* Copyright 2024 Example */")], suffix)
            self.check_script("// SPDX-License-Identifier: MIT\n// licence note", [(2, "// licence note")], suffix)

    def test_leading_script_notice(self):
        for suffix in (".js", ".mjs", ".ts"):
            self.check_script("#!/usr/bin/env node\n// SPDX-License-Identifier: MIT\nconst n = 1;", suffix=suffix)
            self.check_script("#!/usr/bin/env node\n// license note", [(2, "// license note")], suffix)

    def test_license_declarations(self):
        for suffix in (".c", ".js"):
            self.check_script("/* Licensed under the Apache License, Version 2.0 */\n", suffix=suffix)
            self.check_script("// Licensed under the MIT License.\n", suffix=suffix)
            self.check_script("// Licensed under review\n", [(1, "// Licensed under review")], suffix)
            self.check_script("int n; // Licensed under the MIT License.", [(1, "// Licensed under the MIT License.")], suffix)

    def test_spread_regexp(self):
        for suffix in (".js", ".mjs", ".ts"):
            self.check_script(r"async function f() { return [...await /\//.exec(s)]; }", suffix=suffix)
            self.check_script(r"const items = [.../\//.exec(s)]; // note", [(1, "// note")], suffix)

    def test_contextual_of(self):
        self.check_script("const of = 4; const x = of / 2; // note", [(1, "// note")], ".js")
        self.check_script(r"for (const x of /\//.exec(s)) {}", suffix=".js")
        self.check_script(r"for await (const x of /\//.exec(s)) {}", suffix=".mjs")
        self.check_script("for (const of of arr) { use(of / 2); // note\n}", [(1, "// note")], ".js")

    def test_regexp_after_condition(self):
        for prefix in ("if (ok)", "while (f(x))", "for (const v of xs)", "for await (const v of xs)", "with (o)"):
            self.check_script(prefix + " /[//]/.test(s);", suffix=".js")
        for prefix in ("f(n)", "o.if(n)", "o?.while(n)", "(n + 1)"):
            self.check_script(prefix + " / d; // note", [(1, "// note")], ".js")

    def test_statement_block_and_object_literal(self):
        for suffix in (".js", ".ts"):
            self.check_script("if (ok) {} /[//]/.test(s);", suffix=suffix)
            self.check_script("const ratio = {} / 2; // note", [(1, "// note")], suffix)

    def test_contextual_identifiers(self):
        for name in ("yield", "await"):
            self.check_script(f"var {name} = 4; var ratio = {name} / 2; // note", [(1, "// note")], ".js")
        self.check_script(r"function* f() { yield /\//.exec(s); }", suffix=".js")
        self.check_script("const face = '🌙'; // note", [(1, "// note")], ".js")

    def test_postfix_assertion(self):
        self.check_script("const ratio = n! / d; // note", [(1, "// note")], ".ts")
        self.check_script("const ratio = (n!)! / d; // note", [(1, "// note")], ".ts")
        self.check_script(r"const missing = !/\//.test(s);", suffix=".ts")

    def test_statement_prefixes(self):
        self.check_script("if (ok) f(); else /[//]/.test(s);", suffix=".js")
        self.check_script("do /[//]/.test(s); while (ok);", suffix=".js")
        self.check_script("const ratio = o?.else / d; // note", [(1, "// note")], ".js")

    def test_c_line_splicing(self):
        self.check_script("int x; /\\\n/ note\nint y; /\\\n* block *\\\n/\n// last", [(1, "// note"), (3, "/* block */"), (6, "// last")], ".c")
        self.check_script('const char *s = "/\\\n/ text";\n// note', [(3, "// note")], ".h")

    def test_c_prefixed_literals(self):
        self.check_script("int a = u8'a'; /* note */ int b = u8'b';", [(1, "/* note */")], ".c")
        self.check_script("int a = u8'/'; int x = 0b11'00;", suffix=".c")

    def test_case_inside_substitution(self):
        self.check_script("echo \"$(case x in x) echo ok # note\n"
                          ";; esac)\" # after", [(1, "# note"), (2, "# after")])
        self.check_script('echo "$(case "$v" in (x|y) echo "# text";; *) echo other;; esac) # text"')
        self.check_script('echo "$(echo case) # text"')

    def test_digit_separators(self):
        self.check_script("int a = 0b1'000; /* note */ int b = 0B1'001;", [(1, "/* note */")], ".c")
        self.check_script("double a = 0x1.A'Bp2; /* note */ double b = 1e1'2;", [(1, "/* note */")], ".c")
        self.check_script("int a = 1'000; /* note */ int b = 2'000;", [(1, "/* note */")], ".c")
        self.check_script("int a = 0xA'B; /* note */ int b = 0xC'D;", [(1, "/* note */")], ".h")
        self.check_script("int a = 1'000; int b = '/';", suffix=".c")

    def test_keyword_properties(self):
        for suffix in (".js", ".mjs", ".ts"):
            self.check_script("const a = obj.return / d; // note", [(1, "// note")], suffix)
            self.check_script("const b = obj?.throw / d; // note", [(1, "// note")], suffix)
            self.check_script("const c = obj.  case / d; // note", [(1, "// note")], suffix)
            self.check_script(r"function f() { return /\//.test(obj?.return); }", suffix=suffix)

    def test_template_substitutions(self):
        for suffix in (".js", ".ts", ".mjs"):
            self.check_script("const s = `// text ${value /* note */}`;", [(1, "/* note */")], suffix)
            self.check_script("const s = `${{a: `b ${x // nested\n}`}.a} /* text */`;", [(1, "// nested")], suffix)
            self.check_script(r"const s = `\${x /* text */} ${/}/.test('}')} // text`;", suffix=suffix)

    def test_postfix_division(self):
        for op in ("++", "--"):
            self.check_script("const ratio = n" + op + " / d; // note", [(1, "// note")], ".js")

    def test_python_shebang_position(self):
        self.check_script("#!/usr/bin/python3\nx = 1 #! inline\n#! later\n", [(2, "#! inline"), (3, "#! later")], ".py")
        self.check_script("  #! indented\n", [(1, "#! indented")], ".py")

    def test_comments_after_punctuation(self):
        for suffix in (".js", ".ts", ".mjs"):
            self.check_script("const x = /* note */ 1;\nf( // note\n1);", [(1, "/* note */"), (2, "// note")], suffix)

    def test_regular_expressions(self):
        for suffix in (".js", ".ts", ".mjs"):
            self.check_script(r"const slash = /\//; const path = /[//]/;", suffix=suffix)
            self.check_script(r"function f() { return /\//; } // note", [(1, "// note")], suffix)
            self.check_script("let ratio = a / b; // note", [(1, "// note")], suffix)

    def test_comments_at_word_boundaries(self):
        self.check_script(
            "#!/bin/sh\necho ok # explanation\n  # full line\ntrue;# after operator\n"
            "echo '# literal'\t# trailing\n#! later\n#define text\necho ok #include\n",
            [(2, "# explanation"), (3, "# full line"), (4, "# after operator"),
             (5, "# trailing"), (6, "#! later"), (7, "#define text"), (8, "#include")],
        )

    def test_literal_hashes(self):
        self.check_script(
            "#!/usr/bin/env bash\n"
            "echo '# quoted' \"also # quoted\" \\#escaped word#suffix key=#value\n"
            "echo $'escaped \\' # quoted'\n"
            "echo $# ${#arg} ${arg#prefix} ${arg##*/} ${arg:-#} ${arg:-a # b}\n"
            "echo \"escaped \\\" # still quoted\" foo\\ #attached\n"
            "echo 'multiple\n"
            "# lines' \"more\n"
            "# lines\"\n"
            "echo word\\\n"
            "#suffix\n"
            "echo $((1 << 3)) 16#ff\n"
            "cat <<< '# here string'\n"
        )

    def test_nested_commands_and_continuations(self):
        self.check_script(
            "echo \"$(echo \"a # b\" # inner\n"
            ")\" # outer\n"
            "echo \\\n"
            "# continued\n",
            [(1, "# inner"), (2, "# outer"), (4, "# continued")],
        )

    def test_shifts_are_not_heredocs(self):
        self.check_script(
            "echo \"$((1 << (2 + 1)))\" # after expansion\n"
            "((n <<= 1)) # after shift\n"
            "echo ok # visible\n",
            [(1, "# after expansion"), (2, "# after shift"), (3, "# visible")],
        )

    def test_adjacent_posix_subshells(self):
        self.check_script("#!/bin/sh\n((echo ok\n# hidden\n))\n", [(3, "# hidden")])
        self.check_script("#!/bin/sh\necho $((1 << 3))\n")

    def test_continued_delimiter(self):
        self.check_script("cat <<EO\\\nF # opener\n# data\nEOF\n# after\n", [(2, "# opener"), (5, "# after")])
        self.check_script("cat <<E\\\nO\\\nF\n# data\nEOF\n# after\n", [(6, "# after")])

    def test_quoted_default(self):
        self.check_script("echo \"${name:-don't}\"\n# note\n", [(2, "# note")])
        self.check_script("echo \"${name:-${other:-don't}}\" # note\n", [(1, "# note")])
        self.check_script("echo ${name:-'a } # b'} # note\n", [(1, "# note")])
        self.check_script("echo \"${name#'a } # b'}\" # note\n", [(1, "# note")])

    def test_continued_terminator(self):
        self.check_script("cat <<EOF\nEO\\\nF\n# note\n", [(4, "# note")])
        self.check_script("cat <<'EOF'\nEO\\\nF\n# data\nEOF\n# note\n", [(6, "# note")])
        self.check_script("cat <<EOF\nword\\\nEOF\n# data\nEOF\n# note\n", [(6, "# note")])
        self.check_script("cat <<EOF\nword\\\\\nEOF\n# note\n", [(4, "# note")])
        self.check_script("cat <<\\\nEOF\n# data\nEOF\n# note\n", [(5, "# note")])

    def test_bash_array_shift(self):
        self.check_script("a[1<<2]=ok\n# note\n", [(2, "# note")])
        self.check_script("a[1 << 2]+=ok # note\n", [(1, "# note")])
        self.check_script("cat <<2]=ok\n# data\n2]=ok\n# note\n", [(4, "# note")])

    def test_delimiter_quote_removal(self):
        self.check_script("cat <<\"\\$END\"\n# data\n$END\n# note\n", [(4, "# note")])
        self.check_script("cat <<\"\\`END\"\n# data\n`END\n# note\n", [(4, "# note")])
        self.check_script("cat <<'\\$END'\n# data\n\\$END\n# note\n", [(4, "# note")])
        self.check_script("cat <<\"\\x\"\n# data\n\\x\n# note\n", [(4, "# note")])

    def test_heredocs(self):
        self.check_script(
            "cat <<'END' # opener\n# data\necho # data\nEND\n"
            'cat <<A <<-"B"\n# first\nA\n\t# second\n\tB\n'
            "cat <<\\DONE\n# literal\nDONE\necho ok # after\n",
            [(1, "# opener"), (13, "# after")],
        )


if __name__ == "__main__":
    unittest.main()
