//! Which files the tree of one module hands to `fork()`: a call whose target is the `fork` of `child_process`, or
//! `setupPrimary` of `cluster`, found by the symbol and the import record, however the program got hold of it. The path is
//! read as far as the tree shows it: strings, `join` and `resolve` of `path`, URLs beside the module, `require.resolve` and
//! `import.meta.resolve` of a relative path, `fileURLToPath`, a variable that is assigned once, and a parameter through the
//! calls of its function. A path that cannot be read is reported, not guessed.

use std::collections::{BTreeMap, BTreeSet};

use bun_ast::ast_result::NamedImports;
use bun_ast::{
    B, Binding, E, Expr, G, ImportRecord, OpCode, Part, Ref, StoreRef, Symbol, expr, symbol,
};

use super::walk::{self, Visit};

/// The extensions of a file of code, in the order in which the resolver tries them.
pub(super) const EXTENSIONS: [&[u8]; 8] = [
    b".tsx", b".ts", b".jsx", b".cts", b".cjs", b".js", b".mjs", b".mts",
];

/// How many paths one expression may stand for.
const PATHS: usize = 256;

/// How many names are followed from one use.
const DEPTH: u8 = 16;

/// The parsed tree of one module, and the path of its file.
pub(super) struct Tree<'a> {
    pub(super) path: &'a [u8],
    pub(super) parts: &'a [Part],
    pub(super) symbols: &'a [Symbol<'a>],
    pub(super) imports: &'a NamedImports,
    pub(super) records: &'a [ImportRecord<'a>],
}

/// A path that a call names, and the folder that the same call starts it in. A path that does not depend on the folder a
/// process starts in has no `folder`.
#[derive(Clone, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub(super) struct Named {
    pub(super) path: Vec<u8>,
    pub(super) folder: Option<Vec<u8>>,
}

impl Named {
    /// Where the file is looked for, in order, as a folder of the call and a name below it, both relative to the folder of
    /// the module. A call with a folder looks only there. The path as written comes before the path with an extension.
    pub(super) fn places(&self) -> Vec<(Option<&[u8]>, Vec<u8>)> {
        let is_code = EXTENSIONS
            .iter()
            .any(|extension| self.path.ends_with(extension));
        let written = is_code.then(|| self.path.clone());
        let extended = EXTENSIONS
            .iter()
            .map(|extension| [self.path.as_slice(), extension].concat());
        let spellings = written.into_iter().chain(extended);
        spellings
            .map(|name| (self.folder.as_deref(), name))
            .collect()
    }
}

/// What the calls of one module name.
#[derive(Default)]
pub(super) struct Found {
    pub(super) named: Vec<Named>,
    /// Where each call stands, in bytes of the source, whose path cannot be read.
    pub(super) unread: Vec<i32>,
}

/// A built-in module that the reader knows.
#[derive(Clone, Copy, PartialEq, Eq)]
enum Library {
    ChildProcess,
    Cluster,
    Path,
    Url,
    Module,
    Process,
}

impl Library {
    fn named(specifier: &[u8]) -> Option<Library> {
        match specifier.strip_prefix(b"node:").unwrap_or(specifier) {
            b"child_process" => Some(Library::ChildProcess),
            b"cluster" => Some(Library::Cluster),
            b"path" | b"path/posix" => Some(Library::Path),
            b"url" => Some(Library::Url),
            b"module" => Some(Library::Module),
            b"process" => Some(Library::Process),
            _ => None,
        }
    }
}

/// The properties of a module or an object that the reader asks for.
const NAMES: [&[u8]; 16] = [
    b"_load",
    b"require",
    b"getBuiltinModule",
    b"mainModule",
    b"fork",
    b"setupPrimary",
    b"setupMaster",
    b"join",
    b"resolve",
    b"posix",
    b"default",
    b"fileURLToPath",
    b"pathToFileURL",
    b"URL",
    b"createRequire",
    b"argv",
];

