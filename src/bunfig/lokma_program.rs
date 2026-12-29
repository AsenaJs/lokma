//! Which settings of a `bunfig.toml` a program that `--compile` made would follow, if it read the file at its start.
//! `lokma build` names them where the program does not read it.
//!
//! Tried on programs of Bun: `env`, `logLevel`, `telemetry` and `[install]` change nothing in them.

use bun_alloc::Arena as Bump;
use bun_ast::Expr;
use bun_core::ZStr;
use bun_parsers::toml::TOML;

/// For every program.
const ALWAYS: [&str; 5] = [
    "preload",
    "smol",
    "serve.port",
    "console.depth",
    "run.noOrphans",
];

/// Only for files that the program loads from disk.
const FOR_CODE_FROM_DISK: [&str; 6] = [
    "define",
    "loader",
    "jsx",
    "jsxImportSource",
    "jsxFactory",
    "jsxFragment",
];

/// Gives the settings that the file has. None if there is no such file, or if it cannot be read as TOML.
pub fn settings_for_program(config_path: &ZStr, loads_code: bool) -> Vec<&'static str> {
    let options = bun_ast::ToSourceOptions { convert_bom: true };
    bun_ast::to_source(config_path, options)
        .map(|source| settings_in(&source, loads_code))
        .unwrap_or_default()
}

fn settings_in(source: &bun_ast::Source, loads_code: bool) -> Vec<&'static str> {
    bun_ast::initialize_store();
    let bump = Bump::borrowing_default();
    let Ok(file) = TOML::parse(source, &bun_ast::Log::init(), &bump, true) else {
        return Vec::new();
    };
    let for_code = FOR_CODE_FROM_DISK.iter().filter(|_| loads_code);
    ALWAYS
        .iter()
        .chain(for_code)
        .copied()
        .filter(|name| is_set(&file, name))
        .collect()
}

/// `false` is what a program does without the setting.
fn is_set(file: &Expr, name: &str) -> bool {
    let value = match name.split_once('.') {
        Some((section, name)) => file
            .get(section.as_bytes())
            .and_then(|section| section.get(name.as_bytes())),
        None => file.get(name.as_bytes()),
    };
    value.is_some_and(|value| value.as_bool() != Some(false))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn settings(text: &'static str, loads_code: bool) -> Vec<&'static str> {
        let source = bun_ast::Source::init_path_string(b"bunfig.toml", text.as_bytes());
        settings_in(&source, loads_code)
    }

    #[test]
    fn names_what_a_program_follows() {
        let text = "preload = [\"./a.ts\"]\nsmol = true\n[serve]\nport = 4000\n[console]\ndepth = 5\n[run]\nnoOrphans = true\n";
        assert_eq!(settings(text, false), ALWAYS);
    }

    #[test]
    fn a_setting_for_code_counts_where_code_is_loaded() {
        let text = "jsx = \"react\"\n[define]\nA = \"1\"\n";
        assert!(settings(text, false).is_empty());
        assert_eq!(settings(text, true), ["define", "jsx"]);
    }

    #[test]
    fn what_is_for_the_command_line_is_not_named() {
        let text = "smol = false\nlogLevel = \"error\"\nenv = false\n[test]\npreload = [\"./a.ts\"]\n[run]\nsilent = true\n[install]\nexact = true\n";
        assert!(settings(text, true).is_empty());
        assert!(settings("preload = [", true).is_empty());
    }
}
