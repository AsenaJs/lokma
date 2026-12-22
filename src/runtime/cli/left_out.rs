//! `--code-tools=off` leaves the linter and the formatter out of the build. These are their commands then: they
//! say so and fail. The scripts `lint` and `fmt` of a project run as always, since those are looked for first.

use bun_core::{Global, Output, ZStr};

use super::command::ContextData;

pub(crate) fn exit_without(command: &str) -> ! {
    Output::err_generic(
        "bun {} is not in this build: it was built with --code-tools=off",
        (command,),
    );
    Global::exit(1);
}

pub(crate) mod lint_command {
    use super::{ContextData, ZStr, exit_without};

    pub(crate) struct LintCommand;

    impl LintCommand {
        /// Whether `flag` is one of `bun lint` that means something else to `bun`: `-ptsconfig.json` is its `--print`.
        pub(crate) fn has_flag(flag: &[u8]) -> bool {
            matches!(flag, [b'-', b'p', _, ..])
        }

        pub(crate) fn exec(_ctx: &mut ContextData, _args: &[&ZStr]) -> ! {
            exit_without("lint")
        }
    }
}

pub(crate) mod format_command {
    use super::{ContextData, ZStr, exit_without};

    pub(crate) struct FormatCommand;

    impl FormatCommand {
        /// Whether `flag` is one of `bun fmt` that means something else to `bun`: its `--loader` and `--origin` take the
        /// next argument.
        pub(crate) fn has_flag(flag: &[u8]) -> bool {
            matches!(flag, b"-l" | b"-u")
        }

        pub(crate) fn exec(_ctx: &mut ContextData, _args: &[&ZStr]) -> ! {
            exit_without("fmt")
        }
    }
}
