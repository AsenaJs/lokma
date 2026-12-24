//! Which files the text of a module hands to `fork()`. An executable that was built with `--aot` runs only what the build
//! has put into it, and Lokma has no compiler that follows the calls, so this reads the text: the path that is written at a
//! call of the `fork` of `child_process`, or as `exec` for `setupPrimary` of `cluster`, together with the `cwd` of the same
//! call. A name is followed to its initializer in the module, and a parameter of a function once to what each call of that
//! function gives it. What cannot be followed names nothing.

mod declare;
mod tokens;
mod values;

use std::cell::RefCell;
use std::collections::{BTreeMap, BTreeSet};
use std::rc::Rc;

use declare::{Declarations, Library};
use tokens::{Kind, Token, tokens};
use values::{Follow, PATHS, Paths};

/// A path that a call names, and the folder that the same call starts it in. Both as written: relative to nothing yet. A
/// path that does not depend on the folder a process starts in has no `folder`.
#[derive(Clone, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub struct Named {
    pub path: Vec<u8>,
    pub folder: Option<Vec<u8>>,
}

/// The extensions of a file of code, in the order in which the resolver tries them.
pub const EXTENSIONS: [&[u8]; 8] = [
    b".tsx", b".ts", b".jsx", b".cts", b".cjs", b".js", b".mjs", b".mts",
];

impl Named {
    /// Where the file is looked for, in order: a folder of the call if it has one, and a name below it. Both are relative
    /// to the folder of the module. The path as written comes before the path with an extension, the folder of the call
    /// before the folder of the module.
    pub fn places(&self) -> Vec<(Option<&[u8]>, Vec<u8>)> {
        let is_code = EXTENSIONS
            .iter()
            .any(|extension| self.path.ends_with(extension));
        let written = is_code.then(|| self.path.clone());
        let extended = EXTENSIONS
            .iter()
            .map(|extension| [self.path.as_slice(), extension].concat());
        let spellings: Vec<Vec<u8>> = written.into_iter().chain(extended).collect();
        let below = self.folder.as_deref().into_iter().flat_map(|folder| {
            let spellings = spellings.iter().cloned();
            spellings.map(move |name| (Some(folder), name))
        });
        let beside = spellings.iter().cloned().map(|name| (None, name));
        below.chain(beside).collect()
    }
}

type Range = (usize, usize);

struct Module<'a> {
    tokens: Vec<Token<'a>>,
    partners: Vec<usize>,
    declarations: Declarations<'a>,
    /// The names that somewhere stand for a `fork` or a `setupPrimary`.
    starters: BTreeSet<&'a [u8]>,
    /// For each name the places where it stands before a `(` and is no property.
    places: BTreeMap<&'a [u8], Vec<usize>>,
    /// For each name whose calls were asked for.
    callers: RefCell<BTreeMap<&'a [u8], Rc<Calls>>>,
}

/// For each function of one name, by where that name is declared, the arguments of its calls.
type Calls = BTreeMap<usize, Vec<Vec<Range>>>;

#[derive(Default)]
struct Found {
    named: Vec<Named>,
    seen: BTreeSet<Named>,
}

impl Found {
    /// The paths and the folders that one call, or one way to it, stands for.
    fn add(&mut self, (paths, folders): (Paths, Option<Paths>)) {
        let folders: Vec<Option<Vec<u8>>> = match folders {
            Some(folders) if !folders.is_empty() => {
                folders.into_iter().map(|it| Some(it.text)).collect()
            }
            _ => vec![None],
        };
        for path in paths {
            let folders = match path.is_anchored {
                true => &[None][..],
                false => &folders[..],
            };
            for folder in folders {
                let named = Named {
                    path: path.text.clone(),
                    folder: folder.clone(),
                };
                if self.seen.insert(named.clone()) {
                    self.named.push(named);
                }
            }
        }
    }
}

/// The paths that the calls in `source` name.
pub fn forked(source: &[u8]) -> Vec<Named> {
    let module = Module::read(source);
    let mut found = Found::default();
    for at in 0..module.tokens.len() {
        match module.starts_at(at) {
            Some(Library::ChildProcess) => module.fork_at(at, &mut found),
            Some(Library::Cluster) => module.setup_at(at, &mut found),
            None => {}
        }
    }
    found.named
}

