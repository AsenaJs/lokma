//! Whether code can arrive at run time that the build has not seen: text that is run as code, a module or a file whose
//! name is only known then, or native code. The reader of the bytecode (`src/quickjs/glue/uses.c`) says what each file
//! of the program does. **In doubt, it can.**
//!
//! One thing counts as proved that a program could still turn into code: `Function` as the type of a decorated member. The
//! transpiler writes `__legacyMetadataTS("design:type", Function)` for every decorated method, and `Reflect.metadata` only
//! stores it. A program that fetches it with `Reflect.getMetadata` and calls it with a text gets the function that the text
//! says: the parser is in every executable that names `Function`. If the text names a part that was left out, the call
//! throws an error with the code `ERR_FEATURE_REMOVED` that names the part. The parts whose absence has no error stay in
//! such an executable (`FOR_EVALUATED_TEXT` in `src/trim/services.rs`). The same holds for `Function.prototype` that a program
//! only makes the prototype of an object. A program can also get to a `Function` that it never names, from the `constructor`
//! of a value that the reader does not know. There the channel to the parent process has an error too
//! (`refuse_left_out_channel` in `src/runtime/lokma_removed_parts.rs`).
//!
//! Code from text that a library makes of its own pieces, as Zod does for a schema, is no code from outside. The reader knows
//! such a library by the shape of its code, and only the ones in `src/quickjs/glue/uses_generators.h`.

use bun_paths::Path;
use bun_trim::{is_data_file, is_known_module};

/// One thing that the reader saw in a file of the program.
#[derive(Clone, Copy, Debug)]
pub enum Seen<'a> {
    /// A name such as `Bun.serve` is read.
    Path(&'a [u8]),
    /// All below a name may be used. An empty name is the global object.
    AllOf(&'a [u8]),
    /// A name is called or constructed.
    Call(&'a [u8]),
    /// Text is run as code in a way that no name tells.
    RunsText(&'a [u8]),
    /// A module is imported or required by this name.
    Module(&'a [u8]),
    AnyModule,
    AnyImport,
    /// The reader could not follow the code.
    Lost(&'a [u8]),
}

#[derive(Clone, PartialEq, Eq, Debug)]
pub struct Obstacle {
    pub what: String,
    /// The index of the file in the caller's list, or [`NO_FILE`], and the place in it. A `line` of 0 is no place.
    pub file: usize,
    pub line: u32,
    pub column: u32,
    /// The module that stands in the way, for a caller that can look up where it is imported.
    pub module: Option<Box<[u8]>>,
}

/// An obstacle that is in no file of the program, such as an option of the build.
pub const NO_FILE: usize = usize::MAX;

/// Where the files of an executable are, as the bundler writes it into the program.
const ROOTS: [&[u8]; 2] = [b"/$bunfs/root/", b"B:/~BUN/root/"];

/// The files of a program, seen one after the other.
pub struct Proof<'a> {
    program_files: &'a [Option<&'a [u8]>],
    obstacles: Vec<Obstacle>,
}

fn text_of(name: &[u8]) -> std::borrow::Cow<'_, str> {
    String::from_utf8_lossy(name)
}

/// What calling `path`, or handing it on, makes of a text or a file. The bare name `constructor` is not the constructor of
/// a function: `this.constructor` of a sloppy function reads as that.
fn makes_code(mut path: &[u8]) -> Option<&'static str> {
    while let Some(function) = [&b".call"[..], b".apply", b".bind"]
        .iter()
        .find_map(|suffix| path.strip_suffix(*suffix))
    {
        path = function;
    }
    Some(match path {
        b"eval" => "eval",
        b"Function" => "Function",
        b"ShadowRealm" => "ShadowRealm",
        b"Worker" => "new Worker",
        _ if path.ends_with(b".constructor") => "the constructor of a function",
        _ => return None,
    })
}

/// A name that is looked up as a file, not as a package.
fn is_path(name: &[u8]) -> bool {
    name.starts_with(b".") || name.starts_with(b"/") || name.starts_with(ROOTS[1])
}

fn whole_object(path: &[u8]) -> Option<&'static str> {
    Some(match path {
        b"" => "the global object is used as a whole",
        b"Bun" => "Bun is used as a whole",
        b"process" => "process is used as a whole",
        _ => return None,
    })
}

/// A built-in module that can run text or load by a name that is only known at run time.
fn loading_module(name: &[u8]) -> Option<&'static str> {
    Some(match name {
        b"vm" => "node:vm",
        b"module" => "node:module",
        b"repl" => "node:repl",
        b"inspector" | b"inspector/promises" => "node:inspector",
        b"worker_threads" => "node:worker_threads",
        b"bun" => "the module \"bun\" as a whole",
        _ => return None,
    })
}

