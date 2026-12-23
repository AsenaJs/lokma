//! Whether the program can run a script that lies on disk, which only the command line of the runtime does: `fork` of
//! `node:child_process` and of `node:cluster`, and a child that gets `BUN_BE_BUN=1`. The words of the files that are run
//! say it. **In doubt, it can.**

use bun_core::strings;
use lokma_cut::identifiers;

/// The word that says that the program can run a script on disk, and where it stands.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct ScriptRunner {
    pub word: &'static str,
    /// The index of the text in the order in which the texts were given.
    pub text: usize,
    /// Both count from 1.
    pub line: u32,
    pub column: u32,
}

/// The first place of a word. A line comment, such as the path that the bundler writes above each module, is named only
/// where the word stands nowhere else.
#[derive(Default)]
struct Place {
    found: Option<(ScriptRunner, bool)>,
}

impl Place {
    fn offer(&mut self, word: &'static str, index: usize, text: &[u8], found: &[u8]) {
        if self.found.is_some_and(|(_, is_in_comment)| !is_in_comment) {
            return;
        }
        let before = &text[..found.as_ptr().addr() - text.as_ptr().addr()];
        let start = strings::last_index_of_char(before, b'\n').map_or(0, |end| end + 1);
        let is_in_comment = before[start..].trim_ascii_start().starts_with(b"//");
        if self.found.is_some() && is_in_comment {
            return;
        }
        let number = |count: usize| u32::try_from(count + 1).unwrap_or(u32::MAX);
        let runner = ScriptRunner {
            word,
            text: index,
            line: number(strings::count_char(before, b'\n')),
            column: number(before.len() - start),
        };
        self.found = Some((runner, is_in_comment));
    }
}

/// `texts`: every file that the executable runs. `BUN_BE_BUN` says it alone. `fork` says it where one of the files also
/// names `child_process` or `cluster`.
pub fn runs_scripts_on_disk<'a>(texts: impl IntoIterator<Item = &'a [u8]>) -> Option<ScriptRunner> {
    let mut be_bun = Place::default();
    let mut fork = Place::default();
    let mut can_name_fork = false;
    for (index, text) in texts.into_iter().enumerate() {
        for word in identifiers(text) {
            match word {
                b"BUN_BE_BUN" => be_bun.offer("BUN_BE_BUN", index, text, word),
                b"fork" => fork.offer("fork", index, text, word),
                b"child_process" | b"cluster" => can_name_fork = true,
                _ => {}
            }
        }
    }
    let fork = fork.found.filter(|_| can_name_fork);
    be_bun.found.or(fork).map(|(runner, _)| runner)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn runner(texts: &[&str]) -> Option<(&'static str, usize, u32, u32)> {
        runs_scripts_on_disk(texts.iter().map(|text| text.as_bytes()))
            .map(|found| (found.word, found.text, found.line, found.column))
    }

    #[test]
    fn fork_with_one_of_its_modules_runs_scripts() {
        for text in [
            r#"import { fork } from "node:child_process";"#,
            r#"import { fork as start } from "child_process";"#,
            r#"const { fork } = require("child_process");"#,
            r#"import cluster from "node:cluster"; cluster.fork();"#,
            r#"require("cluster").fork()"#,
            r#"import*as c from"child_process";c.fork("./a.js")"#,
            r#"process.getBuiltinModule("child_process")["fork"]"#,
        ] {
            assert_eq!(runner(&[text]).map(|found| found.0), Some("fork"), "{text}");
        }
    }

    #[test]
    fn the_two_words_may_stand_in_two_files() {
        let texts = [r#"export { spawn } from "child_process";"#, "run.fork(1);"];
        assert_eq!(runner(&texts), Some(("fork", 1, 1, 5)));
    }

    #[test]
    fn be_bun_runs_scripts_by_itself() {
        for text in [
            r#"spawn(process.execPath, [file], { env: { BUN_BE_BUN: "1" } })"#,
            r#"process.env.BUN_BE_BUN = "1""#,
            r#"env["BUN_BE_BUN"]"#,
        ] {
            assert_eq!(
                runner(&[text]).map(|found| found.0),
                Some("BUN_BE_BUN"),
                "{text}"
            );
        }
    }

    #[test]
    fn a_part_of_a_word_or_one_word_alone_says_nothing() {
        for text in [
            "",
            r#"import { spawn } from "node:child_process"; spawn("ls")"#,
            "tree.fork()",
            r#"import cluster from "node:cluster"; cluster.isPrimary"#,
            r#"require("child_process").forkSync; forked(); _fork(); fork_(); $fork()"#,
            r#"import slot from "cluster_key_slot"; fork()"#,
            "BUN_BE_BUNS; XBUN_BE_BUN",
        ] {
            assert_eq!(runner(&[text]), None, "{text}");
        }
    }

    #[test]
    fn the_place_is_outside_of_the_comments_where_there_is_one() {
        let text =
            "// node_modules/fork/index.js\nvar a = 1;\n  cp.fork(a); require(\"child_process\")";
        assert_eq!(runner(&[text]), Some(("fork", 0, 3, 6)));
        let only = ["// src/fork.ts\nimport \"child_process\";"];
        assert_eq!(runner(&only), Some(("fork", 0, 1, 8)));
        let later = ["// fork\n", "a.fork(); cluster"];
        assert_eq!(runner(&later), Some(("fork", 1, 1, 3)));
    }
}