impl<'a> Module<'a> {
    fn read(source: &'a [u8]) -> Module<'a> {
        let tokens = tokens(source);
        let mut partners = vec![usize::MAX; tokens.len()];
        let mut open = Vec::new();
        for (at, token) in tokens.iter().enumerate() {
            if token.kind != Kind::Punctuator {
                continue;
            }
            match token.text {
                b"(" | b"[" | b"{" => open.push(at),
                b")" | b"]" | b"}" => {
                    if let Some(start) = open.pop() {
                        partners[start] = at;
                        partners[at] = start;
                    }
                }
                _ => {}
            }
        }
        let mut module = Module {
            tokens,
            partners,
            declarations: BTreeMap::new(),
            starters: BTreeSet::new(),
            places: BTreeMap::new(),
            callers: RefCell::new(BTreeMap::new()),
        };
        module.declare();
        for at in 0..module.tokens.len() {
            if let Some(name) = module.word(at)
                && module.opens_call(at + 1)
                && !(at > 0 && module.is_member_dot(at - 1))
            {
                module.places.entry(name).or_default().push(at);
            }
        }
        module
    }

    fn word(&self, at: usize) -> Option<&'a [u8]> {
        let token = self.tokens.get(at)?;
        (token.kind == Kind::Word).then_some(token.text)
    }

