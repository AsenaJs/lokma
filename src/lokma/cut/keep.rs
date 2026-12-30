//! What the person who builds a program can say about a cut: `--keep` with the names of parts that have to stay, and the
//! line that tells which modules a computed name could have meant.

use crate::rules::{Kept, Rules};
use crate::words::{Parts, identifiers, without_node};
use crate::{Needs, Tables, languages};
use bun_sort::SharedSort as _;

/// How many modules the line names.
const MOST_MODULES: usize = 10;

/// The kinds of words (`scripts/build/lokma/cut-rules.ts`).
const PREFIXES: [&[u8]; 13] = [
    b"w:", b"q:", b"g:", b"n:", b"p:", b"b:", b"x:", b"i:", b"m:", b"task:", b"timer:", b"poll:",
    b"build:",
];

const SERVES: &[u8] = b"build:serves";

/// What the text of `bun:main` names, which hands the default export of an entry point to `Bun.serve`. That text is no file of
/// the program.
pub fn served() -> Vec<Vec<u8>> {
    let words = [
        SERVES,
        b"g:Bun",
        b"p:Bun.serve",
        b"g:console",
        b"p:console.debug",
        b"g:reportError",
        b"w:development",
        b"w:hostname",
        b"w:port",
        b"w:protocol",
    ];
    words.map(<[u8]>::to_vec).into()
}

/// The words for a value of `--keep`: a word of the conditions as it stands there (`p:Bun.serve`), or a name as a program
/// writes it (`node:fs`, `fetch`, `Bun.serve`), which counts as every use that the name can have. `w:readUInt*` is every
/// member whose name begins so. `None` if nothing that can
/// be left out has that name. It is the whole value that has to be a module, a global or a member, and behind `node:` only
/// a module.
///
/// `locale:de` and `locale:de-AT` keep every part of German, `locale:*` every language with all that ICU has.
pub fn words_to_keep(rules: &Rules, name: &[u8]) -> Option<Vec<Vec<u8>>> {
    let knows = |word: &Vec<u8>| rules.words().any(|known| known == word);
    if let Some(tag) = name.strip_prefix(languages::PREFIX) {
        return languages_to_keep(rules, tag);
    }
    if name == SERVES {
        return Some(served());
    }
    if PREFIXES.iter().any(|prefix| name.starts_with(prefix)) {
        let word = name.to_vec();
        let parts = Parts::of(&[name]);
        let begins = |known: &[u8]| {
            known
                .strip_prefix(b"w:")
                .is_some_and(|name| parts.can_make(name))
        };
        return (knows(&word) || rules.words().any(begins)).then(|| vec![word]);
    }
    let module = without_node(name);
    let has_node = module.len() < name.len();
    if module == b"*" || has_node && *rules.module_named(module) != *name {
        return None;
    }
    let mut words = vec![[b"i:", module].concat()];
    if !has_node {
        words.push([b"p:", name].concat());
        words.push([b"p:", name, b".*"].concat());
        if name == b"process" {
            words.push([b"p:", crate::words::TAKES_HANDLES].concat());
        }
        if identifiers(name).next() == Some(name) {
            words.extend([&b"g:"[..], b"n:"].map(|prefix| [prefix, name].concat()));
        }
    }
    words.retain(knows);
    if words.is_empty() {
        return None;
    }
    let parts = identifiers(module)
        .flat_map(|part| [&b"w:"[..], b"q:"].map(|prefix| [prefix, part].concat()));
    words.extend(parts.filter(knows));
    Some(words)
}

/// Whether a value of `--keep` asks for the test runner. It needs the command line of Bun, which no runtime of a program has,
/// so only a build with the whole runtime can keep it.
pub fn asks_for_test_runner(name: &[u8]) -> bool {
    let is_module = |name: &[u8]| matches!(name, b"bun:test" | b"bun:test/vitest" | b"node:test" | b"test");
    let module = [&b"i:"[..], b"m:"].iter().find_map(|prefix| name.strip_prefix(*prefix));
    is_module(module.unwrap_or(name)) || matches!(name, b"Bun.jest" | b"p:Bun.jest")
}

/// Whether a value of `--keep` asks for `Bun.build`. A program that names it is not cut either (`NEEDS_COMMAND_LINE`).
pub fn asks_for_bundler(name: &[u8]) -> bool {
    matches!(name, b"Bun.build" | b"p:Bun.build")
}

