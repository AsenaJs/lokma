//! The order of the letters of a language that the root order of CLDR does not have, as for `ç` after every word with
//! `c`: each such letter is written as the letter that it follows and `U+FFFF`, which has the highest primary weight.

use crate::tables::{self, LANGUAGE_COUNT};
use std::sync::OnceLock;

type Letters = Vec<(Vec<u16>, Vec<u16>)>;

fn letters(language: u8) -> &'static [(Vec<u16>, Vec<u16>)] {
    static LETTERS: [OnceLock<Letters>; LANGUAGE_COUNT] = [const { OnceLock::new() }; LANGUAGE_COUNT];
    let index = usize::from(language).min(LANGUAGE_COUNT - 1);
    LETTERS[index].get_or_init(|| {
        let mut letters: Letters = tables::language(language)
            .words
            .lines()
            .iter()
            .filter_map(|line| line.strip_prefix("collation/")?.split_once('\t'))
            .map(|(from, to)| (from.encode_utf16().collect(), to.encode_utf16().collect()))
            .collect();
        letters.sort_by_key(|(from, _)| std::cmp::Reverse(from.len()));
        letters
    })
}

/// What the root collator compares in the place of `text`. `None` for a language that has the root order.
pub fn key(language: u8, text: &[u16]) -> Option<Vec<u16>> {
    let letters = letters(language);
    if letters.is_empty() {
        return None;
    }
    let mut key = Vec::with_capacity(text.len() + 8);
    let mut rest = text;
    while let Some((&first, after)) = rest.split_first() {
        match letters.iter().find(|(from, _)| rest.starts_with(from)) {
            Some((from, to)) => {
                key.extend_from_slice(to);
                rest = &rest[from.len()..];
            }
            None => {
                key.push(first);
                rest = after;
            }
        }
    }
    Some(key)
}
