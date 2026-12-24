//! `Intl.Segmenter` by the rules and dictionaries of ICU.

use super::locale;
use super::{Failed, run};
use crate::common::brkiter::BreakIterator;
use crate::common::locid::Locale;
use crate::common::memory::try_push;
use crate::common::rbbi::UBRK_DONE;
use crate::common::utypes::{U_UNSUPPORTED_ERROR, UErrorCode};

/// Rule statuses from here on are of words, numbers and ideographs.
const WORD_NONE_LIMIT: i32 = 100;

/// The end of every segment of `text`, and whether the segment is a word. `granularity` is `grapheme`, `word` or
/// `sentence` as 0 to 2.
#[inline(never)]
pub fn boundaries(id: u32, granularity: u8, text: &[u16]) -> Result<Vec<(u32, bool)>, Failed> {
    bun_removable_features::removable_definition!(IntlSegmenter, boundaries);
    run(|| {
        let entry = locale::entry(id).ok_or(U_UNSUPPORTED_ERROR)?;
        let locale = Locale::new(Some(entry.icu));
        let mut iterator = match granularity {
            0 => BreakIterator::create_character_instance(&locale),
            1 => BreakIterator::create_word_instance(&locale),
            _ => BreakIterator::create_sentence_instance(&locale),
        }?;
        if i32::try_from(text.len()).is_err() {
            return Err::<_, UErrorCode>(U_UNSUPPORTED_ERROR);
        }
        let mut result = Vec::new();
        iterator.first(text);
        loop {
            let end = iterator.next(text);
            if end == UBRK_DONE {
                return Ok(result);
            }
            try_push(&mut result, (end as u32, iterator.get_rule_status() >= WORD_NONE_LIMIT))?;
        }
    })
}
