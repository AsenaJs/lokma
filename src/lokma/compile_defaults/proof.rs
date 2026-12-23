//! Whether code can arrive at run time that the build has not seen: text that is run as code, a module or a file whose
//! name is only known then, or native code. The reader of the bytecode (`src/quickjs/glue/uses.c`) says what each file
//! of the program does. **In doubt, it can.**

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

/// The files of a program, seen one after the other.
pub struct Proof<'a> {
    program_files: &'a [&'a [u8]],
    obstacles: Vec<Obstacle>,
}

fn text_of(name: &[u8]) -> std::borrow::Cow<'_, str> {
    String::from_utf8_lossy(name)
}

/// What calling `path`, or handing it on, makes of a text or a file.
fn makes_code(path: &[u8]) -> Option<&'static str> {
    Some(match path {
        b"eval" | b"eval.call" | b"eval.apply" | b"eval.bind" => "eval",
        b"Function" | b"Function.call" | b"Function.apply" | b"Function.bind" => "Function",
        b"ShadowRealm" => "ShadowRealm",
        b"Worker" => "new Worker",
        _ if path.starts_with(b"Function.") && path.ends_with(b".constructor") => "Function",
        _ if path.ends_with(b".constructor.constructor") => "the constructor of a function",
        _ => return None,
    })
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
    /// `program_files`: the names of the files that are in the executable, without their folders.
    pub fn new(program_files: &'a [&'a [u8]]) -> Proof<'a> {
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

    fn note(&mut self, what: String, file: usize, line: u32, column: u32, module: Option<Box<[u8]>>) {
        let is_known = self
            .obstacles
            .iter()
            .any(|obstacle| obstacle.what == what && obstacle.file == file && obstacle.line == line);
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
                b"Bun.plugin" => "Bun.plugin".to_string(),
                b"process.dlopen" | b"process.binding" | b"process._linkedBinding" => {
                    text_of(path).into_owned()
                }
                _ => return,
            },
            Seen::Call(path) => match makes_code(path) {
                Some(what) => what.to_string(),
                None => return,
            },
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
        if is_known_module(plain) || self.is_program_file(name) || is_data_file(name) {
            return;
        }
        let what = format!("the module \"{}\", which is not in the program", text_of(name));
        self.note(what, file, line, column, Some(Box::from(name)));
    }

    fn is_program_file(&self, name: &[u8]) -> bool {
        let is_path = name.starts_with(b".") || name.starts_with(b"/") || name.contains(&b'~');
        let base = name.rsplit(|&byte| byte == b'/' || byte == b'\\').next().unwrap_or(name);
        is_path && self.program_files.contains(&base)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn obstacles(seen: &[Seen<'_>]) -> Vec<String> {
        let files: &[&[u8]] = &[b"chunk-1.js"];
        let mut proof = Proof::new(files);
        for &seen in seen {
            proof.see(0, seen, 1, 1);
        }
        proof.into_obstacles().into_iter().map(|obstacle| obstacle.what).collect()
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
            Seen::Call(b"Function.prototype.constructor"),
            Seen::Call(b"Worker"),
            Seen::Call(b"ShadowRealm"),
            Seen::RunsText(b"eval"),
            Seen::AllOf(b""),
            Seen::AllOf(b"Bun"),
            Seen::AllOf(b"process"),
            Seen::Path(b"Bun.plugin"),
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
    fn the_same_obstacle_at_the_same_line_is_named_once() {
        assert_eq!(obstacles(&[Seen::Call(b"eval"), Seen::AllOf(b"eval")]).len(), 1);
    }
}