/// What an expression is, as far as calls need it.
enum Thing {
    Library(Library),
    Member(Library, &'static [u8]),
    /// A function that loads modules: the `require` of the runtime, `process.getBuiltinModule`, `require` and `_load` of
    /// `node:module`, what `createRequire` gives, and `import.meta.require`.
    Loader,
    Other,
}

/// What an object holds under a name.
enum Property {
    Absent,
    Value(Expr),
    Unknown,
}

/// What a name is bound to where it is declared.
#[derive(Clone, Copy)]
enum Source {
    Value(Expr),
    /// A key of `const { key: name } = value`.
    Property(Expr, Expr),
    Parameter {
        function: u32,
        index: usize,
    },
    Unknown,
}

enum Call {
    Plain(StoreRef<E::Call>),
    New(StoreRef<E::New>),
}

impl Call {
    fn target(&self) -> Expr {
        match self {
            Call::Plain(call) => call.target,
            Call::New(call) => call.target,
        }
    }

    fn arguments(&self) -> &[Expr] {
        match self {
            Call::Plain(call) => call.args.as_slice(),
            Call::New(call) => call.args.as_slice(),
        }
    }
}

#[derive(Clone, PartialEq, Eq)]
struct Path {
    text: Vec<u8>,
    /// It hangs on the module, or begins at the root: the folder that a process starts in does not move it.
    is_anchored: bool,
}

/// What an expression may stand for.
#[derive(Default)]
struct Paths {
    list: Vec<Path>,
    /// Something that it may stand for cannot be read.
    is_unknown: bool,
    /// It may stand for the program that runs.
    is_program: bool,
}

impl Paths {
    fn of(text: Vec<u8>, is_anchored: bool) -> Paths {
        let list = vec![Path { text, is_anchored }];
        Paths {
            list,
            ..Paths::default()
        }
    }

    fn unknown() -> Paths {
        Paths {
            is_unknown: true,
            ..Paths::default()
        }
    }

    /// Whether nothing that stands left of this in `resolve` counts.
    fn is_all_anchored(&self) -> bool {
        !self.is_unknown && !self.list.is_empty() && self.list.iter().all(|path| path.is_anchored)
    }

    /// A join of nothing but empty parts is the folder that one is in.
    fn named(mut self) -> Paths {
        for path in &mut self.list {
            if path.text.is_empty() {
                path.text = b".".to_vec();
            }
        }
        self
    }

    fn add(&mut self, more: Paths) {
        self.is_unknown |= more.is_unknown;
        self.is_program |= more.is_program;
        for path in more.list {
            if self.list.len() < PATHS && !self.list.contains(&path) {
                self.list.push(path);
            }
        }
    }

    fn anchored(mut self) -> Paths {
        for path in &mut self.list {
            path.is_anchored = true;
        }
        self
    }

    /// `head/part`. After `resolve` a part that is anchored begins anew.
    fn join(&self, part: &Paths, restarts: bool) -> Paths {
        let mut joined = Paths {
            is_unknown: self.is_unknown || part.is_unknown,
            is_program: self.is_program || part.is_program,
            ..Paths::default()
        };
        for head in &self.list {
            for part in &part.list {
                let next = if restarts && part.is_anchored || head.text.is_empty() {
                    part.clone()
                } else if part.text.is_empty() {
                    head.clone()
                } else {
                    let below = part.text.strip_prefix(b"/").unwrap_or(&part.text);
                    Path {
                        text: [head.text.as_slice(), b"/", below].concat(),
                        is_anchored: head.is_anchored || part.is_anchored,
                    }
                };
                joined.add(Paths {
                    list: vec![next],
                    ..Paths::default()
                });
            }
        }
        joined
    }
}

/// How the parameters that an expression hangs on are followed.
struct Follow<'c> {
    /// The one call of that function whose arguments its parameters stand for.
    call: Option<(u32, &'c [Expr])>,
    /// Whether a parameter of another function is followed, to what all of its calls give it.
    follows_calls: bool,
    /// The first function whose parameter was followed to all of its calls.
    met: Option<u32>,
}

impl<'c> Follow<'c> {
    fn all_calls() -> Self {
        Follow {
            call: None,
            follows_calls: true,
            met: None,
        }
    }

    fn one_call(function: u32, arguments: &'c [Expr]) -> Self {
        Follow {
            call: Some((function, arguments)),
            follows_calls: true,
            met: None,
        }
    }

