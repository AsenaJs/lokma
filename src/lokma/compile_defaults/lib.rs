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

/// The line of a build that keeps the parts of the runtime which the program does not reach, and leaves out the languages all
/// the same: nothing that it can read asks for one.
pub const NO_LANGUAGES_LINE: &str = "trim: left out the languages other than English, because nothing in the program asks for one; --keep=locale:de keeps them, for code that the build has not seen";

/// What the lines of `--sealed` say of a program that does not read `bunfig.toml`.
pub const NO_BUNFIG: &str =
    "bunfig.toml is not read at the start, --compile-autoload-bunfig reads it";

/// The same of one that reads it, with a runtime of its own.
pub const CUT_WITH_BUNFIG: &str = "bunfig.toml is read at the start, and what it preloads from disk finds only the parts of the runtime that stay";

/// The line of a `--sealed` build that trims, for a program that reads `bunfig.toml`.
pub const SEALED_WITH_BUNFIG_LINE: &str = "sealed: left out no more than --trim does, because --compile-autoload-bunfig lets bunfig.toml load files that the build has not seen, and they can use everything else";

/// The warning of a build whose program would follow `settings` of the `bunfig.toml` at `path`.
pub fn unread_bunfig_warning(path: &str, settings: &[&str]) -> String {
    format!(
        "{path} sets {}, and the executable does not read it at its start; --compile-autoload-bunfig makes it read the bunfig.toml of the folder that it is started in",
        settings.join(", ")
    )
}

/// The name of `Bun.build`, as the proof names what stands in its way.
pub const BUN_BUILD: &str = "Bun.build";

/// Why a build that trims by itself keeps the command line. Each holds the word or the name that says so, and its place.
#[derive(Clone, PartialEq, Eq, Debug)]
pub enum KeptFor {
    RunsScripts(String),
    BuildsAtRunTime(String),
}

/// The tools that leave a program which keeps the command line.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Tools {
    pub test_runner: bool,
    /// The linter, the formatter and the type checker.
    pub code_tools: bool,
}

/// A tool leaves only where the program does not reach it. The bundler is what runs the type checker and its neighbours.
pub fn tools_that_leave(reaches_test_runner: bool, reaches_bundler: bool) -> Tools {
    Tools {
        test_runner: !reaches_test_runner,
        code_tools: !reaches_bundler,
    }
}

/// The line of a build whose program keeps the command line. `reads_bunfig`: the executable still reads `bunfig.toml`.
pub fn kept_command_line_line(why: &KeptFor, tools: Tools, reads_bunfig: bool) -> String {
    let mut parts = Vec::new();
    if tools.test_runner {
        parts.push("the test runner");
    }
    if tools.code_tools {
        parts.extend(["the linter", "the formatter", "the type checker"]);
    }
    if !reads_bunfig {
        parts.push("bunfig.toml at the start");
    }
    let left_out = match parts.split_last() {
        None => "nothing".to_string(),
        Some((only, [])) => (*only).to_string(),
        Some((last, others)) => format!("{} and {last}", others.join(", ")),
    };
    let reason = match why {
        KeptFor::RunsScripts(what) => format!("the program can run a script on disk: {what}"),
        KeptFor::BuildsAtRunTime(what) => format!("the program builds at run time: {what}"),
    };
    format!(
        "trim: left out {left_out}; the command line stays because {reason}; --no-trim keeps all of it, --trim leaves the command line out too"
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
    fn a_tool_leaves_only_where_the_program_does_not_reach_it() {
        for (reaches_test_runner, reaches_bundler) in
            [(false, false), (false, true), (true, false), (true, true)]
        {
            let tools = tools_that_leave(reaches_test_runner, reaches_bundler);
            assert_eq!(tools.test_runner, !reaches_test_runner);
            assert_eq!(tools.code_tools, !reaches_bundler);
        }
    }

    #[test]
    fn the_line_of_a_kept_command_line_lists_what_left() {
        let scripts = KeptFor::RunsScripts("fork at a.js:1".to_string());
        let line = |test_runner, code_tools, reads_bunfig| {
            kept_command_line_line(
                &scripts,
                Tools {
                    test_runner,
                    code_tools,
                },
                reads_bunfig,
            )
        };
        for (got, left_out) in [
            (
                line(true, true, false),
                "the test runner, the linter, the formatter, the type checker and bunfig.toml at the start",
            ),
            (
                line(true, true, true),
                "the test runner, the linter, the formatter and the type checker",
            ),
            (
                line(false, true, false),
                "the linter, the formatter, the type checker and bunfig.toml at the start",
            ),
            (
                line(true, false, false),
                "the test runner and bunfig.toml at the start",
            ),
            (line(true, false, true), "the test runner"),
            (line(false, false, false), "bunfig.toml at the start"),
            (line(false, false, true), "nothing"),
        ] {
            let start = format!("trim: left out {left_out}; the command line stays because ");
            assert!(got.starts_with(&start), "{got}");
        }
    }

    #[test]
    fn the_line_of_a_kept_command_line_says_why() {
        let tools = tools_that_leave(false, false);
        let line = kept_command_line_line(
            &KeptFor::RunsScripts("fork at a.js:1".to_string()),
            tools,
            false,
        );
        assert!(line.contains("because the program can run a script on disk: fork at a.js:1; --no-trim keeps all of it, --trim leaves"));
        let line = kept_command_line_line(
            &KeptFor::BuildsAtRunTime("Bun.build at b.js:2".to_string()),
            tools,
            false,
        );
        assert!(
            line.contains("because the program builds at run time: Bun.build at b.js:2; --no-trim")
        );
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
