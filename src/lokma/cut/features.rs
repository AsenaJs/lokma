//! Tells the runtime of a cut program what no cut program has.
//!
//! The runtime has a byte for each of its removable features (`src/trim/removable_features/state.rs`). Where a feature is
//! gone, its guards throw an error that says so. Options that need the whole runtime, such as `--trace-event-categories` in
//! `BUN_OPTIONS`, are refused at the start of a runtime that counts as trimmed. `conditions.txt` leaves these features out of every program.

use bun_removable_features::{Feature, RemovableFeatureState, Removal};

use crate::Error;

const NEVER_THERE: [Feature; 2] = [Feature::Bundler, Feature::ReactCompiler];

/// Marks a runtime that [`cut`](crate::cut) made as trimmed, and the features as gone. Their table is the only place with its magic in front of
/// nothing but zeros.
pub fn mark_features(runtime: &mut [u8]) -> Result<(), Error> {
    let size = size_of::<RemovableFeatureState>();
    let magic = RemovableFeatureState::MAGIC;
    let is_table = |bytes: &[u8]| {
        bytes.starts_with(&magic) && bytes[magic.len()..].iter().all(|byte| *byte == 0)
    };
    let mut places = (0..runtime.len().saturating_sub(size - 1))
        .step_by(align_of::<RemovableFeatureState>())
        .filter(|&at| is_table(&runtime[at..at + size]));
    let (Some(table), None) = (places.next(), places.next()) else {
        return Err(Error::Missing("table of its removable features"));
    };
    let is_trimmed = table + core::mem::offset_of!(RemovableFeatureState, is_trimmed);
    runtime[is_trimmed..is_trimmed + 4].copy_from_slice(&1_u32.to_le_bytes());
    let removal = table + core::mem::offset_of!(RemovableFeatureState, removal);
    for feature in NEVER_THERE {
        runtime[removal + usize::from(feature.index())] = Removal::Unused as u8;
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    fn table() -> Vec<u8> {
        let mut table = vec![0; size_of::<RemovableFeatureState>()];
        table[..8].copy_from_slice(&RemovableFeatureState::MAGIC);
        table
    }

    #[test]
    fn the_features_are_marked_in_the_table_alone() {
        let text = [&RemovableFeatureState::MAGIC[..], &[1; 600]].concat();
        let before = [&text[..], &table()].concat();
        let mut runtime = before.clone();
        mark_features(&mut runtime).unwrap();
        let marked: Vec<_> = (0..runtime.len())
            .filter(|&at| runtime[at] != before[at])
            .collect();
        let place = |field: usize| text.len() + field;
        let removal = place(core::mem::offset_of!(RemovableFeatureState, removal));
        let mut expected = NEVER_THERE.map(|feature| removal + usize::from(feature.index()));
        expected.sort_unstable();
        assert_eq!(marked[1..], expected);
        assert!(
            expected
                .iter()
                .all(|&at| runtime[at] == Removal::Unused as u8)
        );
        let is_trimmed = place(core::mem::offset_of!(RemovableFeatureState, is_trimmed));
        assert_eq!((marked[0], runtime[is_trimmed]), (is_trimmed, 1));
    }

    #[test]
    fn a_runtime_without_the_table_or_with_two_is_refused() {
        assert!(mark_features(&mut vec![0; 2000]).is_err());
        assert!(mark_features(&mut [table(), table()].concat()).is_err());
        assert!(mark_features(&mut Vec::new()).is_err());
    }
}