impl<'a> Proof<'a> {
    /// `program_files`: at the index that [`Proof::see`] takes for a file, its path below the root of the executable, or
    /// `None` for a file that is not run.
    pub fn new(program_files: &'a [Option<&'a [u8]>]) -> Proof<'a> {
        Proof {
            program_files,
            obstacles: Vec::new(),
        }
    }

    pub fn obstacles(&self) -> &[Obstacle] {
        &self.obstacles
    }

    pub fn into_obstacles(self) -> Vec<Obstacle> {
        self.obstacles
    }

    pub fn obstruct(&mut self, what: String) {
        self.note(what, NO_FILE, 0, 0, None);
    }

    fn note(
        &mut self,
        what: String,
        file: usize,
        line: u32,
        column: u32,
        module: Option<Box<[u8]>>,
    ) {
        let is_known = self.obstacles.iter().any(|obstacle| {
            obstacle.what == what && obstacle.file == file && obstacle.line == line
        });
        if !is_known {
            self.obstacles.push(Obstacle {
                what,
                file,
                line,
                column,
                module,
            });
        }
    }

    pub fn see(&mut self, file: usize, seen: Seen<'_>, line: u32, column: u32) {
        let what = match seen {
            Seen::Path(path) => match path {
                b"Bun.plugin"
                | b"Bun.ModuleGraph"
                | b"Bun.build"
                | b"process.dlopen"
                | b"process.binding"
                | b"process._linkedBinding" => text_of(path).into_owned(),
                _ => return,
            },
            Seen::Call(path) => match makes_code(path) {
                Some(what) => what.to_string(),
                None => return,
            },
            Seen::AllOf(b"Function.prototype") => "the constructor of a function".to_string(),
            Seen::AllOf(path) => match makes_code(path).or_else(|| whole_object(path)) {
                Some(what) => what.to_string(),
                None => return,
            },
            Seen::RunsText(how) => text_of(how).into_owned(),
            Seen::Module(name) => return self.see_module(file, name, line, column),
            Seen::AnyModule => "require() of a name that is only known at run time".to_string(),
            Seen::AnyImport => "import() of a name that is only known at run time".to_string(),
            Seen::Lost(why) => format!("code that the build cannot follow ({})", text_of(why)),
        };
        self.note(what, file, line, column, None);
    }

    fn see_module(&mut self, file: usize, name: &[u8], line: u32, column: u32) {
        let plain = name.strip_prefix(b"node:").unwrap_or(name);
        if let Some(what) = loading_module(plain) {
            let module = Some(Box::from(name));
            return self.note(what.to_string(), file, line, column, module);
        }
        if is_known_module(plain)
            || self.is_program_file(file, name)
            || (is_path(name) && is_data_file(name))
        {
            return;
        }
        let what = format!(
            "the module \"{}\", which is not in the program",
            text_of(name)
        );
        self.note(what, file, line, column, Some(Box::from(name)));
    }

    /// Whether `name`, as `file` writes it, is the whole path of a file of the program: below the root of the executable,
    /// or beside `file`.
    fn is_program_file(&self, file: usize, name: &[u8]) -> bool {
        let root = ROOTS[0];
        let path = match ROOTS.iter().find_map(|root| name.strip_prefix(*root)) {
            Some(below) => Path::resolve(&[root, below]),
            None if name.starts_with(b"./") || name.starts_with(b"../") => {
                let Some(&Some(containing)) = self.program_files.get(file) else {
                    return false;
                };
                let folder = bun_paths::dirname(containing).unwrap_or(b"");
                Path::resolve(&[root, folder, name])
            }
            None => return false,
        };
        let path: &[u8] = &path;
        path.strip_prefix(root)
            .is_some_and(|below| self.program_files.contains(&Some(below)))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const FILES: &[Option<&[u8]>] = &[
        Some(b"main.js"),
        None,
        Some(b"chunk-1.js"),
        Some(b"sub/worker.js"),
        Some(b"sub/deep/lazy.js"),
    ];

    fn obstacles(seen: &[Seen<'_>]) -> Vec<String> {
        obstacles_in(0, seen)
    }

    fn obstacles_in(file: usize, seen: &[Seen<'_>]) -> Vec<String> {
        let mut proof = Proof::new(FILES);
        for &seen in seen {
            proof.see(file, seen, 1, 1);
        }
        proof
            .into_obstacles()
            .into_iter()
            .map(|obstacle| obstacle.what)
            .collect()
    }

    #[test]
    fn a_program_that_only_names_things_is_proven() {
        assert_eq!(
            obstacles(&[
                Seen::Path(b"Bun.serve"),
                Seen::Call(b"console.log"),
                Seen::Path(b"Function"),
                Seen::Path(b"eval"),
                Seen::Call(b"Function.prototype.call.bind"),
                Seen::Call(b"Function.return this"),
                Seen::AllOf(b"Bun.env"),
                Seen::Module(b"node:fs"),
                Seen::Module(b"bun:sqlite"),
                Seen::Module(b"./chunk-1.js"),
                Seen::Module(b"/$bunfs/root/chunk-1.js"),
                Seen::Module(b"/$bunfs/root/text-1a2b.txt"),
                Seen::Module(b"./base.sqlite"),
            ]),
            Vec::<String>::new()
        );
    }

    #[test]
    fn text_and_unknown_names_stand_in_the_way() {
        for seen in [
            Seen::Call(b"eval"),
            Seen::Call(b"Function"),
            Seen::AllOf(b"Function"),
            Seen::AllOf(b"Function.prototype"),
            Seen::Call(b"Function.prototype.constructor"),
            Seen::Call(b"Worker"),
            Seen::Call(b"ShadowRealm"),
            Seen::RunsText(b"eval"),
            Seen::AllOf(b""),
            Seen::AllOf(b"Bun"),
            Seen::AllOf(b"process"),
            Seen::Path(b"Bun.plugin"),
            Seen::Path(b"Bun.ModuleGraph"),
            Seen::Path(b"Bun.build"),
            Seen::Path(b"process.dlopen"),
            Seen::Module(b"node:vm"),
            Seen::Module(b"worker_threads"),
            Seen::Module(b"bun"),
            Seen::Module(b"left-pad"),
            Seen::Module(b"./other.js"),
            Seen::Module(b"chunk-1.js"),
            Seen::AnyModule,
            Seen::AnyImport,
            Seen::Lost(b"an instruction"),
        ] {
            assert_eq!(obstacles(&[seen]).len(), 1, "{seen:?}");
        }
    }

    #[test]
    fn the_constructor_of_a_name_makes_code() {
        for path in [
            &b"console.log.constructor"[..],
            b"Object.constructor",
            b"Function.prototype.constructor",
            b"Function.prototype.constructor.call",
            b"eval.bind.call",
            b"constructor.constructor",
        ] {
            assert_eq!(obstacles(&[Seen::Call(path)]).len(), 1, "{}", text_of(path));
            assert_eq!(
                obstacles(&[Seen::AllOf(path)]).len(),
                1,
                "{}",
                text_of(path)
            );
        }
        assert_eq!(
            obstacles(&[
                Seen::Call(b"constructor"),
                Seen::Call(b"constructor.call"),
                Seen::AllOf(b"constructor"),
                Seen::Path(b"Foo.constructor"),
                Seen::Path(b"Foo.constructor.name"),
                Seen::Call(b"Foo.call"),
            ]),
            Vec::<String>::new()
        );
    }

    #[test]
    fn a_file_of_the_program_is_named_by_its_whole_path() {
        for (file, name) in [
            (0, &b"./sub/worker.js"[..]),
            (3, b"../chunk-1.js"),
            (3, b"./deep/lazy.js"),
            (4, b"../../main.js"),
            (4, b"/$bunfs/root/sub/worker.js"),
            (4, b"B:/~BUN/root/sub/worker.js"),
        ] {
            assert_eq!(
                obstacles_in(file, &[Seen::Module(name)]),
                Vec::<String>::new(),
                "{}",
                text_of(name)
            );
        }
        for (file, name) in [
            (0, &b"./plugins/worker.js"[..]),
            (0, b"./worker.js"),
            (3, b"./chunk-1.js"),
            (3, b"./plugins/worker.js"),
            (0, b"../main.js"),
            (4, b"../../../main.js"),
            (0, b"/elsewhere/main.js"),
            (0, b"/$bunfs/root/sub/chunk-1.js"),
            (1, b"./main.js"),
        ] {
            assert_eq!(
                obstacles_in(file, &[Seen::Module(name)]).len(),
                1,
                "{}",
                text_of(name)
            );
        }
    }

    #[test]
    fn a_package_that_is_named_like_a_data_file_is_code() {
        for name in [
            &b"config.json"[..],
            b"words.txt",
            b"@scope/base.sqlite",
            b"pkg/~config.json",
        ] {
            assert_eq!(
                obstacles(&[Seen::Module(name)]).len(),
                1,
                "{}",
                text_of(name)
            );
        }
        assert_eq!(
            obstacles(&[
                Seen::Module(b"./config.json"),
                Seen::Module(b"B:/~BUN/root/config.json"),
            ]),
            Vec::<String>::new()
        );
    }

    #[test]
    fn the_same_obstacle_at_the_same_line_is_named_once() {
        assert_eq!(
            obstacles(&[Seen::Call(b"eval"), Seen::AllOf(b"eval")]).len(),
            1
        );
    }
}
