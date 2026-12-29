//! Lists and tables of shadow runs (`src/lokma/cut/shadow.rs`).
//!
//! `shadow list <runtime> <words> <list>`: what `shadow.c` watches in a program with these words. `<words>` and `<list>`
//! may be folders: then every file in the first gives one in the second, and the runtime is read once.
//!
//! `shadow table <runtime> <symbols> <words folder> <reports folder> [<baseline folder>]`: one line for each call from
//! code that stays to a function that would be gone, with what it misses, whose JavaScript ran at the time (the program,
//! a built-in module, or none), in how many programs, and the first of them.
//! A report has the name of its words. `<symbols>` is what `nm -C` prints for the runtime before its symbols were taken
//! out. Calls that a report of `<baseline folder>` has too are left out: they belong to the test runner.
//!
//! `shadow silent <runtime> <symbols> <words folder>`: what says nothing in the place of what such programs leave out.
//!
//! `says nothing` in front of what is missing: the function only answers whether a part is there.
//!
//! `perhaps a jump` in front of what is missing: the same place called another function that would be gone before, and
//! that one refers to this one. When a function ends with a jump to another one, the return address is still that of its
//! own caller. It may as well be a place that calls many functions, as the one that calls all native ones.
//!
//! The calls of a built-in module asked while it loads are only counted. The whole module prepares what a module that was
//! cut has no use for. A function without a name in such a module is in the table as `<module>|:<line>:<column>`.

#![allow(
    clippy::disallowed_methods,
    clippy::disallowed_types,
    clippy::disallowed_macros
)]

use bun_sort::SharedSort as _;
use std::collections::{BTreeMap, HashMap, HashSet};
use std::path::{Path, PathBuf};

use lokma_cut::{Missing, Rules, Tables, shadow};

/// Writes to the standard stream with this number, 1 or 2, which is open as long as the program runs. `/dev/stdout`
/// cannot be opened when it is a socket.
fn say(stream: i32, line: std::fmt::Arguments<'_>) {
    use std::io::Write as _;
    let stream = unsafe { std::os::fd::BorrowedFd::borrow_raw(stream) };
    stream
        .try_clone_to_owned()
        .and_then(|stream| writeln!(std::fs::File::from(stream), "{line}"))
        .expect("cannot write");
}

