//! Lists and tables of shadow runs (`src/lokma/cut/shadow.rs`).
//!
//! `shadow list <runtime> <words> <list>`: what `shadow.c` watches in a program with these words. `<words>` and `<list>`
//! may be folders: then every file in the first gives one in the second, and the runtime is read once.
//!
//! `shadow table <runtime> <symbols> <words folder> <reports folder> [<baseline folder>]`: one line for each call from
//! code that stays to a function that would be gone, with what it misses, in how many programs, and the first of them.
//! A report has the name of its words. `<symbols>` is what `nm -C` prints for the runtime before its symbols were taken
//! out. Calls that a report of `<baseline folder>` has too are left out: they belong to the test runner.
//!
//! Two sorts of calls are only counted:
//!
//! - A built-in module makes a native function while it loads. The whole module does it, one that was cut does not.
//! - A function that would be gone ends with a jump to another one. The return address is still that of its own caller.

#![allow(
    clippy::disallowed_methods,
    clippy::disallowed_types,
    clippy::disallowed_macros
)]

use std::collections::{BTreeMap, HashMap, HashSet};
use std::path::{Path, PathBuf};

use lokma_cut::{Missing, Rules, Tables, shadow};

fn main() {
    let arguments: Vec<String> = std::env::args().skip(1).collect();
    let arguments: Vec<&str> = arguments.iter().map(String::as_str).collect();
    match arguments[..] {
        ["list", runtime, words, list] => write_lists(runtime, words.as_ref(), list.as_ref()),
        ["table", runtime, symbols, words, reports] => {
            print_table(runtime, symbols, words.as_ref(), reports.as_ref(), None);
        }
        ["table", runtime, symbols, words, reports, baseline] => {
            let baseline = Some(baseline.as_ref());
            print_table(runtime, symbols, words.as_ref(), reports.as_ref(), baseline);
        }
        _ => panic!(
            "shadow list <runtime> <words> <list> | shadow table <runtime> <symbols> <words folder> <reports folder> [<baseline folder>]"
        ),
    }
}

fn read(path: impl AsRef<Path>) -> String {
    let path = path.as_ref();
    let bytes = std::fs::read(path).unwrap_or_else(|error| panic!("{}: {error}", path.display()));
    String::from_utf8_lossy(&bytes).into_owned()
}

fn files_in(folder: &Path) -> Vec<PathBuf> {
    let entries =
        std::fs::read_dir(folder).unwrap_or_else(|error| panic!("{}: {error}", folder.display()));
    let mut files: Vec<PathBuf> = entries
        .map(|entry| entry.expect("cannot read a folder").path())
        .collect();
    files.sort();
    files
}

fn open(runtime: &str) -> (Vec<u8>, Tables, Rules) {
    let bytes = std::fs::read(runtime).expect("cannot read the runtime");
    let (tables, rules) = Tables::read(&bytes).unwrap_or_else(|error| panic!("{error}"));
    (bytes, tables, rules)
}

fn write_lists(runtime: &str, words: &Path, list: &Path) {
    let (bytes, tables, rules) = open(runtime);
    let pairs = if words.is_dir() {
        let names = files_in(words).into_iter();
        names
            .map(|file| (file.clone(), list.join(file.file_name().unwrap())))
            .collect()
    } else {
        vec![(words.to_owned(), list.to_owned())]
    };
    for (words, list) in pairs {
        let words = read(words);
        if words.starts_with('!') {
            continue;
        }
        let kept = rules.keep(&tables, words.lines().map(str::as_bytes));
        let watched =
            shadow(&bytes, &tables, &rules, &kept).unwrap_or_else(|error| panic!("{error}"));
        std::fs::write(&list, watched)
            .unwrap_or_else(|error| panic!("{}: {error}", list.display()));
    }
}

/// The names of functions and tables, by address.
struct Symbols(Vec<(u64, String)>);

impl Symbols {
    fn read(path: &str) -> Self {
        let text = read(path);
        let parse = |line: &str| {
            let (address, rest) = line.split_once(' ')?;
            Some((
                u64::from_str_radix(address, 16).ok()?,
                rest.get(2..)?.to_owned(),
            ))
        };
        let mut symbols: Vec<_> = text.lines().filter_map(parse).collect();
        symbols.sort();
        Self(symbols)
    }

    fn at(&self, address: u64) -> &str {
        let after = self.0.partition_point(|(start, _)| *start <= address);
        after.checked_sub(1).map_or("?", |index| &self.0[index].1)
    }

    fn address_of(&self, name: &str) -> u64 {
        let found = self.0.iter().find(|(_, other)| other == name);
        found.unwrap_or_else(|| panic!("no symbol {name}")).0
    }
}

/// A line of a report that counts: where the call stands, and what it calls. A built-in module has no caller.
type Call = (u64, u64);

#[derive(Default)]
struct Counts {
    programs: usize,
    watched: usize,
    whole: usize,
    unwatched: HashMap<u64, usize>,
    own_children: usize,
    with_own_children: usize,
    loads: usize,
    jumps: usize,
    of_baseline: usize,
}

fn calls_of(report: &str) -> impl Iterator<Item = (&str, u64, u64)> {
    report.lines().map(|line| {
        let mut parts = line.split(' ');
        let kind = parts.next().unwrap_or("");
        let mut number = || {
            parts
                .next()
                .and_then(|part| u64::from_str_radix(part, 16).ok())
                .unwrap_or(0)
        };
        (kind, number(), number())
    })
}