    /// For what stands at a call: its parameters are not followed any further.
    fn at_a_call() -> Self {
        Follow {
            call: None,
            follows_calls: false,
            met: None,
        }
    }
}

#[derive(Default)]
struct Index {
    sources: BTreeMap<u32, Source>,
    /// Names that an assignment of the tree writes, with the value if a single plain one does.
    assigned: BTreeMap<u32, Option<Expr>>,
    calls: Vec<(Call, i32)>,
}

struct Indexing<'t, 'a> {
    tree: &'t Tree<'a>,
    index: Index,
}

impl Indexing<'_, '_> {
    fn bind(&mut self, name: Ref, source: Source) {
        let key = self.tree.key(name);
        let next = match self.index.sources.get(&key) {
            None | Some(Source::Unknown) => source,
            Some(_) if matches!(source, Source::Unknown) => return,
            Some(_) => Source::Unknown,
        };
        self.index.sources.insert(key, next);
    }

    /// Notes what `target = …` assigns. The parser can leave such an assignment behind where the text declares a `var`,
    /// and the symbol does not say so then.
    fn assign_into(&mut self, target: Expr, value: Option<Expr>) {
        match target.data {
            expr::Data::EIdentifier(name) => self.write(name.ref_, value),
            expr::Data::EArray(array) => {
                for &item in array.items.as_slice() {
                    self.assign_into(item, None);
                }
            }
            expr::Data::EObject(object) => {
                for property in object.properties.as_slice() {
                    if let Some(into) = property.value {
                        self.assign_into(into, None);
                    }
                }
            }
            expr::Data::ESpread(spread) => self.assign_into(spread.value, None),
            _ => {}
        }
    }

    fn write(&mut self, name: Ref, value: Option<Expr>) {
        let key = self.tree.key(name);
        let written = self.index.assigned.entry(key);
        written.and_modify(|it| *it = None).or_insert(value);
    }

    fn parameters(&mut self, function: Ref, arguments: &[G::Arg]) {
        let function = self.tree.key(function);
        for (index, argument) in arguments.iter().enumerate() {
            if let B::B::BIdentifier(name) = argument.binding.data {
                self.bind(name.r#ref, Source::Parameter { function, index });
            }
        }
    }
}

impl Visit for Indexing<'_, '_> {
    fn expression(&mut self, expression: Expr) {
        match expression.data {
            expr::Data::ECall(call) => self
                .index
                .calls
                .push((Call::Plain(call), expression.loc.start)),
            expr::Data::ENew(call) => self
                .index
                .calls
                .push((Call::New(call), expression.loc.start)),
            expr::Data::EBinary(binary) if binary.op as u8 >= OpCode::BinAssign as u8 => {
                let value = (binary.op == OpCode::BinAssign).then_some(binary.right);
                self.assign_into(binary.left, value);
            }
            expr::Data::EUnary(unary)
                if (OpCode::UnPreDec as u8..=OpCode::UnPostInc as u8)
                    .contains(&(unary.op as u8)) =>
            {
                self.assign_into(unary.value, None);
            }
            _ => {}
        }
    }

