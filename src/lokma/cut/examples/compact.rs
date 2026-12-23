//! `compact <runtime> <output> [seed]`: lays a runtime out anew, with its sections mixed if there is a seed.

#![allow(
    clippy::disallowed_methods,
    clippy::disallowed_types,
    clippy::disallowed_macros
)]

use std::os::unix::fs::PermissionsExt;
use std::time::Instant;

use lokma_cut::{Order, Tables, compact};

fn main() {
    let arguments: Vec<String> = std::env::args().skip(1).collect();
    let [runtime, output, seed @ ..] = &arguments[..] else {
        panic!("compact <runtime> <output> [seed]");
    };
    let order = match seed.first() {
        Some(seed) => Order::Shuffled(seed.parse().expect("the seed is no number")),
        None => Order::AsLinked,
    };
    let bytes = std::fs::read(runtime).expect("cannot read the runtime");
    let started = Instant::now();
    let tables = Tables::read(&bytes).expect("tables");
    let read = started.elapsed();
    let result = compact(&bytes, &tables, order).unwrap_or_else(|error| panic!("{error}"));
    println!(
        "{} sections, tables read in {read:?}, all in {:?}, {} bytes",
        tables.sections.len(),
        started.elapsed(),
        result.len()
    );
    std::fs::write(output, result).expect("cannot write the output");
    std::fs::set_permissions(output, std::fs::Permissions::from_mode(0o755)).expect("chmod");
}
