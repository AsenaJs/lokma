//! What a program uses of the runtime, in the words that `scripts/build/lokma/cut-rules.ts` describes.

use bun_core::strings;

/// The words of a program, gathered use by use.
#[derive(Default)]
pub struct Words {
    words: Vec<Vec<u8>>,
    texts: Vec<Box<[u8]>>,
    makes_code_from_text: bool,
    reason_to_keep_all: Option<String>,
}

impl Words {
    /// The word of `name` as what `prefix` says, `i:` and `fs` for the module `fs`.
    pub fn add(&mut self, prefix: &[u8], name: &[u8]) {
        self.words.push([prefix, name].concat());
    }

    /// The program can use everything, and `reason` says why. The first reason is the one that is told.
    pub fn keep_all(&mut self, reason: String) {
        self.reason_to_keep_all.get_or_insert(reason);
    }

    /// A use that the reader of the bytecode reports. `kind` is an `LkUseKind` of `src/quickjs/uses.h`, in the order there.
    pub fn note(&mut self, kind: u32, name: &[u8]) {
        match kind {
            0 | 7 => self.add_path(name),
            1 => self.add_all_of(name),
            2 => self.add_module(name),
            3 | 4 => self.add(b"i:", b"*"),
            5 => self.texts.push(name.into()),
            8 => self.makes_code_from_text = true,
            _ => self.keep_all(String::from_utf8_lossy(name).into_owned()),
        }
    }

    /// Every word of the program, or why it can use everything.
    ///
    /// Code that is made from text (`eval`, `Function`) can name whatever a text of the program says: each name in one
    /// counts as a global, as a member and as a module, and each run that can be the specifier of a module as that module.
    pub fn finish(mut self) -> Result<Vec<Vec<u8>>, String> {
        if let Some(reason) = self.reason_to_keep_all.take() {
            return Err(reason);
        }
        if self.makes_code_from_text {
            for text in core::mem::take(&mut self.texts) {
                self.add_module(&text);
                for name in identifiers(&text) {
                    for prefix in [
                        &b"g:"[..],
                        b"n:",
                        b"p:Bun.",
                        b"p:process.",
                        b"p:console.",
                        b"i:",
                    ] {
                        self.add(prefix, name);
                    }
                }
                for specifier in specifiers(&text) {
                    self.add_module(specifier);
                }
            }
        }
        Ok(self.words)
    }

    /// An import of `specifier`. A native add-on is loaded as `process.dlopen` loads it.
    fn add_module(&mut self, specifier: &[u8]) {
        if specifier.ends_with(b".node") {
            self.add(b"p:", b"process.dlopen");
        }
        self.add(b"i:", without_node(specifier));
    }

    /// A use of what lies under a path of names below the global object, `Bun.serve`.
    pub fn add_path(&mut self, path: &[u8]) {
        let (first, rest) = strings::split_once_char(path, b'.').unwrap_or((path, b""));
        self.add(b"g:", first);
        self.add(b"n:", first);
        self.makes_code_from_text |= matches!(first, b"eval" | b"Function");
        if !rest.is_empty() && matches!(first, b"Bun" | b"process" | b"console") {
            let member = strings::split_once_char(rest, b'.').map_or(rest, |(member, _)| member);
            self.add(b"p:", &[first, b".", member].concat());
        }
    }

    fn add_all_of(&mut self, path: &[u8]) {
        match path {
            b"" => {
                self.add(b"g:", b"*");
                self.add(b"n:", b"*");
                for holder in [&b"Bun"[..], b"process", b"console"] {
                    self.add_all_of(holder);
                }
            }
            b"Bun" | b"process" | b"console" => {
                self.add(b"g:", path);
                self.add(b"p:", &[path, b".*"].concat());
            }
            _ => self.add_path(path),
        }
    }
}

fn without_node(specifier: &[u8]) -> &[u8] {
    specifier.strip_prefix(b"node:").unwrap_or(specifier)
}

/// The names in a text of a program. A name with a letter outside of ASCII is none of the runtime.
pub fn identifiers(text: &[u8]) -> impl Iterator<Item = &[u8]> {
    text.split(|byte| !byte.is_ascii_alphanumeric() && !matches!(byte, b'_' | b'$'))
        .filter(|word| word.first().is_some_and(|first| !first.is_ascii_digit()))
}

/// Whether a text of a program reads `constructor` from a function that stands right there, `(async () => {}).constructor`.
/// That is `Function` or one of its kind, without its name. An object that stands there counts too.
pub fn takes_constructor_of_function(text: &[u8]) -> bool {
    identifiers(text)
        .filter(|word| *word == b"constructor")
        .any(|word| {
            let at = word.as_ptr().addr() - text.as_ptr().addr();
            let Some(holder) = text[..at].trim_ascii_end().strip_suffix(b".") else {
                return false;
            };
            let mut holder = holder.trim_ascii_end();
            while let Some(inner) = holder.strip_suffix(b")") {
                holder = inner.trim_ascii_end();
            }
            holder.ends_with(b"}")
        })
}