    /// The text of the string at `at`.
    fn text(&self, at: usize) -> Option<&'a [u8]> {
        let token = self.tokens.get(at)?;
        (token.kind == Kind::Text).then_some(token.text)
    }

    fn is(&self, at: usize, punctuator: &[u8]) -> bool {
        self.tokens
            .get(at)
            .is_some_and(|token| token.kind == Kind::Punctuator && token.text == punctuator)
    }

    fn is_member_dot(&self, at: usize) -> bool {
        self.is(at, b".") || self.is(at, b"?.")
    }

    fn opens_call(&self, at: usize) -> bool {
        self.is(at, b"(") || (self.is(at, b"?.") && self.is(at + 1, b"("))
    }

    fn opens(&self, at: usize) -> bool {
        self.is(at, b"(") || self.is(at, b"[") || self.is(at, b"{")
    }

    fn closes(&self, at: usize) -> bool {
        self.is(at, b")") || self.is(at, b"]") || self.is(at, b"}")
    }

    /// The token after the bracket that closes the one at `at`, or the end.
    fn after(&self, at: usize) -> usize {
        match self.partners[at] {
            usize::MAX => self.tokens.len(),
            end => end + 1,
        }
    }

    /// The token after `at`, or after all that the bracket at `at` holds.
    fn step(&self, at: usize) -> usize {
        match self.opens(at) {
            true => self.after(at),
            false => at + 1,
        }
    }

    /// Where the expression that begins at `start` ends: at a `,` or `;`, a bracket that was not opened in it, or a new
    /// line that no operator joins to the one before.
    fn end_of_expression(&self, start: usize) -> usize {
        let mut at = start;
        while at < self.tokens.len() {
            if self.is(at, b",") || self.is(at, b";") || self.closes(at) {
                break;
            }
            if at > start && self.tokens[at].begins_line && self.ends_line(at - 1, at) {
                break;
            }
            at = self.step(at);
        }
        at
    }

    fn ends_line(&self, last: usize, next: usize) -> bool {
        let joins = |at: usize| {
            self.tokens[at].kind == Kind::Punctuator && !self.closes(at) && !self.opens(at)
        };
        !joins(last) && !joins(next)
    }

    /// The parts of what stands between `open` and its partner, at the commas.
    fn parts(&self, open: usize) -> Vec<Range> {
        let end = self.partners[open];
        if end == usize::MAX {
            return Vec::new();
        }
        let mut parts = Vec::new();
        let mut start = open + 1;
        let mut at = start;
        while at < end {
            if self.is(at, b",") {
                parts.push((start, at));
                start = at + 1;
            }
            at = self.step(at);
        }
        if start < end {
            parts.push((start, end));
        }
        parts
    }

    /// The arguments, if the name at `at` is called there.
    fn call_at(&self, at: usize) -> Option<Vec<Range>> {
        let mut open = at + 1;
        if self.is(open, b"?.") {
            open += 1;
        }
        if !self.is(open, b"(") || (at > 0 && self.word(at - 1) == Some(b"function")) {
            return None;
        }
        let close = self.partners[open];
        if close == usize::MAX || self.is(close + 1, b"{") {
            return None;
        }
        Some(self.parts(open))
    }

    /// Of which library the call at `at` starts a file: its `fork`, or its `setupPrimary`.
    fn starts_at(&self, at: usize) -> Option<Library> {
        let name = self.word(at)?;
        if !self.opens_call(at + 1) {
            return None;
        }
        if at > 0 && self.is_member_dot(at - 1) {
            let starts_of_one = [Library::ChildProcess, Library::Cluster]
                .iter()
                .any(|library| library.starts(name));
            let library = self.library_before(at - 1).filter(|_| starts_of_one)?;
            return library.starts(name).then_some(library);
        }
        match self.starters.contains(name) {
            true => self.starter(name, at),
            false => None,
        }
    }

    /// The library that stands before the `.` at `dot`.
    fn library_before(&self, dot: usize) -> Option<Library> {
        let end = dot.checked_sub(1)?;
        if let Some(name) = self.word(end) {
            let is_property = end > 0 && self.is_member_dot(end - 1);
            return match is_property {
                true => None,
                false => self.library(name, end),
            };
        }
        if !self.is(end, b")") {
            return None;
        }
        let open = self.partners[end];
        let is_require = open != usize::MAX
            && open > 0
            && self.word(open - 1) == Some(b"require")
            && open + 2 == end;
        match is_require {
            true => Library::named(self.text(open + 1)?),
            false => None,
        }
    }

    /// The paths of the call at hand, and its folders. Where they hang on parameters of a function, each call of that
    /// function is read by itself, with all of its arguments together.
    fn gather(
        &self,
        found: &mut Found,
        read: impl Fn(&mut Follow<'a, '_>) -> (Paths, Option<Paths>),
    ) {
        let mut all = Follow::all_calls();
        let of_all = read(&mut all);
        let Some(function) = all.met else {
            found.add(of_all);
            return;
        };
        let calls = self.calls_named(function.0);
        for arguments in calls.get(&function.1).into_iter().flatten() {
            found.add(read(&mut Follow::one_call(function.1, arguments)));
        }
    }

    /// The calls of every function that is bound to `name`, each under the declaration that it names at its place.
    fn calls_named(&self, name: &'a [u8]) -> Rc<Calls> {
        if let Some(calls) = self.callers.borrow().get(name) {
            return calls.clone();
        }
        let mut calls = Calls::new();
        for &at in self.places.get(name).into_iter().flatten() {
            let Some(declared) = self.declared_at(name, at) else {
                continue;
            };
            let of_one = calls.entry(declared).or_default();
            if of_one.len() < PATHS
                && let Some(arguments) = self.call_at(at)
            {
                of_one.push(arguments);
            }
        }
        let calls = Rc::new(calls);
        self.callers.borrow_mut().insert(name, calls.clone());
        calls
    }

    fn fork_at(&self, at: usize, found: &mut Found) {
        let Some(arguments) = self.call_at(at) else {
            return;
        };
        let Some(&first) = arguments.first() else {
            return;
        };
        self.gather(found, |follow| {
            let folders = arguments.iter().skip(1).find_map(|&options| {
                let object = self.object(options)?;
                self.property(object, b"cwd", at, follow)
            });
            (self.path(first, follow), folders)
        });
    }

    fn setup_at(&self, at: usize, found: &mut Found) {
        let Some(arguments) = self.call_at(at) else {
            return;
        };
        let first = arguments.first();
        let Some(object) = first.and_then(|&argument| self.object(argument)) else {
            return;
        };
        self.gather(found, |follow| {
            let paths = self.property(object, b"exec", at, follow);
            let folders = self.property(object, b"cwd", at, follow);
            (paths.unwrap_or_default(), folders)
        });
    }
}

#[cfg(test)]
mod tests;
