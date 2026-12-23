//! Tells the runtime of a cut program what no cut program has.
//!
//! The runtime has a byte for each of its removable features (`src/trim/removable_features/state.rs`). Where a feature is
//! gone, its guards throw an error that says so, and nothing that needs the whole runtime runs: `--trace-event-categories`
//! of a process or of a Worker does not load `internal:process/pre_execution`. So `conditions.txt` leaves these features
//! and `Bun__preExecutionBootstrap` out of every program.
//!
//! The runtime does not count as trimmed. A trimmed one reads the `execArgv` of each Worker with the parser of options,
//! which no cut program has.

use bun_removable_features::{Feature, RemovableFeatureState};

use crate::Error;
use crate::rules::{Kept, Rules};

/// No line of `conditions.txt` lets a function of these stay.
const NEVER_THERE: [Feature; 1] = [Feature::ReactCompiler];

/// Marks the features as gone in a runtime that [`cut`](crate::cut) made. Their table is the only place with its magic in
/// front of nothing but zeros.
pub fn mark_features(runtime: &mut [u8], rules: &Rules, kept: &Kept) -> Result<(), Error> {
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
    let removal = table + core::mem::offset_of!(RemovableFeatureState, removal);
    let gone = rules.gone_features(kept).map(Feature::from_name);
    for feature in gone.chain(NEVER_THERE.map(Some)) {
        let feature = feature.ok_or(Error::MalformedTables)?;
        runtime[removal + usize::from(feature.index())] = RemovableFeatureState::LEFT_OUT_BY_CUT;
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::rules::tests::rules;
    use bun_removable_features::RuntimeRequirement;

    fn table() -> Vec<u8> {
        let mut table = vec![0; size_of::<RemovableFeatureState>()];
        table[..8].copy_from_slice(&RemovableFeatureState::MAGIC);
        table
    }

    fn mark(runtime: &mut [u8], words: &[&[u8]]) -> Result<(), Error> {
        let (tables, bytes) = rules();
        let rules = Rules::decode(&bytes, 8).unwrap();
        mark_features(runtime, &rules, &rules.keep(&tables, words.iter().copied()))
    }

    #[test]
    fn the_features_are_marked_in_the_table_alone() {
        let with_resolver: &[&[u8]] = &[b"g:fetch", b"x:read"];
        let cases = [
            (
                &[][..],
                &[Feature::FileResolution, Feature::ReactCompiler][..],
            ),
            (with_resolver, &[Feature::ReactCompiler]),
        ];
        for (words, gone) in cases {
            let text = [&RemovableFeatureState::MAGIC[..], &[1; 600]].concat();
            let before = [&text[..], &table()].concat();
            let mut runtime = before.clone();
            mark(&mut runtime, words).unwrap();
            let marked: Vec<_> = (0..runtime.len())
                .filter(|&at| runtime[at] != before[at])
                .collect();
            let place = |field: usize| text.len() + field;
            let removal = place(core::mem::offset_of!(RemovableFeatureState, removal));
            let mut expected: Vec<_> = (gone.iter())
                .map(|feature| removal + usize::from(feature.index()))
                .collect();
            expected.sort_unstable();
            assert_eq!(marked, expected);
            let mark = RemovableFeatureState::LEFT_OUT_BY_CUT;
            assert!((expected.iter()).all(|&at| runtime[at] == mark));
        }
    }

    #[test]
    fn a_marked_runtime_is_not_whole() {
        let is_gone = |feature| NEVER_THERE.contains(&feature);
        assert!(!RuntimeRequirement::WholeRuntime.is_available_with(is_gone));
    }

    #[test]
    fn a_runtime_without_the_table_or_with_two_is_refused() {
        assert!(mark(&mut vec![0; 2000], &[]).is_err());
        assert!(mark(&mut [table(), table()].concat(), &[]).is_err());
        assert!(mark(&mut Vec::new(), &[]).is_err());
    }
}
