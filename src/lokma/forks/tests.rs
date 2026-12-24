use super::{EXTENSIONS, Named, forked};

const IMPORTS: &str =
    "import { fork } from \"node:child_process\";\nimport cluster from \"node:cluster\";\n";

fn named(source: &str) -> Vec<(String, Option<String>)> {
    read(&format!("{IMPORTS}{source}"))
}

fn read(source: &str) -> Vec<(String, Option<String>)> {
    let text = |bytes: Vec<u8>| String::from_utf8(bytes).unwrap();
    forked(source.as_bytes())
        .into_iter()
        .map(|Named { path, folder }| (text(path), folder.map(text)))
        .collect()
}

fn path(path: &str) -> Vec<(String, Option<String>)> {
    vec![(path.to_owned(), None)]
}

fn below(path: &str, folder: &str) -> Vec<(String, Option<String>)> {
    vec![(path.to_owned(), Some(folder.to_owned()))]
}

const AFTER: &str = ".on(\"exit\", code => console.log(\"exit\", code));\n";

#[test]
fn a_file_that_the_program_names() {
    for (text, expected) in [
        (r#"fork("./kid.js")"#, "./kid.js"),
        (
            r#"fork(path.join(import.meta.dirname, "kid.js"))"#,
            "./kid.js",
        ),
        (
            r#"fork(fileURLToPath(new URL("./kid.js", import.meta.url)))"#,
            "./kid.js",
        ),
        (
            r#"fork(fileURLToPath(import.meta.resolve("./kid.js")))"#,
            "./kid.js",
        ),
        (
            "const file = path.resolve(import.meta.dirname, \"./kid.js\");\nfork(file)",
            "././kid.js",
        ),
        (
            "const start = file => fork(file);\nstart(path.join(import.meta.dirname, \"kid.js\"))",
            "./kid.js",
        ),
        (r#"fork(require.resolve("./kid.js"))"#, "./kid.js"),
        (r#"fork(path.join(__dirname, "kid.js"))"#, "./kid.js"),
        (
            r#"fork(new URL("./kid.js", import.meta.url), [], {})"#,
            "./kid.js",
        ),
        (
            r#"require("node:child_process").fork(`./kid.js`)"#,
            "./kid.js",
        ),
        (
            "const start = (file: string) => fork(file);\nstart(\"./kid.js\")",
            "./kid.js",
        ),
        (
            "function start(a, file) {\n  return fork(file);\n}\nstart(1, \"./kid.js\")",
            "./kid.js",
        ),
        ("const file: string = \"./kid.js\"\nfork(file)", "./kid.js"),
    ] {
        assert_eq!(named(&format!("{text}{AFTER}")), path(expected), "{text}");
    }
    let cluster = "cluster.setupPrimary({ exec: \"./kid.js\" });\ncluster.fork()";
    assert_eq!(named(cluster), path("./kid.js"));
}

#[test]
fn the_folder_of_the_same_call() {
    for (text, file, folder) in [
        (r#"fork("./kid.js", { cwd: "sub" })"#, "./kid.js", "sub"),
        (r#"fork("kid.js", { cwd: "./sub" })"#, "kid.js", "./sub"),
        (
            r#"fork("./kid.js", { cwd: path.resolve("sub") })"#,
            "./kid.js",
            "sub",
        ),
        (
            r#"fork("./kid.js", { cwd: pathToFileURL(path.resolve("sub")) })"#,
            "./kid.js",
            "sub",
        ),
        (r#"fork("../kid.js", { cwd: "sub" })"#, "../kid.js", "sub"),
        (r#"fork("./kid.js", [], { cwd: "sub" })"#, "./kid.js", "sub"),
        (
            "const file = \"./kid.js\", cwd = \"sub\";\nfork(file, { cwd })",
            "./kid.js",
            "sub",
        ),
        (
            r#"cluster.setupPrimary({ exec: "kid.js", cwd: "sub" });"#,
            "kid.js",
            "sub",
        ),
        (
            r#"fork("./kid.js", [], { env, cwd: __dirname })"#,
            "./kid.js",
            ".",
        ),
    ] {
        assert_eq!(
            named(&format!("{text}{AFTER}")),
            below(file, folder),
            "{text}"
        );
    }
    for text in [
        r#"fork("./kid.js", { cwd: Buffer.from("sub") })"#,
        r#"fork("./kid.js", { cwd: process.cwd() })"#,
        r#"fork("./kid.js", ["sub"]); const other = { cwd: "sub" };"#,
    ] {
        assert_eq!(named(text), path("./kid.js"), "{text}");
    }
}

#[test]
fn what_does_not_reach_the_call() {
    for text in [
        r#"const configs = ["app.config.ts", "secret.local.js", "../outside.ts", "tools", "gen.js"];
           fork(process.argv[3]); console.log(configs.length)"#,
        r#"const known = ["vite.config.ts"]; if (process.argv[2] === "go") fork(process.argv[3]);"#,
        "// fork(\"secret.js\")\n/* fork(\"secret.js\") */",
        r#"existsSync("vite.config.ts")"#,
        r#"readFileSync(path.join(dir, "secret.js"))"#,
        r#"file === "x.js""#,
        r#"console.log("fork('x.js')", `fork("x.js") ${1}`, /fork\("x.js"\)/)"#,
        r#"prefork("x.js")"#,
        r#"function fork(name = "x.js") {}"#,
        r#"class Tree { fork(name) { return name; } }"#,
        r#"fork(["x.js"]); fork({ name: "x.js" })"#,
        r#"fork(production ? "x.js" : "y.js")"#,
        r#"fork(name === "x.js" && other)"#,
        r#"fork("x" + ".js")"#,
        "const file = \"x\"\n  + \".js\"; fork(file)",
        r#"fork(path.join(dir, "x.js"))"#,
        r#"const file = "x.js"; function start(file) { fork(file) }"#,
        r#"const file = "x.js"; for (const file of files) fork(file)"#,
        r#"const file = "x.js"; const { file: other } = config; fork(other)"#,
        r#"{ const file = "x.js"; } fork(file)"#,
        "const a = b => fork(b); const c = d => a(d); c(\"x.js\")",
    ] {
        assert_eq!(named(text), Vec::new(), "{text}");
    }
}

#[test]
fn text_that_is_no_code_does_not_hide_the_call() {
    for text in [
        "const view = <p>Don't</p>;\nfork(\"./kid.js\")",
        "const view = <a>x</a>; const other = <br/>;\nfork(\"./kid.js\")",
        "const quote = /[\"'`(]/g;\nfork(\"./kid.js\")",
        "const half = total / 2; fork(\"./kid.js\") / 1",
        "const s = `a ${ { b: \"}\" }.b } (`;\nfork(\"./kid.js\")",
    ] {
        assert_eq!(named(text), path("./kid.js"), "{text}");
    }
}

#[test]
fn every_call_of_a_function_that_forks() {
    let both = vec![("./a.js".to_owned(), None), ("./b.js".to_owned(), None)];
    let text = r#"const start = file => fork(file); start("./a.js"); start("./b.js")"#;
    assert_eq!(named(text), both);
    let joined =
        r#"function start(name) { fork(path.join(__dirname, name)) } start("a.js"); start("b.js")"#;
    assert_eq!(named(joined), both);
    let unknown = r#"const start = file => fork(file); start(name); start("./b.js")"#;
    assert_eq!(named(unknown), path("./b.js"));
    let folders = r#"const start = cwd => fork("w.js", { cwd }); start("a"); start("b")"#;
    let expected = [below("w.js", "a"), below("w.js", "b")].concat();
    assert_eq!(named(folders), expected);
}

#[test]
fn a_template_that_never_ends_is_tried_once() {
    let mut text = "fork(\"./kid.js\");\nif (a) /`/.test(b);\n".to_owned();
    text.push_str(&"x(`a${b(`c${d}`)}e`);\n".repeat(20_000));
    assert_eq!(named(&text), path("./kid.js"));
    let open = "fork(\"./kid.js\");\n".to_owned() + &"`a${".repeat(20_000);
    assert_eq!(named(&open), path("./kid.js"));
}

#[test]
fn what_hangs_on_the_module_does_not_look_at_cwd() {
    for text in [
        r#"fork(path.join(import.meta.dirname, "kid.js"), { cwd: "sub" })"#,
        r#"fork(path.join(__dirname, "kid.js"), { cwd: "sub" })"#,
        r#"fork(path.join(import.meta.dir, "kid.js"), { cwd: "sub" })"#,
        r#"fork(path.resolve("kid.js"), { cwd: "sub" })"#,
        r#"fork(new URL("./kid.js", import.meta.url).pathname, { cwd: dir })"#,
        r#"fork(fileURLToPath(import.meta.resolve("./kid.js")), { cwd: "sub" })"#,
        r#"fork(require.resolve("./kid.js"), { cwd: "sub" })"#,
        "const here = __dirname;\nfork(join(here, \"kid.js\"), { cwd: \"sub\" })",
    ] {
        let found = named(text);
        assert_eq!(found.len(), 1, "{text}");
        assert!(
            found[0].0.ends_with("kid.js") && found[0].1.is_none(),
            "{text}: {found:?}"
        );
    }
    assert_eq!(
        named(r#"fork("/srv/kid.js", { cwd: "sub" })"#),
        path("/srv/kid.js")
    );
    let relative = r#"fork(path.join("lib", "kid.js"), { cwd: "sub" })"#;
    assert_eq!(named(relative), below("lib/kid.js", "sub"));
}

#[test]
fn only_the_fork_of_child_process() {
    for (text, expected) in [
        (
            "import { fork as start } from \"child_process\";\nstart(\"./kid.js\")",
            "./kid.js",
        ),
        (
            "import * as cp from \"node:child_process\";\ncp.fork(\"./kid.js\")",
            "./kid.js",
        ),
        (
            "import cp, { spawn } from \"node:child_process\";\ncp?.fork?.(\"./kid.js\")",
            "./kid.js",
        ),
        (
            "const cp = require(\"child_process\");\ncp.fork(\"./kid.js\")",
            "./kid.js",
        ),
        (
            "const { fork: run } = require(\"node:child_process\");\nrun(\"./kid.js\")",
            "./kid.js",
        ),
        (
            "const run = require(\"child_process\").fork;\nrun(\"./kid.js\")",
            "./kid.js",
        ),
        ("require(\"child_process\").fork(\"./kid.js\")", "./kid.js"),
        (
            "const { fork } = await import(\"node:child_process\");\nfork(\"./kid.js\")",
            "./kid.js",
        ),
        (
            "import cp = require(\"child_process\");\ncp.fork(\"./kid.js\")",
            "./kid.js",
        ),
        (
            "import * as c from \"node:cluster\";\nc.setupMaster({ exec: \"./kid.js\" })",
            "./kid.js",
        ),
        (
            "const { setupPrimary } = require(\"cluster\");\nsetupPrimary({ exec: \"./kid.js\" })",
            "./kid.js",
        ),
    ] {
        assert_eq!(read(text), path(expected), "{text}");
    }
    for text in [
        "import { spawn } from \"child_process\";\noctokit.fork(\"config.js\")",
        "import * as cp from \"child_process\";\nthis.cp.fork(\"config.js\")",
        "import { spawn } from \"child_process\";\nfork(\"config.js\")",
        "import { fork } from \"./own\";\nfork(\"config.js\")",
        "function fork(name) {}\nfork(\"config.js\")",
        "import { fork } from \"child_process\";\n{ const fork = read; fork(\"config.js\") }",
        "import { fork } from \"child_process\";\nfunction a() { function fork() {} fork(\"config.js\") }",
        "import type { fork } from \"child_process\";\nfork(\"config.js\")",
        "const cluster = require(\"cluster\");\ncluster.fork(\"config.js\")",
        "const cp = require(\"child_process\");\ncp.setupPrimary({ exec: \"config.js\" })",
    ] {
        assert_eq!(read(text), Vec::new(), "{text}");
    }
}

#[test]
fn a_function_of_the_same_name_is_another_one() {
    for text in [
        r#"const start = f => fork(f); function other() { const start = x => read(x); start("secret.js") }"#,
        r#"const start = f => fork(f); function other() { function start(x) {} start("secret.js") }"#,
        r#"const start = f => fork(f); { class start {} start("secret.js") }"#,
        r#"const start = f => fork(f); function other(start) { start("secret.js") }"#,
        r#"const start = f => fork(f); class A { start(x) {} } a.start("secret.js")"#,
    ] {
        assert_eq!(named(text), Vec::new(), "{text}");
    }
    for text in [
        r#"function start(f) { fork(f) } function other() { start("./kid.js") }"#,
        r#"export default async function start(f) { fork(f) } start("./kid.js")"#,
        r#"const start: (f: string) => void = f => fork(f); start("./kid.js")"#,
        r#"const start = async function (f) { fork(f) }; start("./kid.js")"#,
        r#"start("./kid.js"); function start(f) { fork(f) }"#,
    ] {
        assert_eq!(named(text), path("./kid.js"), "{text}");
    }
}

#[test]
fn each_call_gives_its_arguments_together() {
    let both = [below("a.js", "x"), below("b.js", "y")].concat();
    let arrow = r#"const s = (f, cwd) => fork(f, { cwd }); s("a.js", "x"); s("b.js", "y")"#;
    assert_eq!(named(arrow), both);
    let options = r#"function s(f, dir) { const o = { cwd: dir }; fork(f, o) } s("a.js", "x"); s("b.js", "y")"#;
    assert_eq!(named(options), both);
    let setup = r#"const s = (exec, cwd) => cluster.setupPrimary({ exec, cwd }); s("a.js", "x"); s("b.js", "y")"#;
    assert_eq!(named(setup), both);
    let optional = r#"const s = (f, cwd) => fork(f, { cwd }); s("a.js"); s("b.js", "y")"#;
    assert_eq!(named(optional), [path("a.js"), below("b.js", "y")].concat());
}

#[test]
fn a_path_without_an_extension() {
    let found = forked(format!("{IMPORTS}fork(\"./server\", {{ cwd: \"sub\" }})").as_bytes());
    let places: Vec<(Option<&[u8]>, Vec<u8>)> = found[0].places();
    let sub: Option<&[u8]> = Some(b"sub");
    assert_eq!(places.len(), 2 * EXTENSIONS.len());
    assert_eq!(places[0], (sub, b"./server.tsx".to_vec()));
    assert_eq!(places[1], (sub, b"./server.ts".to_vec()));
    assert_eq!(places[EXTENSIONS.len()], (None, b"./server.tsx".to_vec()));
    let written = forked(format!("{IMPORTS}fork(\"./server.js\")").as_bytes());
    assert_eq!(written[0].places()[0], (None, b"./server.js".to_vec()));
}
