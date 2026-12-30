//! `compact <runtime> <output> [seed]`: lays a runtime out anew, with its sections mixed if there is a seed.
//!
//! `compact <runtime> <output> --words <file> [seed]`: leaves out what the words in the file, one in a line, do not need.
//! It runs only if the built-in modules of the runtime are texts. `<output>.kept` gets a line for each node
//! that stays, with the one that let it stay, and one for each word, with the node that brought it.

#![allow(
    clippy::disallowed_methods,
    clippy::disallowed_types,
    clippy::disallowed_macros
)]

use std::os::unix::fs::PermissionsExt;
use std::time::Instant;

use lokma_cut::{Order, Tables, compact, cut};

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
    let mut arguments: Vec<String> = std::env::args().skip(1).collect();
    let words = arguments
        .iter()
        .position(|argument| argument == "--words")
        .map(|at| {
            let file = arguments.drain(at..at + 2).nth(1).expect("no file");
            std::fs::read_to_string(file).expect("cannot read the words")
        });
    let [runtime, output, seed @ ..] = &arguments[..] else {
        panic!("compact <runtime> <output> [--words <file>] [seed]");
    };
    let order = match seed.first() {
        Some(seed) => Order::Shuffled(seed.parse().expect("the seed is no number")),
        None => Order::AsLinked,
    };
    let bytes = std::fs::read(runtime).expect("cannot read the runtime");
    let started = Instant::now();
    let (tables, rules) = Tables::read(&bytes).unwrap_or_else(|error| panic!("{error}"));
    let read = started.elapsed();
    let result = match words {
        Some(words) => {
            if rules.has_bytecode() {
                say(2, format_args!("nothing here compiles bytecode: the built-in modules are texts, and the result does not run"));
            }
            let kept = rules.keep(&tables, words.lines().map(str::as_bytes));
            let texts: Vec<Vec<u8>> = rules.texts(&kept).map(|(_, text)| text.to_vec()).collect();
            say(
                1,
                format_args!(
                    "{} built-in modules and functions with {} bytes, marked after {:?}",
                    texts.len(),
                    texts.iter().map(Vec::len).sum::<usize>(),
                    started.elapsed()
                ),
            );
            let nodes = (0..rules.node_count()).filter(|&node| kept.has_node(node));
            let mut lines: String = nodes
                .map(|node| format!("{node} {}\n", kept.reason_of(node)))
                .collect();
            for (word, text) in rules.words().enumerate() {
                if let Some(node) = kept.source_of(word) {
                    lines.push_str(&format!("word {} {node}\n", String::from_utf8_lossy(text)));
                }
            }
            std::fs::write(format!("{output}.kept"), lines).expect("cannot write the list");
            cut(&bytes, &tables, &rules, &kept, &texts, order)
        }
        None => compact(&bytes, &tables, order),
    }
    .unwrap_or_else(|error| panic!("{error}"));
    say(
        1,
        format_args!(
            "{} sections, tables read in {read:?}, all in {:?}, {} bytes",
            tables.sections.len(),
            started.elapsed(),
            result.len()
        ),
    );
    std::fs::write(output, result).expect("cannot write the output");
    std::fs::set_permissions(output, std::fs::Permissions::from_mode(0o755)).expect("chmod");
}