fn print_table(
    runtime: &str,
    symbols: &str,
    words: &Path,
    reports: &Path,
    baseline: Option<&Path>,
) {
    let (_, tables, rules) = open(runtime);
    let symbols = Symbols::read(symbols);
    let backwards = rules.backwards(&tables);
    let natives = tables
        .section_at(symbols.address_of("lk_natives"))
        .expect("lk_natives");
    let makes_natives = symbols.address_of("builtins_make");
    let section_of = |address: u64| tables.section_at(address);
    let refers = |from: usize, to: usize| {
        tables
            .references_of(from)
            .iter()
            .any(|reference| reference.target as usize == to)
    };

    let mut of_baseline: HashSet<Call> = HashSet::new();
    for report in baseline.map(files_in).unwrap_or_default() {
        of_baseline.extend(
            calls_of(&read(report))
                .filter(|call| matches!(call.0, "call" | "builtin"))
                .map(|(_, to, from)| (from, to)),
        );
    }

    let mut counts = Counts::default();
    let mut rows: BTreeMap<(String, String, String), Vec<String>> = BTreeMap::new();
    for file in files_in(words) {
        let name = file.file_name().unwrap().to_string_lossy().into_owned();
        counts.programs += 1;
        let words = read(&file);
        if words.starts_with('!') {
            counts.whole += 1;
            continue;
        }
        let Ok(report) = std::fs::read_to_string(reports.join(&name)) else {
            continue;
        };
        counts.watched += 1;
        let children = report.lines().filter(|line| *line == "child own").count();
        counts.own_children += children;
        counts.with_own_children += usize::from(children > 0);
        let mut found = Vec::new();
        let mut before: Vec<(u64, usize)> = Vec::new();
        for (kind, to, from) in calls_of(&report) {
            match kind {
                "unwatched" => *counts.unwatched.entry(to).or_default() += 1,
                "builtin" if of_baseline.contains(&(from, to)) => counts.of_baseline += 1,
                "builtin" => found.push((
                    from,
                    to,
                    rules.builtin_at(&tables, to).map(|(node, _)| node),
                )),
                "call" => {
                    let target = section_of(to).expect("a call to nothing");
                    let is_jump = before
                        .iter()
                        .any(|&(caller, gone)| caller == from && refers(gone, target));
                    before.push((from, target));
                    let is_load = rules.is_native(&tables, natives, target)
                        && symbols.at(from) == symbols.at(makes_natives);
                    if is_jump {
                        counts.jumps += 1;
                    } else if is_load {
                        counts.loads += 1;
                    } else if of_baseline.contains(&(from, to)) {
                        counts.of_baseline += 1;
                    } else {
                        found.push((from, to, Some(target)));
                    }
                }
                _ => {}
            }
        }
        if found.is_empty() {
            continue;
        }
        let kept = rules.keep(&tables, words.lines().map(str::as_bytes));
        for (from, to, node) in found {
            let missing = node.map_or(Missing::Reference, |node| {
                rules.missing(&backwards, &kept, node)
            });
            let part = match rules.builtin_at(&tables, to) {
                Some((_, name)) => format!("module {}", String::from_utf8_lossy(name)),
                None => symbols.at(to).to_owned(),
            };
            let caller = if from == 0 { "" } else { symbols.at(from) };
            let programs = rows
                .entry((describe(&missing), part, caller.to_owned()))
                .or_default();
            if programs.last() != Some(&name) {
                programs.push(name.clone());
            }
        }
    }
    println!("missing\tpart\tcalled by\tprograms\tfirst");
    for ((missing, part, caller), programs) in &rows {
        println!(
            "{missing}\t{part}\t{caller}\t{}\t{}",
            programs.len(),
            programs[0]
        );
    }
    eprintln!(
        "{} programs, {} watched, {} keep everything, {} started {} runtimes that nobody watched",
        counts.programs,
        counts.watched,
        counts.whole,
        counts.with_own_children,
        counts.own_children
    );
    eprintln!(
        "{} lines in the table. Only counted: {} calls of the test runner, {} natives of a module that loads, {} jumps out of a part that would be gone",
        rows.len(),
        counts.of_baseline,
        counts.loads,
        counts.jumps
    );
    let mut unwatched: Vec<_> = counts.unwatched.into_iter().collect();
    unwatched.sort_by_key(|&(address, count)| (usize::MAX - count, address));
    eprintln!(
        "{} functions were not watched to the end of every program",
        unwatched.len()
    );
    for (address, count) in unwatched.iter().take(20) {
        eprintln!("  {count}\t{}", symbols.at(*address));
    }
}

/// The words without those that stand for all of a kind (`g:*`), at most twelve.
fn describe(missing: &Missing<'_>) -> String {
    let (kind, words) = match missing {
        Missing::Guard(words) if words.is_empty() => return "never".into(),
        Missing::Guard(words) => ("condition", words),
        Missing::Words(words) => ("word", words),
        Missing::Reference => return "no reference".into(),
    };
    let mut words: Vec<_> = words
        .iter()
        .map(|word| String::from_utf8_lossy(word))
        .filter(|word| !word.ends_with('*'))
        .collect();
    words.sort();
    words.dedup();
    let more = words.len().saturating_sub(12);
    words.truncate(12);
    let more = if more > 0 {
        format!(" and {more} more")
    } else {
        String::new()
    };
    format!("{kind} {}{more}", words.join(" "))
}
