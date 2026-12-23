//! `shadow.c` in front of a small program (`shadow_program.c`) that knows its own functions. Needs a C compiler: `$CC`, or
//! `cc`.

#![cfg(all(target_os = "linux", target_arch = "x86_64", target_env = "gnu"))]
#![allow(clippy::disallowed_methods, clippy::disallowed_types)]

use std::ffi::OsStr;
use std::path::{Path, PathBuf};
use std::process::Command;

fn output_of(command: &mut Command) -> String {
    let output = command.output().expect("cannot start");
    let errors = String::from_utf8_lossy(&output.stderr);
    assert!(
        output.status.success(),
        "{command:?}: {} {errors}",
        output.status
    );
    String::from_utf8(output.stdout).unwrap()
}

/// Offsets as `shadow_offsets.c` writes them, for the structures of the program and not for those of the engine.
const ENGINE: &str = "
#define CONTEXT_RUNTIME 0
#define CONTEXT_LINK 8
#define RUNTIME_FRAME 0
#define RUNTIME_ATOMS 8
#define RUNTIME_ATOM_COUNT 16
#define FRAME_BEFORE 0
#define FRAME_FUNCTION 8
#define OBJECT_CLASS 0
#define OBJECT_CODE 8
#define CODE_NAME 0
#define CODE_FILE 4
#define CODE_LINE 8
#define CODE_COLUMN 12
#define CLASS_FUNCTION 1
#define CLASS_GENERATOR 2
#define CLASS_ASYNC 3
#define CLASS_ASYNC_GENERATOR 4
#define STRING_TEXT 4
";

/// The library and the program in a folder of their own, which goes with this.
struct Built {
    folder: PathBuf,
    library: PathBuf,
    program: PathBuf,
}

impl Built {
    fn new(name: &str) -> Self {
        let here = Path::new(env!("CARGO_MANIFEST_DIR"));
        let folder =
            std::env::temp_dir().join(format!("lokma-shadow-{}-{name}", std::process::id()));
        std::fs::create_dir_all(&folder).unwrap();
        let [library, program, engine] =
            ["shadow.so", "program", "engine.h"].map(|name| folder.join(name));
        std::fs::write(&engine, ENGINE).unwrap();
        let compiler = std::env::var_os("CC").unwrap_or_else(|| "cc".into());
        let with_engine = format!("-DLOKMA_SHADOW_ENGINE=\"{}\"", engine.display());
        output_of(
            Command::new(&compiler)
                .args(["-O2", "-shared", "-fPIC", &with_engine, "-o"])
                .args([&library, &here.join("shadow.c")]),
        );
        output_of(
            Command::new(&compiler)
                .args([
                    "-O0",
                    "-no-pie",
                    "-fno-pic",
                    "-pthread",
                    &with_engine,
                    "-o",
                ])
                .args([&program, &here.join("tests/shadow_program.c")]),
        );
        Self {
            folder,
            library,
            program,
        }
    }

    /// Writes a list, which a run deletes, and gives the addresses that the program says.
    fn list(&self, name: &str) -> (PathBuf, String) {
        let list = self.folder.join(name);
        let addresses = output_of(Command::new(&self.program).arg("list").arg(&list));
        (list, addresses)
    }

    fn shadowed(&self, list: &Path, report: impl AsRef<OsStr>) -> Command {
        let mut command = Command::new(&self.program);
        command
            .current_dir(&self.folder)
            .env("LD_PRELOAD", &self.library)
            .env("LOKMA_SHADOW", list)
            .env("LOKMA_SHADOW_OUT", report);
        command
    }

    fn report(&self, name: &str) -> String {
        std::fs::read_to_string(self.folder.join(name)).unwrap()
    }
}

impl Drop for Built {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.folder);
    }
}

#[test]
fn a_call_from_what_stays_is_reported_and_nothing_else_changes() {
    let built = Built::new("calls");
    let (list, addresses) = built.list("list");
    let plain = output_of(&mut Command::new(&built.program));
    let shadowed = output_of(&mut built.shadowed(&list, "report"));
    let lines = built.report("report");

    assert_eq!(
        plain,
        "0 times errno was lost\n33\nthe text\n0 times errno was lost\n1 of 1 signals\n2 of 2 signals\n\
         3 of 3 signals\n4 of 4 signals, then the default\nnot shown\n"
    );
    assert_eq!(shadowed, plain);
    assert!(!list.exists());

    let addresses: Vec<&str> = addresses.split_whitespace().collect();
    let [inside, gone, other, caller, asked, module, breakpoint] = addresses[..] else {
        panic!("{addresses:?}");
    };
    assert!(!lines.contains(&format!("call {inside} ")), "{lines}");
    assert!(!lines.contains(&format!("call {breakpoint} ")), "{lines}");
    let place = u64::from_str_radix(caller, 16).unwrap();
    for called in [gone, other] {
        let start = format!("call {called} ");
        let calls: Vec<&str> = lines
            .lines()
            .filter_map(|line| line.strip_prefix(&start))
            .collect();
        let [from] = calls[..] else {
            panic!("{called} is called from {calls:?}: {lines}");
        };
        let from = u64::from_str_radix(from, 16).unwrap();
        assert!((place..place + 300).contains(&from), "{lines}");
    }
    let start = format!("call {asked} ");
    let askers: Vec<&str> = lines
        .lines()
        .filter_map(|line| line.strip_prefix(&start))
        .map(|rest| rest.split_once(' ').map_or("", |(_, asker)| asker))
        .collect();
    assert_eq!(
        askers,
        ["node:fs|readFile", "node:fs|:1:2", "node:fs|:12:5"],
        "{lines}"
    );
    assert!(lines.starts_with("watched 7\n"), "{lines}");
    assert!(
        lines.contains(&format!("builtin {module} 0 node:fs|:12:5\n")),
        "{lines}"
    );
    assert!(lines.contains("child other\n"), "{lines}");
}

#[test]
fn a_signal_during_a_stepped_instruction_waits() {
    let built = Built::new("storm");
    let (list, _) = built.list("list");
    let shadowed = output_of(built.shadowed(&list, "report").arg("storm"));
    assert_eq!(shadowed, "the storm is over\n");
}

#[test]
fn a_blocked_trap_that_the_program_inherits_does_not_end_it() {
    let built = Built::new("blocked");
    let (list, _) = built.list("list");
    let output = output_of(
        Command::new(&built.program)
            .arg("blocked")
            .args([&built.library, &list, &built.folder.join("report")]),
    );
    assert_eq!(output, "7\n");
    let lines = built.report("report");
    assert!(lines.contains("call "), "{lines}");
}

#[test]
fn a_report_that_cannot_be_written_ends_the_run() {
    let built = Built::new("unwritable");
    let (list, _) = built.list("list");
    let output = built
        .shadowed(&list, "no folder/report")
        .output()
        .expect("cannot start");
    let errors = String::from_utf8_lossy(&output.stderr);
    assert_eq!(output.status.code(), Some(125), "{errors}");
    assert!(errors.starts_with("shadow run: "), "{errors}");
}
