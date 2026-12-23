//! What `lokma build --compile` leaves out by itself. Without a flag the command line of the runtime leaves, as with
//! `--trim`. The parts that the program does not reach leave too, as with `--sealed`, where the build can prove that no
//! code arrives which it has not seen. A program that can run a script on disk keeps the command line, and loses only
//! what such a script is not expected to need. `--no-trim` keeps all of it. What the build reads from its own output and
//! from the command line is in `src/runtime/cli/lokma_compile.rs`.

#![forbid(unsafe_code)]

mod proof;
mod scripts;

pub use proof::{NO_FILE, Obstacle, Proof, Seen};
pub use scripts::{ScriptRunner, runs_scripts_on_disk};

#[cfg(test)]
use bun_sema_standalone as _;

/// What the command line of a build says.
#[derive(Clone, Copy, Default, Debug)]
pub struct Flags {
    pub compiles: bool,
    /// `--no-trim`.
    pub keeps_all: bool,
    /// A flag that asks for a cut itself.
    pub asks_for_a_cut: Option<&'static str>,
    pub compiles_ahead_of_time: bool,
    /// `--target=browser` with HTML entry points makes a page and no executable.
    pub targets_browser: bool,
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Choice {
    /// The build does what its flags say.
    AsWritten,
    /// The build leaves out the command line of the runtime.
    Trims,
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Refusal {
    KeepsWithoutCompile,
    KeepsAndCuts(&'static str),
}

impl Refusal {
    pub fn message(self) -> String {
        match self {
            Refusal::KeepsWithoutCompile => "--no-trim requires --compile".to_string(),
            Refusal::KeepsAndCuts(flag) => format!("Cannot use both --no-trim and {flag}"),
        }
    }
}

/// `can_be_cut` says whether the runtime that the executable is built from has a table of its parts. A runtime without
/// one, such as a debug build, is copied whole, as before.
pub fn choose(flags: Flags, can_be_cut: impl FnOnce() -> bool) -> Result<Choice, Refusal> {
    if flags.keeps_all {
        if !flags.compiles {
            return Err(Refusal::KeepsWithoutCompile);
        }
        return match flags.asks_for_a_cut {
            Some(flag) => Err(Refusal::KeepsAndCuts(flag)),
            None => Ok(Choice::AsWritten),
        };
    }
    let is_left_to_us = flags.compiles
        && flags.asks_for_a_cut.is_none()
        && !flags.compiles_ahead_of_time
        && !flags.targets_browser;
    Ok(match is_left_to_us && can_be_cut() {
        true => Choice::Trims,
        false => Choice::AsWritten,
    })
}

const COMMAND_LINE: &str =
    "Bun's command line (build, test, install and running a script on disk, also for fork())";

/// The first line that a build prints about what it left out by itself. `parts` is what left because the program does not
/// reach it, `None` where the build could not prove that no code arrives. `reads_bunfig`: the executable still reads
/// `bunfig.toml` at its start, as `--compile-autoload-bunfig` asks for.
pub fn left_out_line(parts: Option<&[&str]>, reads_bunfig: bool) -> String {
    let others = match reads_bunfig {
        true => " and BUN_BE_BUN=1",
        false => ", bunfig.toml and BUN_BE_BUN=1",
    };
    match parts {
        Some(parts) if !parts.is_empty() => format!(
            "trim: left out {COMMAND_LINE}{others}, and as no code arrives that the build has not seen: {}; --no-trim keeps them",
            parts.join(", ")
        ),
        _ => format!("trim: left out {COMMAND_LINE}{others}; --no-trim keeps them"),
    }
}

/// The line of a build whose program can run a script on disk, and therefore keeps the command line. `what` names the word
/// that says so, and its place.
pub fn kept_command_line_line(what: &str, reads_bunfig: bool) -> String {
    let parts = match reads_bunfig {
        true => "the test runner, the linter, the formatter and the type checker",
        false => {
            "the test runner, the linter, the formatter, the type checker and bunfig.toml at the start"
        }
    };
    format!(
        "trim: left out {parts}; the command line stays because the program can run a script on disk: {what}; --no-trim keeps all of it, --trim leaves the command line out too"
    )
}

/// How many obstacles the line names.
pub const SHOWN_OBSTACLES: usize = 3;

/// The line about what stands in the way of the proof. Each entry of `shown` names one obstacle and its place, and
/// `others` counts the ones that are not named.
pub fn in_the_way_line(shown: &[String], others: usize) -> String {
    let mut line = format!(
        "trim: the parts that the program does not reach stay, because code may arrive that the build has not seen: {}",
        shown.join(", ")
    );
    if others > 0 {
        line.push_str(&format!(" and {others} more"));
    }
    line.push_str(". --sealed promises that none does and leaves them out");
    line
}

#[cfg(test)]
mod tests {
    use super::*;

    fn flags() -> Flags {
        Flags {
            compiles: true,
            ..Flags::default()
        }
    }

    #[test]
    fn a_compile_without_a_flag_trims() {
        assert_eq!(choose(flags(), || true), Ok(Choice::Trims));
    }

    #[test]
    fn a_runtime_without_a_table_is_copied_whole() {
        assert_eq!(choose(flags(), || false), Ok(Choice::AsWritten));
    }

    #[test]
    fn a_build_that_says_what_to_cut_is_left_alone() {
        for flags in [
            Flags {
                compiles: false,
                ..flags()
            },
            Flags {
                keeps_all: true,
                ..flags()
            },
            Flags {
                asks_for_a_cut: Some("--sealed"),
                ..flags()
            },
            Flags {
                compiles_ahead_of_time: true,
                ..flags()
            },
            Flags {
                targets_browser: true,
                ..flags()
            },
        ] {
            assert_eq!(
                choose(flags, || panic!("not asked")),
                Ok(Choice::AsWritten),
                "{flags:?}"
            );
        }
    }

    #[test]
    fn keeping_all_and_cutting_is_refused() {
        let both = Flags {
            keeps_all: true,
            asks_for_a_cut: Some("--trim"),
            ..flags()
        };
        assert_eq!(choose(both, || true), Err(Refusal::KeepsAndCuts("--trim")));
        let without = Flags {
            keeps_all: true,
            ..Flags::default()
        };
        assert_eq!(choose(without, || true), Err(Refusal::KeepsWithoutCompile));
    }

    #[test]
    fn bunfig_is_named_only_when_it_is_left_out() {
        for parts in [None, Some(&["Sql"][..])] {
            assert!(left_out_line(parts, false).contains(", bunfig.toml and BUN_BE_BUN=1"));
            assert!(!left_out_line(parts, true).contains("bunfig"));
            assert!(left_out_line(parts, true).contains("fork()) and BUN_BE_BUN=1"));
        }
    }

    #[test]
    fn a_program_that_runs_scripts_is_told_what_stays() {
        let line = kept_command_line_line("fork at a.js:1", false);
        assert!(
            line.contains("the type checker and bunfig.toml at the start; the command line stays")
        );
        assert!(line.contains(
            "a script on disk: fork at a.js:1; --no-trim keeps all of it, --trim leaves"
        ));
        assert!(!kept_command_line_line("fork at a.js:1", true).contains("bunfig"));
    }

    #[test]
    fn the_lines_name_the_flag_that_brings_it_back() {
        assert!(left_out_line(None, false).ends_with("--no-trim keeps them"));
        assert!(left_out_line(Some(&["Sql", "Ffi"]), false).contains("Sql, Ffi; --no-trim"));
        let shown = [
            "eval at a.js:1".to_string(),
            "Function at b.js:2".to_string(),
        ];
        assert!(in_the_way_line(&shown, 2).contains("b.js:2 and 2 more. --sealed"));
        assert!(in_the_way_line(&shown, 0).contains("b.js:2. --sealed"));
    }
}
