//! Tells the runtime of a cut program what no cut program has.
//!
//! The runtime has a byte for each of its removable features (`src/trim/removable_features/state.rs`). Where a feature is
//! gone, its guards throw an error that says so, and nothing that needs the whole runtime runs: `--trace-event-categories`
//! of a process or of a Worker does not load `internal:process/pre_execution`. So `conditions.txt` leaves these features
//! and `Bun__preExecutionBootstrap` out of every program.
//!
//! The runtime does not count as trimmed. A trimmed one reads the `execArgv` of each Worker with the parser of options,
//! which no cut program has.

use bun_removable_features::{Feature, RemovableFeatureState, Removal};

use crate::Error;

const NEVER_THERE: [Feature; 4] = [
    Feature::Bundler,
    Feature::BunInfo,
    Feature::ReactCompiler,
    Feature::Tools,
];

/// The features that are there with one of some words. `conditions.txt` has the same words for their functions.
const THERE_WITH: [(Feature, &[&[u8]]); 1] = [(
    Feature::S3Client,
    &[
        b"p:Bun.s3",
        b"p:Bun.S3Client",
        b"p:Bun.*",
        b"q:s3",
        b"q:S3Client",
    ],
)];

/// Marks the features as gone in a runtime that [`cut`](crate::cut) made, whose words `knows` tells. Their table is the only place with its magic in
/// front of nothing but zeros.
pub fn mark_features(runtime: &mut [u8], knows: impl Fn(&[u8]) -> bool) -> Result<(), Error> {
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
    let left_out = THERE_WITH
        .iter()
        .filter(|(_, words)| !words.iter().any(|word| knows(word)))
        .map(|&(feature, _)| feature);
    for feature in NEVER_THERE.into_iter().chain(left_out) {
        runtime[removal + usize::from(feature.index())] = Removal::Unused as u8;
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use bun_removable_features::RuntimeRequirement;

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
        mark_features(&mut runtime, |_| true).unwrap();
        let marked: Vec<_> = (0..runtime.len())
            .filter(|&at| runtime[at] != before[at])
            .collect();
        let removal = text.len() + core::mem::offset_of!(RemovableFeatureState, removal);
        let mut expected = NEVER_THERE.map(|feature| removal + usize::from(feature.index()));
        expected.sort_unstable();
        assert_eq!(marked, expected);
        assert!(
            expected
                .iter()
                .all(|&at| runtime[at] == Removal::Unused as u8)
        );
    }

    #[test]
    fn a_feature_is_there_with_one_of_its_words() {
        let has_s3 = |word: &[u8]| {
            let mut runtime = table();
            mark_features(&mut runtime, |known| known == word).unwrap();
            let removal = core::mem::offset_of!(RemovableFeatureState, removal);
            runtime[removal + usize::from(Feature::S3Client.index())] == Removal::Present as u8
        };
        assert!(has_s3(b"q:s3"));
        assert!(has_s3(b"p:Bun.*"));
        assert!(!has_s3(b"p:Bun.serve"));
    }

    /// Whatever keeps the functions of a feature has to keep the feature, or its guards refuse what is there.
    #[test]
    fn the_conditions_have_the_words_of_the_features() {
        let conditions = include_str!("conditions.txt");
        for (feature, words) in THERE_WITH {
            let is_same = |line: &str| {
                let (condition, pattern) = line.split_once('\t').unwrap_or_default();
                let mut wanted: Vec<_> = words
                    .iter()
                    .filter(|word| !word.ends_with(b"*"))
                    .map(|word| str::from_utf8(word).unwrap())
                    .collect();
                let mut found: Vec<_> = condition.split(' ').collect();
                wanted.sort_unstable();
                found.sort_unstable();
                wanted == found && pattern.contains("bun_s3_signing")
            };
            assert!(conditions.lines().any(is_same), "{feature:?}");
        }
    }

    #[test]
    fn a_marked_runtime_is_not_whole() {
        let is_gone = |feature| NEVER_THERE.contains(&feature);
        assert!(!RuntimeRequirement::WholeRuntime.is_available_with(is_gone));
    }

    #[test]
    fn a_runtime_without_the_table_or_with_two_is_refused() {
        assert!(mark_features(&mut vec![0; 2000], |_| true).is_err());
        assert!(mark_features(&mut [table(), table()].concat(), |_| true).is_err());
        assert!(mark_features(&mut Vec::new(), |_| true).is_err());
    }
}