/// The words for a value of `--keep` behind `locale:`.
fn languages_to_keep(rules: &Rules, tag: &[u8]) -> Option<Vec<Vec<u8>>> {
    let knows = |word: &Vec<u8>| rules.words().any(|known| known == word);
    let (mut words, parts) = match tag {
        b"*" => (vec![languages::EVERY.to_vec()], &languages::PARTS[..]),
        _ => (
            languages::words_of_language(tag),
            &languages::PARTS[..languages::PARTS.len() - 1],
        ),
    };
    words.retain(knows);
    if words.is_empty() {
        return None;
    }
    words.extend(parts.iter().map(|name| [b"q:", *name].concat()));
    Some(words)
}

/// The bytes that stay only because the program uses a language beside English as our tables have it.
pub fn bytes_of_languages(rules: &Rules, tables: &Tables, needs: &Needs) -> u64 {
    let weight = |all: bool| {
        let words = needs.words.iter().map(|word| &word[..]);
        let words = words.filter(|word| all || !word.starts_with(languages::PREFIX));
        weight_of(tables, &rules.keep(tables, words))
    };
    weight(true).saturating_sub(weight(false))
}

/// Each built-in module that a program can load by a name which is only known at run time. No cut executable has the test
/// runner or the development server: a half of them would end the program where an error that says so can be caught.
pub fn loadable_modules(rules: &Rules) -> Vec<Box<[u8]>> {
    let is_left_out = |name: &[u8]| asks_for_test_runner(name) || matches!(name, b"*" | b"bun:bake" | b"bun:internal-for-testing");
    (rules.words())
        .filter_map(|word| word.strip_prefix(b"i:"))
        .filter(|name| !is_left_out(name))
        .map(Box::from)
        .collect()
}

/// The modules that a computed name could have meant and that `needs` does not keep as a whole, the largest first, each as
/// `--keep` takes it, and how many there are beside the ones given.
pub fn modules_in_doubt(rules: &Rules, tables: &Tables, needs: &Needs) -> (Vec<Vec<u8>>, usize) {
    let keep = |module: Option<&[u8]>| {
        let words = needs.words.iter().map(|word| &word[..]).chain(module);
        rules.keep(tables, words)
    };
    let mut names: Vec<_> = needs.names_without_prefix.iter().collect();
    names.shared_sort_unstable();
    names.dedup();
    let mut modules: Vec<(u64, Vec<u8>)> = Vec::new();
    let mut before = None;
    for name in names {
        let word = [b"i:", &name[..]].concat();
        if !rules.words().any(|known| known == word) || needs.words.contains(&word) {
            continue;
        }
        let (kept, weight) = before.get_or_insert_with(|| {
            let kept = keep(None);
            let weight = weight_of(tables, &kept);
            (kept, weight)
        });
        let module = rules.module_named(name);
        let more = weight_of(tables, &keep(Some(&word))).saturating_sub(*weight);
        if more > 0 || kept.is_in_part(rules, &module) {
            modules.push((more, module));
        }
    }
    modules.shared_sort_by(|(one, name), (other, second)| other.cmp(one).then(name.cmp(second)));
    let others = modules.len().saturating_sub(MOST_MODULES);
    modules.truncate(MOST_MODULES);
    let modules = modules.into_iter().map(|(_, name)| name).collect();
    (modules, others)
}

impl Needs {
    /// The parts that the program has only for options which the build cannot read, such as `tls`, and the bytes that they
    /// take. `None` for a program without such a part.
    pub fn parts_of_unread_options(&self, rules: &Rules, tables: &Tables) -> Option<(Vec<&[u8]>, u64)> {
        let words = self.words.iter().map(|word| &word[..]);
        let brought: Vec<&[u8]> = (words.clone())
            .filter_map(|word| word.strip_prefix(crate::words::FOR_OPTIONS))
            .collect();
        let weight = |words: &[&[u8]]| weight_of(tables, &rules.keep(tables, words.iter().copied()));
        let all: Vec<&[u8]> = words.collect();
        let whole = weight(&all);
        let without = |left_out: &[&[u8]]| {
            let rest: Vec<&[u8]> = all.iter().copied().filter(|word| !left_out.contains(word)).collect();
            whole.saturating_sub(weight(&rest))
        };
        let bytes = without(&brought);
        let mut parts = brought;
        parts.retain(|word| without(&[word]) > 0);
        let names = parts.into_iter().map(|word| word.strip_prefix(b"q:").unwrap_or(word));
        (bytes > 0).then(|| (names.collect(), bytes))
    }

