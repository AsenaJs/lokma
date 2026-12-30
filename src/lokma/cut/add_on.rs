//! What a native add-on asks for by a name (`napi_get_named_property`, `napi_run_script`). The names stand only inside of its
//! own file, so its texts count like those of the program.

use bun_hash::FxHashMap;
use bun_sort::SharedSort as _;

use crate::Rules;
use crate::words::{Words, identifiers};

/// A shorter name counts only where nothing else of a name stands around it. A longer one counts inside of a run too: Rust
/// writes its texts one behind the other, without anything between them.
const SHORTEST_INSIDE: usize = 4;

type Start = [u8; SHORTEST_INSIDE];

impl Words {
    /// Adds each word of `rules` whose name stands in `file`. A member of `process`, `Bun` or `console` counts only if the
    /// name of that object stands there as well.
    pub fn add_add_on(&mut self, rules: &Rules, file: &[u8]) {
        let mut words: FxHashMap<&[u8], Vec<&[u8]>> = FxHashMap::default();
        for word in rules.words() {
            if let Some(name) = name_of(word) {
                words.entry(name).or_default().push(word);
            }
        }
        let mut found: Vec<&[u8]> = names_inside(file, words.keys().copied());
        found.extend(identifiers(file).filter(|name| name.len() < SHORTEST_INSIDE));
        found.shared_sort_unstable();
        found.dedup();
        let has = |name: &[u8]| found.binary_search(&name).is_ok();
        for name in &found {
            for word in words.get(name).into_iter().flatten() {
                let holder = holder_of(word);
                if holder.is_none_or(|holder| has(holder)) {
                    self.add(b"", word);
                }
            }
        }
    }
}

fn holder_of(word: &[u8]) -> Option<&[u8]> {
    let path = word.strip_prefix(b"p:")?;
    let end = bun_core::strings::index_of_char_usize(path, b'.')?;
    Some(&path[..end])
}

/// The name that a program would write for a word: `Buffer` for `g:Buffer`, `exit` for `p:process.exit`.
fn name_of(word: &[u8]) -> Option<&[u8]> {
    let name = match holder_of(word) {
        Some(holder @ (b"process" | b"Bun" | b"console")) => &word[b"p:".len() + holder.len() + 1..],
        Some(_) => return None,
        None => [&b"g:"[..], b"n:", b"w:", b"q:"]
            .into_iter()
            .find_map(|prefix| word.strip_prefix(prefix))?,
    };
    (identifiers(name).next() == Some(name)).then_some(name)
}

/// Those of `names` that stand anywhere in `file`, in one pass over it.
fn names_inside<'n>(file: &[u8], names: impl Iterator<Item = &'n [u8]>) -> Vec<&'n [u8]> {
    let mut by_start: FxHashMap<Start, Vec<&[u8]>> = FxHashMap::default();
    let mut begins = vec![false; 1 << 16];
    let pair = |bytes: &[u8]| usize::from(u16::from_le_bytes([bytes[0], bytes[1]]));
    for name in names {
        if let Some(start) = name.first_chunk::<SHORTEST_INSIDE>() {
            by_start.entry(*start).or_default().push(name);
            begins[pair(name)] = true;
        }
    }
    let mut found = Vec::new();
    for (at, start) in file.array_windows::<SHORTEST_INSIDE>().enumerate() {
        if !begins[pair(start)] {
            continue;
        }
        let Some(candidates) = by_start.get_mut(start) else {
            continue;
        };
        candidates.retain(|name| {
            let is_here = file[at..].starts_with(name);
            if is_here {
                found.push(*name);
            }
            !is_here
        });
    }
    found
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_word_has_the_name_that_a_program_writes() {
        for (word, name) in [
            (&b"g:Buffer"[..], Some(&b"Buffer"[..])),
            (b"w:toString", Some(b"toString")),
            (b"p:process.exit", Some(b"exit")),
            (b"p:Bun.*", None),
            (b"p:Intl.Collator", None),
            (b"i:fs", None),
            (b"build:options", None),
        ] {
            assert_eq!(name_of(word), name);
        }
    }

    #[test]
    fn a_name_counts_inside_of_a_longer_text() {
        let names = [&b"Buffer"[..], b"setTimeout", b"AbortController", b"process", b"get"];
        let file = b"\x7fELF\0processmainAbortControllerBuf\0setTimeout";
        let mut found = names_inside(file, names.into_iter());
        found.sort_unstable();
        assert_eq!(found, [&b"AbortController"[..], b"process", b"setTimeout"]);
    }
}
