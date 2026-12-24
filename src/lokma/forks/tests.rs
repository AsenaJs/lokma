use super::{Named, forked};

fn named(source: &str) -> Vec<(String, Option<String>)> {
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
