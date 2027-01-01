//! `kept <runtime> <folder of words> <output> [addresses]`: what the cut makes of each program, a line for each file
//! `<name>.words` of the folder, for `src/lokma/cut/programs/systems.py`.
//!
//! Without addresses a line has the functions that are left out although something that stays refers to them, as
//! `<address>=<address of one that does>`, and the words `task:`, `timer:` and `poll:` that are known. With a file of
//! addresses it has those whose part stays.

#![allow(
    clippy::disallowed_methods,
    clippy::disallowed_types,
    clippy::disallowed_macros
)]

use std::collections::BTreeMap;
use std::fmt::Write as _;
use std::fs;
use std::path::PathBuf;

use bun_sort::SharedSort as _;
use lokma_cut::Tables;

const TAGS: [&str; 3] = ["task:", "timer:", "poll:"];

fn main() {
    let arguments: Vec<String> = std::env::args().skip(1).collect();
    let [runtime, folder, output, rest @ ..] = &arguments[..] else {
        panic!("usage: kept <runtime> <folder of words> <output> [addresses]");
    };
    let bytes = fs::read(runtime).expect("cannot read the runtime");
    let (tables, rules) = Tables::read(&bytes).expect("the runtime has no tables for a cut");
    let is_code: Vec<bool> = tables
        .sections
        .iter()
        .map(|section| *tables.outputs[section.output as usize] == *b".text")
        .collect();
    let asked: Option<Vec<(String, usize)>> = rest.first().map(|file| {
        let text = fs::read_to_string(file).expect("cannot read the addresses");
        let part_of = |address: &str| {
            let number = u64::from_str_radix(address, 16).expect("no address");
            let part = tables
                .section_at(number)
                .unwrap_or_else(|| panic!("no part has {address}"));
            (address.to_owned(), part)
        };
        text.split_whitespace().map(part_of).collect()
    });
    let mut files: Vec<PathBuf> = fs::read_dir(folder)
        .expect("cannot read the folder")
        .map(|file| file.expect("cannot read the folder").path())
        .filter(|path| {
            path.extension()
                .is_some_and(|extension| extension == "words")
        })
        .collect();
    files.shared_sort();
    let mut text = String::new();
    for path in files {
        let words = fs::read_to_string(&path).expect("cannot read the words");
        if words.starts_with('!') {
            continue;
        }
        let kept = rules.keep(&tables, words.lines().map(str::as_bytes));
        text.push_str(
            &path
                .file_stem()
                .expect("a file has a name")
                .to_string_lossy(),
        );
        if let Some(asked) = &asked {
            for (address, _) in asked.iter().filter(|(_, part)| kept.has_node(*part)) {
                write!(text, " {address}").expect("a string takes everything");
            }
            text.push('\n');
            continue;
        }
        let mut left_out = BTreeMap::new();
        for source in (0..tables.sections.len()).filter(|&part| kept.has_node(part)) {
            for reference in tables.references_of(source) {
                let target = reference.target as usize;
                if is_code[target] && !kept.has_node(target) {
                    left_out.entry(target).or_insert(source);
                }
            }
        }
        for (target, source) in left_out {
            let [target, source] = [target, source].map(|part| tables.sections[part].address);
            write!(text, " {target:x}={source:x}").expect("a string takes everything");
        }
        for (number, word) in rules.words().enumerate() {
            let word = String::from_utf8_lossy(word);
            if TAGS.iter().any(|tag| word.starts_with(tag)) && kept.source_of(number).is_some() {
                write!(text, " {word}").expect("a string takes everything");
            }
        }
        text.push('\n');
    }
    fs::write(output, text).expect("cannot write");
}
