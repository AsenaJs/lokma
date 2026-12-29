//! What the options at the start mean for a program with a runtime of its own (`src/lokma/cut`).

use bun_removable_features::{Feature, RuntimeRequirement, can_run_uncompiled_code, is_cut};

use super::{
    Obstacle, OptionOrigin, build_of_this_executable, find_obstacle, find_unusable_option,
};

/// The first option of `words` that no cut runtime takes: one that runs code which no build has compiled, such as `--preload`
/// and `--hot`, or that is a part of the command line, such as `--install`. For a build that writes these options into the
/// executable: a runtime of its own would refuse them at each start.
pub(crate) fn option_that_no_cut_takes(words: &[Vec<u8>]) -> Option<Box<[u8]>> {
    let words: Vec<&[u8]> = words.iter().map(|word| &word[..]).collect();
    let is_refused_by_a_cut = |requirement| match requirement {
        RuntimeRequirement::RuntimeCode => Some(Obstacle::RunsOnlyCompiledCode),
        RuntimeRequirement::Feature(Feature::Install | Feature::Tools) => {
            Some(Obstacle::NoCommandLine)
        }
        _ => None,
    };
    match find_unusable_option(&words, is_refused_by_a_cut)?.origin {
        OptionOrigin::Flag(label) => Some(label),
        _ => None,
    }
}

/// For what a `bunfig.toml` loads. A program with a runtime of its own never has all of Bun, and a file that it loads gets an
/// error for a part that is missing. So what runs the file is enough. It has no package manager either, and the cut does not
/// mark that.
pub(super) fn obstacle_to_bunfig(requirement: RuntimeRequirement) -> Option<Obstacle> {
    let is_enough = |requirement: RuntimeRequirement| match requirement {
        RuntimeRequirement::RuntimeCode if is_cut() => can_run_uncompiled_code(),
        RuntimeRequirement::Feature(Feature::Install) if is_cut() => false,
        _ => requirement.is_available(),
    };
    find_obstacle(requirement, build_of_this_executable(), is_enough)
}