    /// The bytes that the program has beside those of `less`.
    pub fn bytes_beside(&self, less: &Needs, rules: &Rules, tables: &Tables) -> u64 {
        let weight = |needs: &Needs| weight_of(tables, &rules.keep(tables, needs.words.iter().map(|word| &word[..])));
        weight(self).saturating_sub(weight(less))
    }

    /// The bytes that stay only because the program uses the global object as a whole. `None` for any other program.
    pub fn bytes_of_all_globals(&self, rules: &Rules, tables: &Tables) -> Option<u64> {
        const EVERY: [&[u8]; 5] = [b"g:*", b"n:*", b"p:Bun.*", b"p:process.*", b"p:console.*"];
        let is_whole = self.words.iter().any(|word| word == EVERY[0]) && self.words.iter().any(|word| word == EVERY[1]);
        let bytes = is_whole.then(|| {
            let words = self.words.iter().map(|word| &word[..]);
            let less = words.clone().filter(|word| !EVERY.contains(word));
            let weight = weight_of(tables, &rules.keep(tables, words));
            weight.saturating_sub(weight_of(tables, &rules.keep(tables, less)))
        });
        bytes.filter(|&bytes| bytes > 0)
    }

    /// The bytes of what reads a socket or a server that a child sends, in a program that has it only for the `ipc` of
    /// `Bun.spawn`. `None` for any other.
    pub fn bytes_of_handles_of_children(&self, rules: &Rules, tables: &Tables) -> Option<u64> {
        let handles = [b"p:", crate::words::TAKES_HANDLES].concat();
        self.bytes_of(&handles, crate::words::HANDLES_OF_CHILDREN, rules, tables)
    }

    /// The bytes that stay for `word` alone. `None` without `reason`, the word that says why it is there.
    fn bytes_of(&self, word: &[u8], reason: &[u8], rules: &Rules, tables: &Tables) -> Option<u64> {
        let bytes = self.words.iter().any(|word| word == reason).then(|| {
            let words = self.words.iter().map(|word| &word[..]);
            let without = words.clone().filter(|other| *other != word);
            let weight = weight_of(tables, &rules.keep(tables, words));
            weight.saturating_sub(weight_of(tables, &rules.keep(tables, without)))
        });
        bytes.filter(|&bytes| bytes > 0)
    }
}

