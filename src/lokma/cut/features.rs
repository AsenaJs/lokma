//! Tells the runtime of a cut program what no cut program has.
//!
//! The runtime has a byte for each of its removable features (`src/trim/removable_features/state.rs`). Where a feature is
//! gone, its guards throw an error that says so, and nothing that needs the whole runtime runs: `--trace-event-categories`
//! of a process or of a Worker does not load `internal:process/pre_execution`. So `conditions.txt` leaves these features
//! and `Bun__preExecutionBootstrap` out of every program.
//!
//! The runtime does not count as trimmed. A trimmed one, and one with `--aot`, reads the `execArgv` of each Worker with the
//! parser of options, which a cut program may not have. A cut one says by itself what it ignores
//! (`warn_of_options_of_worker` in `src/runtime/cli/lokma_start.rs`).

use bun_removable_features::{Feature, RemovableFeatureState};

use crate::Error;
use crate::rules::{Kept, Rules};

/// No line of `conditions.txt` lets a function of these stay.
const NEVER_THERE: [Feature; 2] = [Feature::BunInfo, Feature::Tools];

/// The features that are there with one of some words. `conditions.txt` has the same words for their functions.
const THERE_WITH: [(Feature, &[&[u8]]); 2] = [
    (
        Feature::S3Client,
        &[
            b"p:Bun.s3",
            b"p:Bun.S3Client",
            b"p:Bun.*",
            b"q:s3",
            b"q:S3Client",
        ],
    ),
    (Feature::ReactCompiler, &[b"q:reactCompiler"]),
];

/// Marks the features as gone in a runtime that [`cut`](crate::cut) made, whose words `knows` tells. Their table is the only place with its magic in
/// front of nothing but zeros.
pub fn mark_features(
    runtime: &mut [u8],
    rules: &Rules,
    kept: &Kept,
    knows: impl Fn(&[u8]) -> bool,
) -> Result<(), Error> {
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
        .map(|&(feature, _)| Some(feature));
    let gone = rules.gone_features(kept).map(Feature::from_name);
    for feature in gone.chain(left_out).chain(NEVER_THERE.map(Some)) {
        let feature = feature.ok_or(Error::MalformedTables)?;
        runtime[removal + usize::from(feature.index())] = RemovableFeatureState::LEFT_OUT_BY_CUT;
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::rules::tests::rules;
    use bun_removable_features::{Removal, RuntimeRequirement};

    fn table() -> Vec<u8> {
        let mut table = vec![0; size_of::<RemovableFeatureState>()];
        table[..8].copy_from_slice(&RemovableFeatureState::MAGIC);
        table
    }

    fn mark(runtime: &mut [u8], words: &[&[u8]]) -> Result<(), Error> {
        let (tables, bytes) = rules();
        let rules = Rules::decode(&bytes, 8).unwrap();
        let kept = rules.keep(&tables, words.iter().copied());
        mark_features(runtime, &rules, &kept, |_| true)
    }

    #[test]
    fn the_features_are_marked_in_the_table_alone() {
        let with_resolver: &[&[u8]] = &[b"g:fetch", b"x:read"];
        let cases = [
            (
                &[][..],
                &[&[Feature::FileResolution], &NEVER_THERE[..]].concat()[..],
            ),
            (with_resolver, &NEVER_THERE),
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
    fn a_feature_is_there_with_one_of_its_words() {
        let has_s3 = |word: &[u8]| {
            let mut runtime = table();
            let (tables, bytes) = rules();
            let rules = Rules::decode(&bytes, 8).unwrap();
            let kept = rules.keep(&tables, []);
            mark_features(&mut runtime, &rules, &kept, |known| known == word).unwrap();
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
        let parts = ["bun_s3_signing", "bun_react_compiler::"];
        for ((feature, words), part) in THERE_WITH.into_iter().zip(parts) {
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
                wanted == found && pattern.contains(part)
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
        assert!(mark(&mut vec![0; 2000], &[]).is_err());
        assert!(mark(&mut [table(), table()].concat(), &[]).is_err());
        assert!(mark(&mut Vec::new(), &[]).is_err());
    }
}