    fn declaration(&mut self, binding: Binding, value: Option<Expr>) {
        let Some(value) = value else { return };
        match binding.data {
            B::B::BIdentifier(name) => {
                self.bind(name.r#ref, Source::Value(value));
                match value.data {
                    expr::Data::EArrow(arrow) => {
                        self.parameters(name.r#ref, arrow.args.slice());
                    }
                    expr::Data::EFunction(function) => {
                        self.parameters(name.r#ref, function.func.args.slice());
                    }
                    _ => {}
                }
            }
            B::B::BObject(object) => {
                for property in object.properties.slice() {
                    if let B::B::BIdentifier(name) = property.value.data {
                        self.bind(name.r#ref, Source::Property(value, property.key));
                    }
                }
            }
            B::B::BArray(_) | B::B::BMissing(_) => {}
        }
    }

    fn function(&mut self, name: Ref, arguments: &[G::Arg]) {
        self.bind(name, Source::Unknown);
        self.parameters(name, arguments);
    }

    fn assigned(&mut self, name: Ref) {
        self.write(name, None);
    }
}

fn string(expression: Expr) -> Option<Vec<u8>> {
    match expression.data {
        expr::Data::EString(string) => Some(string.wtf8().into_owned()),
        expr::Data::ETemplate(template) if template.parts.slice().is_empty() => {
            match &template.head {
                E::TemplateContents::Cooked(string) => Some(string.wtf8().into_owned()),
                E::TemplateContents::Raw(_) => None,
            }
        }
        expr::Data::EInlinedEnum(inlined) => string(inlined.value),
        _ => None,
    }
}

/// The argument that the parameter at `index` gets. After a `...` no place is known.
fn argument_at(arguments: &[Expr], index: usize) -> Option<Expr> {
    let is_spread = |it: &Expr| matches!(it.data, expr::Data::ESpread(_));
    let up_to = arguments.get(..=index)?;
    (!up_to.iter().any(is_spread)).then(|| up_to[index])
}

fn property_of_import_meta_is_require(dot: StoreRef<E::Dot>) -> bool {
    matches!(dot.target.data, expr::Data::EImportMeta(_)) && dot.name.slice() == b"require"
}

/// `import.meta.name`.
fn property_of_import_meta(expression: Expr) -> Option<&'static [u8]> {
    let expr::Data::EDot(dot) = expression.data else {
        return None;
    };
    if !matches!(dot.target.data, expr::Data::EImportMeta(_)) {
        return None;
    }
    let known: [&[u8]; 6] = [b"dirname", b"dir", b"path", b"filename", b"url", b"resolve"];
    known.into_iter().find(|name| **name == *dot.name.slice())
}

/// Whether the text given to a `resolve` of a module names a file. A bare name is a package.
fn is_file_specifier(text: &[u8]) -> bool {
    let starts: [&[u8]; 4] = [b"./", b"../", b"/", b"file:"];
    starts.iter().any(|start| text.starts_with(start)) || text == b"." || text == b".."
}

/// The paths that are left after `read` has turned each one into another, which can fail.
fn each(mut paths: Paths, read: impl Fn(&[u8]) -> Option<Vec<u8>>) -> Paths {
    let count = paths.list.len();
    paths.list = paths
        .list
        .into_iter()
        .filter_map(|path| {
            let text = read(&path.text)?;
            Some(Path {
                text,
                is_anchored: true,
            })
        })
        .collect();
    paths.is_unknown |= paths.list.len() < count;
    paths
}

impl<'a> Tree<'a> {
    fn key(&self, name: Ref) -> u32 {
        symbol::follow_symbols(self.symbols, name).inner_index()
    }

    fn symbol(&self, key: u32) -> Option<&Symbol<'a>> {
        self.symbols.get(key as usize)
    }

    fn library(&self, record: u32) -> Thing {
        let record = self.records.get(record as usize);
        let library = record.and_then(|record| Library::named(record.path.text));
        library.map_or(Thing::Other, Thing::Library)
    }
}

struct Reading<'t, 'a> {
    tree: &'t Tree<'a>,
    index: Index,
    /// For each name of an import its export and the record. Without an export the name is the whole module.
    imports: BTreeMap<u32, (Option<&'t [u8]>, u32)>,
    /// For each function that is called by its name the calls of it.
    callers: BTreeMap<u32, Vec<usize>>,
}

/// The property `name` of `thing`.
fn member(thing: Thing, name: &[u8]) -> Thing {
    let Some(name) = NAMES.into_iter().find(|known| *known == name) else {
        return Thing::Other;
    };
    match thing {
        Thing::Library(Library::Process) if name == b"getBuiltinModule" => Thing::Loader,
        Thing::Library(Library::Process) if name == b"mainModule" => {
            Thing::Library(Library::Module)
        }
        Thing::Library(Library::Module) if matches!(name, b"require" | b"_load") => Thing::Loader,
        Thing::Library(library) if name == b"default" => Thing::Library(library),
        Thing::Library(Library::Path) if name == b"posix" => Thing::Library(Library::Path),
        Thing::Library(library) => Thing::Member(library, name),
        _ => Thing::Other,
    }
}

impl<'t, 'a> Reading<'t, 'a> {
    /// The key of the name that the expression is.
    fn name_of(&self, expression: Expr) -> Option<u32> {
        match expression.data {
            expr::Data::EIdentifier(name) => Some(self.tree.key(name.ref_)),
            expr::Data::EImportIdentifier(name) => Some(self.tree.key(name.ref_)),
            _ => None,
        }
    }

    /// What the name stands for everywhere: nothing may assign to it again.
    fn value_of(&self, key: u32) -> Option<Source> {
        if self.tree.symbol(key)?.has_been_assigned_to() {
            return None;
        }
        let written = self.index.assigned.get(&key).copied();
        match (self.index.sources.get(&key), written) {
            (Some(&source), None) => Some(source),
            (None, Some(Some(value))) => Some(Source::Value(value)),
            _ => None,
        }
    }

    fn thing(&self, expression: Expr, depth: u8) -> Thing {
        let Some(depth) = depth.checked_sub(1) else {
            return Thing::Other;
        };
        if let Some(key) = self.name_of(expression) {
            return self.thing_of_name(key, depth);
        }
        match expression.data {
            expr::Data::ERequireString(require) => self.tree.library(require.import_record_index),
            expr::Data::EDot(dot) if property_of_import_meta_is_require(dot) => Thing::Loader,
            expr::Data::EDot(dot) => member(self.thing(dot.target, depth), dot.name.slice()),
            expr::Data::EIndex(index) => match string(index.index) {
                Some(name) => member(self.thing(index.target, depth), &name),
                None => Thing::Other,
            },
            expr::Data::EAwait(awaited) => match awaited.value.data {
                expr::Data::EImport(import) => self.tree.library(import.import_record_index),
                _ => self.thing(awaited.value, depth),
            },
            expr::Data::ECall(call) => self.result(call.target, call.args.as_slice(), depth),
            expr::Data::ENew(call) => self.result(call.target, call.args.as_slice(), depth),
            _ => Thing::Other,
        }
    }

    /// What a call gives, if it loads a module or makes a function that does.
    fn result(&self, target: Expr, arguments: &[Expr], depth: u8) -> Thing {
        match self.thing(target, depth) {
            Thing::Loader => {
                let specifier = arguments.first().copied().and_then(string);
                let library = specifier.as_deref().and_then(Library::named);
                library.map_or(Thing::Other, Thing::Library)
            }
            Thing::Member(Library::Module, b"createRequire") => Thing::Loader,
            _ => Thing::Other,
        }
    }

    fn thing_of_name(&self, key: u32, depth: u8) -> Thing {
        if let Some(&(export, record)) = self.imports.get(&key) {
            let module = self.tree.library(record);
            return match export {
                Some(export) => member(module, export),
                None => module,
            };
        }
        let unbound = self
            .tree
            .symbol(key)
            .filter(|symbol| symbol.kind == symbol::Kind::Unbound);
        match unbound.map(|symbol| symbol.original_name) {
            Some(b"require") => return Thing::Loader,
            Some(b"process") => return Thing::Library(Library::Process),
            Some(b"module") => return Thing::Library(Library::Module),
            _ => {}
        }
        match self.value_of(key) {
            Some(Source::Value(value)) => self.thing(value, depth),
            Some(Source::Property(value, property)) => match string(property) {
                Some(property) => member(self.thing(value, depth), &property),
                None => Thing::Other,
            },
            _ => Thing::Other,
        }
    }

    fn argv_at(&self, expression: Expr) -> bool {
        let expr::Data::EIndex(index) = expression.data else {
            return false;
        };
        let is_second =
            matches!(index.index.data, expr::Data::ENumber(number) if number.value() == 1.0);
        is_second
            && matches!(
                self.thing(index.target, DEPTH),
                Thing::Member(Library::Process, b"argv")
            )
    }

    fn paths(&self, expression: Expr, depth: u8, follow: &mut Follow<'_>) -> Paths {
        let Some(depth) = depth.checked_sub(1) else {
            return Paths::unknown();
        };
        if let Some(text) = string(expression) {
            let is_anchored = text.starts_with(b"/");
            return Paths::of(text, is_anchored);
        }
        if let Some(key) = self.name_of(expression) {
            return self.paths_of_name(key, depth, follow);
        }
        match property_of_import_meta(expression) {
            Some(b"dirname" | b"dir") => return Paths::of(b".".to_vec(), true),
            Some(b"path" | b"filename") => return Paths::of(self.tree.path.to_vec(), true),
            Some(_) => return Paths::unknown(),
            None => {}
        }
        if self.argv_at(expression) {
            return Paths {
                is_program: true,
                ..Paths::default()
            };
        }
        match expression.data {
            expr::Data::EDot(dot) if matches!(dot.name.slice(), b"pathname" | b"href") => {
                self.paths(dot.target, depth, follow)
            }
            expr::Data::ERequireResolveString(resolve) => {
                let record = self.tree.records.get(resolve.import_record_index as usize);
                let Some(record) = record else {
                    return Paths::unknown();
                };
                let written = match record.original_path.is_empty() {
                    true => record.path.text,
                    false => record.original_path,
                };
                match is_file_specifier(written) {
                    true => Paths::of(record.path.text.to_vec(), true),
                    false => Paths::unknown(),
                }
            }
            expr::Data::ENew(call) => self.paths_of_url(call, depth, follow),
            expr::Data::ECall(call) => self.paths_of_call(call, depth, follow),
            _ => Paths::unknown(),
        }
    }

    /// The URL of the module: `import.meta.url`, the string that the parser has put in its place, or a variable that holds
    /// one of them.
    fn is_module_url(&self, mut expression: Expr) -> bool {
        for _ in 0..DEPTH {
            if property_of_import_meta(expression) == Some(b"url") {
                return true;
            }
            if let Some(text) = string(expression) {
                return text == bun_url::file_url_from_utf8(self.tree.path);
            }
            let value = self.name_of(expression).and_then(|key| self.value_of(key));
            let Some(Source::Value(value)) = value else {
                break;
            };
            expression = value;
        }
        false
    }

    /// What a URL reference beside the module names on the disk.
    fn beside_module(&self, reference: &[u8]) -> Option<Vec<u8>> {
        let base = bun_url::file_url_from_utf8(self.tree.path);
        bun_url::path_from_file_url_utf8(&bun_url::join_utf8(&base, reference)?)
    }

    fn paths_of_url(&self, call: StoreRef<E::New>, depth: u8, follow: &mut Follow<'_>) -> Paths {
        let is_url = match self.name_of(call.target) {
            Some(key) if self.imports.contains_key(&key) => {
                matches!(
                    self.thing_of_name(key, DEPTH),
                    Thing::Member(Library::Url, b"URL")
                )
            }
            Some(key) => self.tree.symbol(key).is_some_and(|symbol| {
                symbol.kind == symbol::Kind::Unbound && symbol.original_name == b"URL"
            }),
            None => false,
        };
        if !is_url {
            return Paths::unknown();
        }
        match call.args.as_slice() {
            &[whole] if self.is_module_url(whole) => Paths::of(self.tree.path.to_vec(), true),
            &[whole] => {
                let text = string(whole);
                let path = text.and_then(|text| bun_url::path_from_file_url_utf8(&text));
                path.map_or_else(Paths::unknown, |path| Paths::of(path, true))
            }
            &[reference, base] if self.is_module_url(base) => {
                let references = self.paths(reference, depth, follow);
                each(references, |reference| self.beside_module(reference))
            }
            _ => Paths::unknown(),
        }
    }

    /// `import.meta.resolve`, and `require.resolve` where the parser has left the call as it is written.
    fn is_resolve(&self, target: Expr) -> bool {
        if property_of_import_meta(target) == Some(b"resolve") {
            return true;
        }
        let expr::Data::EDot(dot) = target.data else {
            return false;
        };
        dot.name.slice() == b"resolve" && matches!(self.thing(dot.target, DEPTH), Thing::Loader)
    }

    fn paths_of_call(&self, call: StoreRef<E::Call>, depth: u8, follow: &mut Follow<'_>) -> Paths {
        let arguments = call.args.as_slice();
        let Some(&first) = arguments.first() else {
            return Paths::unknown();
        };
        if self.is_resolve(call.target) {
            let is_of_import_meta = property_of_import_meta(call.target).is_some();
            let written = self.paths(first, depth, follow);
            return each(written, |text| match is_file_specifier(text) {
                true if is_of_import_meta => self.beside_module(text),
                true => Some(text.to_vec()),
                false => None,
            });
        }
        match self.thing(call.target, DEPTH) {
            Thing::Member(Library::Url, b"fileURLToPath") if self.is_module_url(first) => {
                Paths::of(self.tree.path.to_vec(), true)
            }
            Thing::Member(Library::Url, b"fileURLToPath" | b"pathToFileURL") => {
                let given = self.paths(first, depth, follow);
                each(given, |text| match text.starts_with(b"file:") {
                    true => bun_url::path_from_file_url_utf8(text),
                    false => Some(text.to_vec()),
                })
            }
            Thing::Member(Library::Path, b"join") => {
                let mut joined = self.paths(first, depth, follow);
                for &argument in &arguments[1..] {
                    let part = self.paths(argument, depth, follow);
                    joined = joined.join(&part, false);
                }
                joined.named()
            }
            Thing::Member(Library::Path, b"resolve") => {
                let mut joined: Option<Paths> = None;
                for &argument in arguments.iter().rev() {
                    let part = self.paths(argument, depth, follow);
                    let next = match joined {
                        Some(rest) => part.join(&rest, true),
                        None => part,
                    };
                    let is_whole = next.is_all_anchored();
                    joined = Some(next);
                    if is_whole {
                        break;
                    }
                }
                joined.map_or_else(Paths::unknown, |joined| joined.named().anchored())
            }
            _ => Paths::unknown(),
        }
    }

    fn paths_of_name(&self, key: u32, depth: u8, follow: &mut Follow<'_>) -> Paths {
        let unbound = self
            .tree
            .symbol(key)
            .filter(|symbol| symbol.kind == symbol::Kind::Unbound);
        match unbound.map(|symbol| symbol.original_name) {
            Some(b"__dirname") => return Paths::of(b".".to_vec(), true),
            Some(b"__filename") => return Paths::of(self.tree.path.to_vec(), true),
            _ => {}
        }
        match self.value_of(key) {
            Some(Source::Value(value)) => self.paths(value, depth, follow),
            Some(Source::Parameter { function, index }) => match follow.call {
                Some((of, arguments)) if of == function => match argument_at(arguments, index) {
                    Some(argument) => self.paths(argument, depth, &mut Follow::at_a_call()),
                    None => Paths::unknown(),
                },
                _ if follow.follows_calls => {
                    follow.met.get_or_insert(function);
                    let mut all = Paths::default();
                    for arguments in self.calls_of(function) {
                        match argument_at(arguments, index) {
                            Some(argument) => {
                                all.add(self.paths(argument, depth, &mut Follow::at_a_call()))
                            }
                            None => all.is_unknown = true,
                        }
                    }
                    all
                }
                _ => Paths::unknown(),
            },
            _ => Paths::unknown(),
        }
    }

    fn calls_of(&self, function: u32) -> impl Iterator<Item = &[Expr]> {
        let calls = self.callers.get(&function).into_iter().flatten();
        calls.map(|&at| self.index.calls[at].0.arguments())
    }

    /// The object that the expression is or names.
    fn object(&self, mut expression: Expr) -> Option<StoreRef<E::Object>> {
        for _ in 0..DEPTH {
            if let expr::Data::EObject(object) = expression.data {
                return Some(object);
            }
            match self.value_of(self.name_of(expression)?)? {
                Source::Value(value) => expression = value,
                _ => return None,
            }
        }
        None
    }

    /// The property that the object ends up with: the last one of that name, unless something behind it can replace it.
    fn property(object: StoreRef<E::Object>, key: &[u8]) -> Property {
        for property in object.properties.as_slice().iter().rev() {
            let is_computed = property
                .flags
                .contains(bun_ast::flags::Property::IsComputed);
            if property.kind == G::PropertyKind::Spread || is_computed {
                return Property::Unknown;
            }
            if property
                .key
                .and_then(string)
                .is_some_and(|name| name == key)
            {
                return match property.value {
                    Some(value) if property.kind == G::PropertyKind::Normal => {
                        Property::Value(value)
                    }
                    _ => Property::Unknown,
                };
            }
        }
        Property::Absent
    }

    /// The paths of one call, and its folders. Where they hang on parameters of a function, each call of that function is
    /// read by itself, with all of its arguments together.
    fn gather(
        &self,
        at: i32,
        found: &mut Found,
        seen: &mut BTreeSet<Named>,
        read: impl Fn(&mut Follow<'_>) -> (Paths, Option<Paths>),
    ) {
        let mut all = Follow::all_calls();
        let of_all = read(&mut all);
        let ways: Vec<(Paths, Option<Paths>)> = match all.met {
            None => vec![of_all],
            Some(function) => self
                .calls_of(function)
                .map(|arguments| read(&mut Follow::one_call(function, arguments)))
                .collect(),
        };
        let mut is_unread = ways.is_empty();
        for (paths, folders) in ways {
            is_unread |= paths.is_unknown;
            let folders: Vec<Option<Vec<u8>>> = match folders {
                Some(folders) if !folders.is_unknown && !folders.list.is_empty() => {
                    folders.list.into_iter().map(|it| Some(it.text)).collect()
                }
                _ => vec![None],
            };
            for path in paths.list {
                let folders = match path.is_anchored {
                    true => &[None][..],
                    false => &folders[..],
                };
                for folder in folders {
                    let named = Named {
                        path: path.text.clone(),
                        folder: folder.clone(),
                    };
                    if seen.insert(named.clone()) {
                        found.named.push(named);
                    }
                }
            }
        }
        if is_unread {
            found.unread.push(at);
        }
    }

    /// The folders that the `cwd` of the object stands for. None if it has none that can be told.
    fn folders(&self, object: StoreRef<E::Object>, follow: &mut Follow<'_>) -> Option<Paths> {
        match Self::property(object, b"cwd") {
            Property::Value(cwd) => Some(self.paths(cwd, DEPTH, follow)),
            Property::Absent | Property::Unknown => None,
        }
    }

    fn fork(&self, call: &Call, at: i32, found: &mut Found, seen: &mut BTreeSet<Named>) {
        let arguments = call.arguments();
        let Some(&first) = arguments.first() else {
            return;
        };
        self.gather(at, found, seen, |follow| {
            let options = arguments[1..].iter().find_map(|&it| self.object(it));
            let folders = options.and_then(|options| self.folders(options, follow));
            (self.paths(first, DEPTH, follow), folders)
        });
    }

    fn setup(&self, call: &Call, at: i32, found: &mut Found, seen: &mut BTreeSet<Named>) {
        let Some(&first) = call.arguments().first() else {
            return;
        };
        let exec = match self
            .object(first)
            .map(|it| (it, Self::property(it, b"exec")))
        {
            Some((settings, Property::Value(exec))) => (settings, exec),
            Some((_, Property::Absent)) => return,
            Some((_, Property::Unknown)) | None => {
                found.unread.push(at);
                return;
            }
        };
        let (settings, exec) = exec;
        self.gather(at, found, seen, |follow| {
            let folders = self.folders(settings, follow);
            (self.paths(exec, DEPTH, follow), folders)
        });
    }
}

/// Whether the module can start a file at all, as its text or its imports show: a name of an import can be written with
/// escapes that the text does not show.
pub(super) fn may_start(text: &[u8], records: &[ImportRecord<'_>]) -> bool {
    let names: [&[u8]; 2] = [b"child_process", b"cluster"];
    names
        .iter()
        .any(|name| text.windows(name.len()).any(|window| window == *name))
        || records.iter().any(|record| {
            matches!(
                Library::named(record.path.text),
                Some(Library::ChildProcess | Library::Cluster)
            )
        })
}

/// What the calls in the tree name.
pub(super) fn read(tree: &Tree<'_>) -> Found {
    let mut indexing = Indexing {
        tree,
        index: Index::default(),
    };
    for part in tree.parts {
        walk::statements(part.stmts.slice(), &mut indexing);
    }
    let index = indexing.index;
    let mut imports = BTreeMap::new();
    for (name, import) in tree.imports.iter() {
        let export = import.alias.as_ref().filter(|_| !import.alias_is_star);
        let export = export.map(|alias| alias.slice());
        let export = export.filter(|&export| export != b"default");
        imports.insert(tree.key(*name), (export, import.import_record_index));
    }
    let mut reading = Reading {
        tree,
        index,
        imports,
        callers: BTreeMap::new(),
    };
    for at in 0..reading.index.calls.len() {
        if let Some(function) = reading.name_of(reading.index.calls[at].0.target()) {
            reading.callers.entry(function).or_default().push(at);
        }
    }
    let mut found = Found::default();
    let mut seen = BTreeSet::new();
    for (call, at) in &reading.index.calls {
        match reading.thing(call.target(), DEPTH) {
            Thing::Member(Library::ChildProcess, b"fork") => {
                reading.fork(call, *at, &mut found, &mut seen);
            }
            Thing::Member(Library::Cluster, b"setupPrimary" | b"setupMaster") => {
                reading.setup(call, *at, &mut found, &mut seen);
            }
            _ => {}
        }
    }
    found
}
