//! The formats and the resolved locales that were used last: `localeCompare` and `toLocaleString` ask for the same ones again and
//! again.

use crate::common::memory::{best_effort, set_oom, try_insert};
use crate::common::utypes::UErrorCode;
use std::rc::Rc;

const CAPACITY: usize = 16;

/// Whether `whole` is `parts` in a row, without putting them together.
pub(super) fn is_concat(whole: &[u8], parts: &[&[u8]]) -> bool {
    parts.iter().try_fold(whole, |rest, part| rest.strip_prefix(*part)).is_some_and(<[u8]>::is_empty)
}

pub(super) struct Recent<K, V>(Vec<(K, Rc<V>)>);

impl<K: PartialEq, V> Recent<K, V> {
    pub(super) const fn new() -> Self {
        Self(Vec::new())
    }

    /// The format for `key`, which moves to the front.
    pub(super) fn get(&mut self, key: &K) -> Option<Rc<V>> {
        self.find(|known| known == key)
    }

    /// `get` for a key that would have to be allocated to be compared.
    pub(super) fn find(&mut self, is_key: impl Fn(&K) -> bool) -> Option<Rc<V>> {
        let index = self.0.iter().position(|(known, _)| is_key(known))?;
        self.0.get_mut(..=index)?.rotate_right(1);
        self.0.first().map(|(_, value)| Rc::clone(value))
    }

    /// Without memory for the list, `value` is not remembered.
    pub(super) fn add(&mut self, key: K, value: V) -> Result<Rc<V>, UErrorCode> {
        let value = Rc::try_new(value).map_err(set_oom)?;
        self.0.truncate(CAPACITY - 1);
        let _ = best_effort(|| try_insert(&mut self.0, 0, (key, Rc::clone(&value))));
        Ok(value)
    }
}
