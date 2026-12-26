//! `bun` in a text of Bun becomes `lokma`. Without anything of this crate, so that
//! `src/lokma/tests/stranger.sh` can test it alone.

/// Where people ask and report.
pub const ISSUES: &str = "https://github.com/AsenaJs/lokma/issues";

/// The address without a path is the front page of the documentation of Bun.
const DOCS: &[u8] = b"https://bun.com/docs";

/// Texts that are about Bun as a project, and the folder that `create` names, which keeps its name. The spaces keep the
/// columns.
const LINES: &[(&[u8], &[u8])] = &[
    (b"cd bun", b"cd bun"),
    (b"cd Bun", b"cd Bun"),
    (
        b"Learn more about Bun:            ",
        b"Learn more about Lokma:          ",
    ),
    (
        b"Join our Discord community:      ",
        b"Questions and bugs:              ",
    ),
    (b"https://bun.com/discord", ISSUES.as_bytes()),
    (b"Come hang out in bun's Discord: ", b"Questions and bugs: "),
    (b" in bun v", b" with the APIs of Bun v"),
    (
        b"[Bun](https://bun.com)",
        b"[Lokma](https://github.com/AsenaJs/lokma)",
    ),
    (
        b"Upgrade to latest version of Bun.",
        b"Say how Lokma is updated",
    ),
];

/// `text` with `bun` as a word replaced by `lokma`, `Bun` by `Lokma` and `bunx` by `lokma x`.
///
/// What is no name of the program stays: `Bun.serve`, `bun:sqlite`, `--bun`, `--target=bun`, `bunfig.toml`, addresses and
/// paths.
pub(crate) fn words(text: &[u8]) -> Vec<u8> {
    let mut out = Vec::with_capacity(text.len() + 64);
    let mut rest = text;
    let mut is_start = true;
    while let Some(&byte) = rest.first() {
        if let Some(escape) = length_of_escape(rest) {
            out.extend_from_slice(&rest[..escape]);
            rest = &rest[escape..];
            is_start = true;
            continue;
        }
        if let Some((from, to)) = LINES.iter().find(|(from, _)| rest.starts_with(from)) {
            out.extend_from_slice(to);
            rest = &rest[from.len()..];
            is_start = false;
            continue;
        }
        if rest.starts_with(DOCS) && is_end(&rest[DOCS.len()..]) {
            out.extend_from_slice(b"https://github.com/AsenaJs/lokma");
            rest = &rest[DOCS.len()..];
            is_start = false;
            continue;
        }
        let name = [
            (&b"bunx"[..], &b"lokma x"[..]),
            (b"bun", b"lokma"),
            (b"Bun", b"Lokma"),
        ]
        .into_iter()
        .find(|(from, _)| is_start && rest.starts_with(from) && is_end(&rest[from.len()..]));
        if let Some((from, to)) = name {
            out.extend_from_slice(to);
            rest = &rest[from.len()..];
            is_start = false;
            continue;
        }
        out.push(byte);
        rest = &rest[1..];
        is_start = !(byte.is_ascii_alphanumeric() || b"_-./@=:$\\".contains(&byte));
    }
    out
}

/// How long the color is that `text` begins with.
fn length_of_escape(text: &[u8]) -> Option<usize> {
    let codes = text.strip_prefix(b"\x1b[")?;
    let end = codes.iter().position(u8::is_ascii_alphabetic)?;
    Some(end + 3)
}

/// Whether a word ends where `rest` begins. A dot or a colon ends it only at the end of a sentence.
fn is_end(rest: &[u8]) -> bool {
    match rest {
        [] => true,
        [b'.' | b':', after @ ..] => after
            .first()
            .is_none_or(|byte| byte.is_ascii_whitespace() || *byte == 0x1b),
        [byte, ..] => !(byte.is_ascii_alphanumeric() || b"_-/@=".contains(byte)),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn said(text: &str) -> String {
        String::from_utf8(words(text.as_bytes())).unwrap()
    }

    #[test]
    fn the_program_calls_itself_lokma() {
        assert_eq!(
            said("This command updates Bun itself, and\nUse `bun update"),
            "This command updates Lokma itself, and\nUse `lokma update"
        );
        assert_eq!(
            said("Usage: bun build [flags]"),
            "Usage: lokma build [flags]"
        );
        assert_eq!(
            said("\x1b[1m\x1b[32mbun\x1b[0m run"),
            "\x1b[1m\x1b[32mlokma\x1b[0m run"
        );
        assert_eq!(
            said("Execute a file with Bun\n"),
            "Execute a file with Lokma\n"
        );
        assert_eq!(
            said("Use Bun's runtime. Made by Bun."),
            "Use Lokma's runtime. Made by Lokma."
        );
        assert_eq!(said("bunx prisma (bunx)"), "lokma x prisma (lokma x)");
        assert_eq!(
            said("`bun test`, \"bun fmt\""),
            "`lokma test`, \"lokma fmt\""
        );
    }

    #[test]
    fn what_is_no_name_of_the_program_stays() {
        for text in [
            "Bun.serve() and Bun.$`ls`",
            "import { test } from \"bun:test\"",
            "--bun --target=bun",
            "bunfig.toml, bun.lock, bun-types, bun-repl",
            "https://bun.com/docs/cli/run and node_modules/bun/x",
            "~/.bun/bin/bun",
            "a bundle",
            "\x1b[36mcd bun\x1b[0m\n",
        ] {
            assert_eq!(said(text), text);
        }
    }

    #[test]
    fn no_line_sends_people_to_the_project_of_bun() {
        let text = "\nLearn more about Bun:            \x1b[35mhttps://bun.com/docs\x1b[0m\nJoin our Discord community:      \x1b[34mhttps://bun.com/discord\x1b[0m\n";
        let expected = "\nLearn more about Lokma:          \x1b[35mhttps://github.com/AsenaJs/lokma\x1b[0m\nQuestions and bugs:              \x1b[34mhttps://github.com/AsenaJs/lokma/issues\x1b[0m\n";
        assert_eq!(said(text), expected);
    }
}
