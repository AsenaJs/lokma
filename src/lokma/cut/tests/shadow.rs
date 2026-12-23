//! `shadow.c` in front of a small program (`shadow_program.c`) that knows its own functions. Needs a C compiler: `$CC`, or
//! `cc`.

#![cfg(all(target_os = "linux", target_arch = "x86_64", target_env = "gnu"))]
#![allow(clippy::disallowed_methods, clippy::disallowed_types)]

use std::path::Path;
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

#[test]
fn a_call_from_what_stays_is_reported_and_nothing_else_changes() {
    let here = Path::new(env!("CARGO_MANIFEST_DIR"));
    let folder = std::env::temp_dir().join(format!("lokma-shadow-{}", std::process::id()));
    std::fs::create_dir_all(&folder).unwrap();
    let [library, program, list, report] =
        ["shadow.so", "program", "list", "report"].map(|name| folder.join(name));
    let compiler = std::env::var_os("CC").unwrap_or_else(|| "cc".into());
    output_of(
        Command::new(&compiler)
            .args(["-O2", "-shared", "-fPIC", "-o"])
            .args([&library, &here.join("shadow.c")]),
    );
    output_of(
        Command::new(&compiler)
            .args(["-O0", "-no-pie", "-fno-pic", "-o"])
            .args([&program, &here.join("tests/shadow_program.c")]),
    );
    let addresses = output_of(Command::new(&program).arg("list").arg(&list));
    let plain = output_of(&mut Command::new(&program));
    let shadowed = output_of(
        Command::new(&program)
            .env("LD_PRELOAD", &library)
            .env("LOKMA_SHADOW", &list)
            .env("LOKMA_SHADOW_OUT", &report),
    );
    let lines = std::fs::read_to_string(&report).unwrap();
    let is_list_there = list.exists();
    std::fs::remove_dir_all(&folder).unwrap();

    assert_eq!(
        plain,
        "33\nthe text\n1 of 1 signals\n2 of 2 signals\nnot shown\n"
    );
    assert_eq!(shadowed, plain);
    assert!(!is_list_there);

    let addresses: Vec<&str> = addresses.split_whitespace().collect();
    let [inside, gone, other, caller, module] = addresses[..] else {
        panic!("{addresses:?}");
    };
    assert!(!lines.contains(&format!("call {inside} ")), "{lines}");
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
        assert!((place..place + 200).contains(&from), "{lines}");
    }
    assert!(lines.starts_with("watched 3\n"), "{lines}");
    assert!(lines.contains(&format!("builtin {module} 0\n")), "{lines}");
    assert!(lines.contains("child other\n"), "{lines}");
}