fn weight_of(tables: &Tables, kept: &Kept) -> u64 {
    let sections = tables.sections.iter().enumerate();
    let sections = sections.filter(|&(index, _)| kept.has_node(index));
    let texts: usize = kept.texts.iter().map(|(_, text)| text.len()).sum();
    sections.map(|(_, section)| section.size).sum::<u64>() + texts as u64
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::rules::tests::rules;

    fn keep(name: &str) -> Option<Vec<String>> {
        let rules = Rules::decode(&rules().1, 8).unwrap();
        let words = words_to_keep(&rules, name.as_bytes())?;
        let texts = words.into_iter().map(|word| String::from_utf8(word));
        Some(texts.map(Result::unwrap).collect())
    }

    #[test]
    fn a_name_is_kept_as_a_program_writes_it() {
        for name in ["node:fs", "fs", "i:fs"] {
            assert_eq!(keep(name).unwrap(), ["i:fs"], "{name}");
        }
        assert_eq!(keep("fetch").unwrap(), ["g:fetch"]);
        assert_eq!(keep("x:read").unwrap(), ["x:read"]);
    }

    #[test]
    fn the_test_runner_is_known_by_each_of_its_names() {
        for name in ["bun:test", "i:bun:test", "bun:test/vitest", "node:test", "m:node:test", "i:test", "Bun.jest", "p:Bun.jest"] {
            assert!(asks_for_test_runner(name.as_bytes()), "{name}");
        }
        for name in ["w:test", "q:test", "bun:ffi", "Bun.build", "node:tty", "tests"] {
            assert!(!asks_for_test_runner(name.as_bytes()), "{name}");
        }
    }

    #[test]
    fn the_beginning_of_the_names_of_members_can_be_kept() {
        assert_eq!(keep("w:useB*").unwrap(), ["w:useB*"]);
        for name in ["w:used*", "w:use*", "x:rea*", "w:*Both"] {
            assert_eq!(keep(name), None, "{name}");
        }
    }

    #[test]
    fn a_name_that_nothing_has_is_refused() {
        for name in [
            "",
            "node:sf",
            "node:fetch",
            "fetch.x",
            "g:fs",
            "x:reed",
            "*",
        ] {
            assert_eq!(keep(name), None, "{name}");
        }
    }

    #[test]
    fn the_whole_value_has_to_name_something() {
        let rules = Rules::of_words(&[
            "g:fetch",
            "g:Bun",
            "p:Bun.serve",
            "p:Bun.*",
            "p:process.channel",
            "p:process.channel.handle",
            "p:console.*",
            "i:fs",
            "i:*",
            "g:*",
            "w:serve",
        ]);
        let keep = |name: &str| words_to_keep(&rules, name.as_bytes());
        assert_eq!(keep("process"), Some(vec![b"p:process.channel.handle".to_vec()]));
        for name in [
            "fetch",
            "Bun",
            "Bun.serve",
            "process.channel",
            "console",
            "node:fs",
        ] {
            assert!(keep(name).is_some(), "{name}");
        }
        for name in [
            "fetch-typo",
            "fetch typo",
            "node:Bun.serve",
            "node:fetch",
            "node:Bun",
            "Bun.serve.x",
            "Bun.srve",
            "serve",
            "*",
            "node:*",
        ] {
            assert_eq!(keep(name), None, "{name}");
        }
    }

    #[test]
    fn a_language_is_kept_by_its_tag() {
        let rules = Rules::of_words(&["locale:*", "locale:de", "locale:nb", "locale:no", "locale:en"]);
        let keep = |name: &str| {
            let words = words_to_keep(&rules, name.as_bytes())?;
            let words = words.into_iter().map(|word| String::from_utf8(word).unwrap());
            Some(words.filter(|word| word.starts_with("locale:")).collect::<Vec<_>>())
        };
        for name in ["locale:de", "locale:de-AT", "locale:deu", "locale:DE"] {
            assert_eq!(keep(name).unwrap(), ["locale:de"], "{name}");
        }
        assert_eq!(keep("locale:en").unwrap(), ["locale:en"]);
        assert_eq!(keep("locale:nb").unwrap(), ["locale:nb", "locale:no"]);
        assert_eq!(keep("locale:*").unwrap(), ["locale:*"]);
        for name in ["locale:", "locale:zz", "locale:d", "locale:de_AT"] {
            assert_eq!(keep(name), None, "{name}");
        }
        let has_segmenter = |name: &str| {
            let words = words_to_keep(&rules, name.as_bytes()).unwrap();
            words.contains(&b"q:Segmenter".to_vec())
        };
        assert!(has_segmenter("locale:*"));
        assert!(!has_segmenter("locale:de"));
    }

    #[test]
    fn a_module_is_in_doubt_until_it_is_kept() {
        let (tables, bytes) = rules();
        let rules = Rules::decode(&bytes, 8).unwrap();
        let mut needs = Needs {
            words: Vec::new(),
            loads_any_module: false,
            names_without_prefix: [&b"fs"[..], b"path", b"fs"].map(Box::from).to_vec(),
            unread_options: Vec::new(),
            language_from_program: None,
            of_command_line: None,
        };
        assert_eq!(
            modules_in_doubt(&rules, &tables, &needs),
            (vec![b"node:fs".to_vec()], 0)
        );
        needs.words.push(b"i:fs".to_vec());
        assert_eq!(modules_in_doubt(&rules, &tables, &needs), (vec![], 0));
    }

    #[test]
    fn a_module_that_is_there_in_part_is_in_doubt() {
        let (tables, bytes) = rules();
        let rules = Rules::decode(&bytes, 8).unwrap();
        let needs = Needs {
            words: [&b"w:useBoth"[..], b"x:read", b"x:write"]
                .map(<[u8]>::to_vec)
                .into(),
            loads_any_module: false,
            names_without_prefix: [Box::from(&b"fs"[..])].into(),
            unread_options: Vec::new(),
            language_from_program: None,
            of_command_line: None,
        };
        assert_eq!(
            modules_in_doubt(&rules, &tables, &needs),
            (vec![b"node:fs".to_vec()], 0)
        );
    }
}