fn main() {
    let arguments: Vec<String> = std::env::args().skip(1).collect();
    let arguments: Vec<&str> = arguments.iter().map(String::as_str).collect();
    match arguments[..] {
        ["list", runtime, words, list] => write_lists(runtime, words.as_ref(), list.as_ref()),
        ["silent", runtime, symbols, words] => print_silent(runtime, symbols, words.as_ref()),
        ["table", runtime, symbols, words, reports] => {
            print_table(runtime, symbols, words.as_ref(), reports.as_ref(), None);
        }
        ["table", runtime, symbols, words, reports, baseline] => {
            let baseline = Some(baseline.as_ref());
            print_table(runtime, symbols, words.as_ref(), reports.as_ref(), baseline);
        }
        _ => panic!(
            "shadow list <runtime> <words> <list> | shadow table <runtime> <symbols> <words folder> <reports folder> [<baseline folder>] | shadow silent <runtime> <symbols> <words folder>"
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
    files.shared_sort();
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

/// What stands in the place of what is left out and says nothing, for each file of `words`, and all of it once behind that.
fn print_silent(runtime: &str, symbols: &str, words: &Path) {
    let (_, tables, rules) = open(runtime);
    let symbols = Symbols::read(symbols);
    let is_code = |section: usize| {
        *tables.outputs[tables.sections[section].output as usize] == *b".text"
    };
    let sections = 0..tables.sections.len();
    let silent = sections.clone().filter(|&section| rules.is_silent(section));
    let zeroed = sections.filter(|&section| rules.is_zeroed(section));
    say(1, format_args!("runtime\tsilent {}\tzeroed {}", silent.count(), zeroed.count()));
    let mut all: BTreeMap<(&str, &str, &str), usize> = BTreeMap::new();
    for file in files_in(words) {
        let text = read(&file);
        let kept = rules.keep(&tables, text.lines().map(str::as_bytes));
        let mut targets: BTreeMap<&str, HashSet<usize>> = BTreeMap::new();
        let mut places: BTreeMap<&str, usize> = BTreeMap::new();
        for source in (0..tables.sections.len()).filter(|&section| kept.has_node(section)) {
            for reference in tables.references_of(source) {
                let target = reference.target as usize;
                if reference.kind.width() == 0 || kept.has_node(target) {
                    continue;
                }
                let kind = match () {
                    () if rules.is_zeroed(source) => "zero",
                    () if !is_code(target) => "data",
                    () if rules.is_silent(target) => "nothing",
                    () => "loud",
                };
                *places.entry(kind).or_default() += 1;
                if targets.entry(kind).or_default().insert(target) && kind != "loud" {
                    let holder = if kind == "nothing" { "" } else { symbols.at(tables.sections[source].address) };
                    let name = if kind == "zero" { "" } else { symbols.at(tables.sections[target].address) };
                    *all.entry((kind, holder, name)).or_default() += 1;
                }
            }
        }
        let name = file.file_name().unwrap_or_default().to_string_lossy();
        for (kind, targets) in &targets {
            say(1, format_args!("{name}\t{kind}\t{} parts\t{} places", targets.len(), places[kind]));
        }
    }
    for ((kind, holder, name), count) in all {
        say(1, format_args!("all\t{kind}\t{holder}\t{name}\t{count}"));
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
        symbols.shared_sort();
        Self(symbols)
    }

    fn at(&self, address: u64) -> &str {
        let after = self.0.partition_point(|(start, _)| *start <= address);
        after.checked_sub(1).map_or("?", |index| &self.0[index].1)
    }
}

/// Where the function around the text of a built-in module stands. It has no name, and no other function starts there.
const WRAPPER: &str = ":1:2";

/// Where the call stands, and what it calls. The first use of a built-in module has no place.
type Call = (u64, u64);

struct Line<'a> {
    kind: &'a str,
    to: u64,
    from: u64,
    asker: Asker<'a>,
}

/// Whose JavaScript ran.
#[derive(Clone, Copy, PartialEq, Eq)]
enum Asker<'a> {
    Nobody,
    Program,
    /// A function of a built-in module.
    Module(&'a str),
    /// A built-in module while it loads.
    Load,
}

impl<'a> Asker<'a> {
    fn read(text: &'a str) -> Self {
        match text.split_once('|') {
            None => Self::Nobody,
            Some((file, _))
                if file.starts_with('/') || file.is_empty() || file.starts_with('[') =>
            {
                Self::Program
            }
            Some((_, WRAPPER)) => Self::Load,
            Some(_) => Self::Module(text),
        }
    }

    fn name(self) -> &'a str {
        match self {
            Self::Nobody => "nobody",
            Self::Program => "program",
            Self::Module(name) => name,
            Self::Load => "load",
        }
    }
}

fn lines_of(report: &str) -> impl Iterator<Item = Line<'_>> {
    report.lines().map(|line| {
        let mut parts = line.split(' ');
        let kind = parts.next().unwrap_or("");
        let mut number = || {
            parts
                .next()
                .and_then(|part| u64::from_str_radix(part, 16).ok())
                .unwrap_or(0)
        };
        let (to, from) = (number(), number());
        Line {
            kind,
            to,
            from,
            asker: Asker::read(parts.next().unwrap_or("")),
        }
    })
}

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
    let refers = |from: usize, to: usize| {
        tables
            .references_of(from)
            .iter()
            .any(|reference| reference.target as usize == to)
    };

    let mut of_baseline: HashSet<Call> = HashSet::new();
    for report in baseline.map(files_in).unwrap_or_default() {
        let report = read(report);
        let lines = lines_of(&report).filter(|line| matches!(line.kind, "call" | "builtin"));
        of_baseline.extend(lines.map(|line| (line.from, line.to)));
    }

    let mut counts = Counts::default();
    let mut rows: BTreeMap<[String; 4], Vec<String>> = BTreeMap::new();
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
        for Line {
            kind,
            to,
            from,
            asker,
        } in lines_of(&report)
        {
            let mut perhaps_jump = false;
            let node = match kind {
                "unwatched" => {
                    *counts.unwatched.entry(to).or_default() += 1;
                    continue;
                }
                "builtin" => rules.builtin_at(&tables, to).map(|(node, _)| node),
                "call" => {
                    let target = tables.section_at(to).expect("a call to nothing");
                    let is_jump = before
                        .iter()
                        .any(|&(caller, gone)| caller == from && refers(gone, target));
                    before.push((from, target));
                    counts.jumps += usize::from(is_jump);
                    perhaps_jump = is_jump;
                    Some(target)
                }
                _ => continue,
            };
            if asker == Asker::Load {
                counts.loads += 1;
            } else if of_baseline.contains(&(from, to)) {
                counts.of_baseline += 1;
            } else {
                found.push((from, to, node, asker.name(), perhaps_jump));
            }
        }
        if found.is_empty() {
            continue;
        }
        let kept = rules.keep(&tables, words.lines().map(str::as_bytes));
        for (from, to, node, asker, perhaps_jump) in found {
            let missing = node.map_or(Missing::Reference, |node| {
                rules.missing(&backwards, &kept, node)
            });
            let part = match rules.builtin_at(&tables, to) {
                Some((_, name)) => format!("module {}", String::from_utf8_lossy(name)),
                None => symbols.at(to).to_owned(),
            };
            let caller = if from == 0 { "" } else { symbols.at(from) };
            let harmless = if node.is_some_and(|node| rules.is_silent(node)) {
                "says nothing, "
            } else {
                ""
            };
            let jump = if perhaps_jump { "perhaps a jump, " } else { "" };
            let row = [
                format!("{jump}{harmless}{}", describe(&missing)),
                part,
                caller.to_owned(),
                asker.to_owned(),
            ];
            let programs = rows.entry(row).or_default();
            if programs.last() != Some(&name) {
                programs.push(name.clone());
            }
        }
    }
    say(
        1,
        format_args!("missing\tpart\tcalled by\tasked by\tprograms\tfirst"),
    );
    for (row, programs) in &rows {
        say(
            1,
            format_args!("{}\t{}\t{}", row.join("\t"), programs.len(), programs[0]),
        );
    }
    say(
        2,
        format_args!(
            "{} programs, {} watched, {} keep everything, {} started {} runtimes that nobody watched",
            counts.programs,
            counts.watched,
            counts.whole,
            counts.with_own_children,
            counts.own_children
        ),
    );
    say(
        2,
        format_args!(
            "{} lines in the table. Only counted: {} calls of the test runner, {} of a built-in module that loads. {} calls are perhaps a jump out of a part that would be gone",
            rows.len(),
            counts.of_baseline,
            counts.loads,
            counts.jumps
        ),
    );
    let mut unwatched: Vec<_> = counts.unwatched.into_iter().collect();
    unwatched.shared_sort_by_key(|&(address, count)| (usize::MAX - count, address));
    say(
        2,
        format_args!(
            "{} functions were not watched to the end of every program",
            unwatched.len()
        ),
    );
    for (address, count) in unwatched.iter().take(20) {
        say(2, format_args!("  {count}\t{}", symbols.at(*address)));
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
    words.shared_sort();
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
