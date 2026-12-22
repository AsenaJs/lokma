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
        pub(crate) fn has_flag(_flag: &[u8]) -> bool {
            false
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
        pub(crate) fn has_flag(_flag: &[u8]) -> bool {
            false
        }

        pub(crate) fn exec(_ctx: &mut ContextData, _args: &[&ZStr]) -> ! {
            exit_without("fmt")
        }
    }
}