/// The runs of a text that can be the specifier of a module of the runtime, as `bun:sqlite` or `node:fs/promises`.
fn specifiers(text: &[u8]) -> impl Iterator<Item = &[u8]> {
    text.split(|byte| {
        !byte.is_ascii_alphanumeric()
            && !matches!(byte, b'_' | b'$' | b':' | b'/' | b'.' | b'-' | b'@')
    })
    .filter(|run| !run.is_empty())
}

#[cfg(test)]
mod tests {
    use super::*;

    const PATH: u32 = 0;
    const ALL_OF: u32 = 1;
    const MODULE: u32 = 2;
    const ANY_MODULE: u32 = 3;
    const ANY_IMPORT: u32 = 4;
    const TEXT: u32 = 5;
    const EVERYTHING: u32 = 6;
    const CALL: u32 = 7;
    const RUNS_TEXT: u32 = 8;

    /// Stands for the kernel of `bun_highway`, which this crate's test binary does not have. `bun_highway` passes a slice.
    #[unsafe(no_mangle)]
    unsafe extern "C" fn highway_index_of_char(
        haystack: *const u8,
        len: usize,
        needle: u8,
    ) -> usize {
        let haystack = unsafe { core::slice::from_raw_parts(haystack, len) };
        haystack.iter().position(|&it| it == needle).unwrap_or(len)
    }

    fn words(uses: &[(u32, &str)]) -> Vec<String> {
        let mut words = Words::default();
        for &(kind, name) in uses {
            words.note(kind, name.as_bytes());
        }
        words
            .finish()
            .unwrap()
            .into_iter()
            .map(|word| String::from_utf8(word).unwrap())
            .collect()
    }

    fn says(words: &[String], word: &str) -> bool {
        words.iter().any(|one| one == word)
    }

    #[test]
    fn a_name_that_is_known_only_at_run_time_can_be_every_module() {
        for kind in [ANY_MODULE, ANY_IMPORT] {
            assert_eq!(words(&[(kind, "")]), ["i:*"]);
        }
    }

    #[test]
    fn a_text_of_code_names_modules_as_they_are_written() {
        for eval in ["eval", "Function"] {
            let words = words(&[
                (PATH, eval),
                (TEXT, "require('bun:sqlite').Database"),
                (TEXT, "await import(\"node:fs/promises\")"),
                (TEXT, "require(`string_decoder`); require('@scope/a-b')"),
            ]);
            for word in [
                "i:bun:sqlite",
                "i:fs/promises",
                "i:string_decoder",
                "i:@scope/a-b",
                "g:Database",
                "n:Database",
                "p:Bun.require",
            ] {
                assert!(says(&words, word), "{word} with {eval}");
            }
        }
    }

    #[test]
    fn a_native_add_on_counts_as_process_dlopen() {
        let loads: [&[(u32, &str)]; 3] = [
            &[(MODULE, "./plugin.node")],
            &[(PATH, "eval"), (TEXT, "require('./plugin.node')")],
            &[(PATH, "Function"), (TEXT, "./plugin.node")],
        ];
        for uses in loads {
            assert!(says(&words(uses), "p:process.dlopen"), "{uses:?}");
        }
        for uses in [
            &[(MODULE, "node:fs")][..],
            &[(MODULE, "./node.js"), (TEXT, "./plugin.node")],
        ] {
            assert!(!says(&words(uses), "p:process.dlopen"), "{uses:?}");
        }
    }

    #[test]
    fn the_constructor_of_a_function_is_function_without_its_name() {
        for text in [
            "(()=>{}).constructor('return 42')()",
            "const Make = Object.getPrototypeOf(async function () {})\n  .constructor;",
            "(function*(){}).constructor",
        ] {
            assert!(takes_constructor_of_function(text.as_bytes()), "{text}");
        }
        for text in [
            "class A { constructor() {} }",
            "new this.constructor(1)",
            "error.constructor.name",
            "(a).constructor",
            "constructor",
        ] {
            assert!(!takes_constructor_of_function(text.as_bytes()), "{text}");
        }
    }

    #[test]
    fn a_global_counts_as_the_native_one_too() {
        assert_eq!(
            words(&[(PATH, "WebSocket")]),
            ["g:WebSocket", "n:WebSocket"]
        );
        assert!(says(&words(&[(ALL_OF, "")]), "n:*"));
        assert!(!says(&words(&[(ALL_OF, "Bun")]), "n:*"));
    }

    #[test]
    fn a_text_counts_only_where_code_is_made_from_text() {
        let words = words(&[(MODULE, "node:fs"), (TEXT, "bun:sqlite")]);
        assert_eq!(words, ["i:fs"]);
    }

    #[test]
    fn a_call_is_a_use_of_its_name() {
        assert_eq!(words(&[(CALL, "Bun.serve")]), words(&[(PATH, "Bun.serve")]));
    }

    #[test]
    fn a_text_counts_where_the_reader_sees_that_text_is_run() {
        let words = words(&[
            (RUNS_TEXT, "the constructor of a function"),
            (TEXT, "bun:sqlite"),
        ]);
        assert!(says(&words, "i:bun:sqlite"));
        assert!(!says(&words, "g:the"));
    }

    #[test]
    fn what_the_reader_does_not_follow_keeps_everything() {
        let mut words = Words::default();
        words.note(EVERYTHING, b"the first");
        words.keep_all("the second".into());
        assert_eq!(words.finish(), Err("the first".into()));
    }
}
