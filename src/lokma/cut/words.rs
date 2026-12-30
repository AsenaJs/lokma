//! What a program uses of the runtime, in the words that `scripts/build/lokma/cut-rules.ts` describes.

use std::collections::{BTreeMap, BTreeSet};

use bun_core::strings;
use bun_hash::FxHashSet;

use crate::{code_text, languages};

/// The words of a program, gathered use by use.
#[derive(Clone, Default)]
pub struct Words {
    words: Vec<Vec<u8>>,
    /// Each global by its name, and whether more happens with it than a look at its constants.
    globals: BTreeMap<Vec<u8>, bool>,
    texts: Vec<Box<[u8]>>,
    /// The keys of the objects and classes that the program writes out. It can read them, and use one as a name.
    keys: Vec<Box<[u8]>>,
    runs_text: bool,
    /// The text runs in the place of the program where it is evaluated, which has a `require`.
    evaluates_in_place: bool,
    loads_by_computed_name: bool,
    /// The name can be that of any built-in module: no piece of it that the program writes out says otherwise.
    loads_any_module: bool,
    /// All modules that such a name can mean, until they are added. Empty where only those count that a text names.
    modules: Vec<Box<[u8]>>,
    unread_options: Vec<Box<[u8]>>,
    reason_to_keep_all: Option<String>,
    /// The program can ask for any language.
    takes_any_language: bool,
    /// Where it was first seen to, as file and line.
    any_language_place: Option<String>,
    keeps_every_language: bool,
    of_command_line: Option<String>,
}

/// What a program uses of the runtime.
#[derive(Debug, PartialEq, Eq)]
pub struct Needs {
    pub words: Vec<Vec<u8>>,
    /// The program loads a module by a name that can be that of any built-in one.
    pub loads_any_module: bool,
    /// Texts such as `http` that can be the names of modules, of a program that computes the name of one. Only a name with
    /// its prefix (`node:http`) counts there: `http`, `url` and `path` are everyday words.
    pub names_without_prefix: Vec<Box<[u8]>>,
    /// The functions, such as `Bun.serve`, that get options which the program does not write out.
    pub unread_options: Vec<Box<[u8]>>,
    /// Every language stays because of the program and not because of `--keep`. With the place in the program where it
    /// asks for one that is only known at run time, or empty.
    pub language_from_program: Option<String>,
    /// What the program uses of the command line of Bun, such as `Bun.build`. A runtime of its own cannot have that.
    pub of_command_line: Option<String>,
}

impl Needs {
    /// Whether the program can ask for something that needs the data of ICU.
    pub fn asks_for_languages(&self) -> bool {
        self.words.iter().any(|word| word == languages::ANY)
    }
}

/// The names of the global object. The reader follows them to the object and does not report them, so the words in the text of
/// the program say whether one is read.
const GLOBAL_OBJECTS: [&[u8]; 4] = [b"globalThis", b"global", b"self", b"window"];

/// The globals that run text as code.
const RUN_TEXT: [&[u8]; 3] = [b"eval", b"Function", b"Worker"];

const LISTENS: [&[u8]; 5] = [
    b"p:process.on",
    b"p:process.once",
    b"p:process.addListener",
    b"p:process.prependListener",
    b"p:process.prependOnceListener",
];
/// Stands in front of a word that is there only because the program hands on options that the build cannot read.
pub(crate) const FOR_OPTIONS: &[u8] = b"build:for-options:";
/// What such options of any function that takes a `tls` can ask for, and what those of `Bun.serve` can beside it.
const PARTS_OF_OPTIONS: [&[u8]; 1] = [b"tls"];
const PARTS_OF_SERVER_OPTIONS: [&[u8]; 3] = [b"http2", b"http3", b"perMessageDeflate"];
/// The reader of handles is there only because the program gives `Bun.spawn` an `ipc`.
pub(crate) const HANDLES_OF_CHILDREN: &[u8] = b"build:handles-of-children";
/// What the reader calls a default export that the file does not write out. Only that of the entry point is served, so whoever
/// knows which file that is says `Bun.serve` in its place.
pub const DEFAULT_EXPORT: &[u8] = b"export default";
/// Options of the run that do something before the program starts, and the word of what they use: those that connect a
/// client or change how one connects. `--define` and `--drop` are not among them. They change code that is transpiled, and
/// a program without a transpiler forgets them (`has_transpiler` in `src/runtime/cli/lokma_start.rs`).
const STARTS_WITH_OPTION: [(&[u8], &[u8], &[u8]); 5] = [
    (b"--experimental-http2-fetch", b"q:", b"http2"),
    (b"--experimental-http3-fetch", b"q:", b"http3"),
    (b"--fetch-preconnect", b"g:", b"fetch"),
    (b"--sql-preconnect", b"p:", b"Bun.sql"),
    (b"--redis-preconnect", b"p:", b"Bun.redis"),
];
/// What reads a `file:` URL, whose host can need the tables for names that are not ASCII.
const RESOLVES_ADDRESSES: [&[u8]; 2] = [b"import.meta.resolve", b"import.meta.resolveSync"];
/// The paths and modules that need the command line of Bun, which no runtime of a program has.
const NEEDS_COMMAND_LINE: [&[u8]; 6] = [
    b"Bun.build",
    b"Bun.jest",
    b"bun:test",
    b"bun:test/vitest",
    b"node:test",
    b"bun:internal-for-testing",
];
/// What else opens the channel to the parent. Messages can arrive then, in the form that the parent has chosen, and
/// `conditions.txt` has all of that with `p:process.send`.
const OPENS_CHANNEL: [&[u8]; 3] = [
    b"p:process.channel",
    b"p:process.connected",
    b"p:process.disconnect",
];
/// The reader of handles. The parent can send a socket or a server with each message, and the runtime makes it before it
/// asks any listener, so every program that opens the channel has this word, whatever its listeners take. So has one that
/// holds `process` as a whole, and one that gives `Bun.spawn` an `ipc`: a child can send them too. A built-in module that does receives no messages, so `cut-rules.ts` does not take
/// `p:process.*` for this word.
pub(crate) const TAKES_HANDLES: &[u8] = b"process.channel.handle";
/// What the reader reports for `process.on(name, ...)` with a name that it does not know: it can be `message`.
const LISTENS_TO_ANY: &[u8] = b"p:process.anyEvent";
/// What has the transpiler, which can load a macro for a file that it reads: `MacroEntryPoint::generate` in
/// `src/bundler/entry_points.rs` writes a text for it, and no file of the program has the names in there.
const TRANSPILES: [&[u8]; 4] = [
    b"build:transpiler",
    b"p:Bun.Transpiler",
    b"p:Bun.build",
    b"p:Bun.plugin",
];
/// The events that make a child process open the channel to its parent.
const CHANNEL_EVENTS: [&[u8]; 3] = [b"message", b"disconnect", b"internalMessage"];

impl Words {
    /// The word of `name` as what `prefix` says, `i:` and `fs` for the module `fs`.
    pub fn add(&mut self, prefix: &[u8], name: &[u8]) {
        self.words.push([prefix, name].concat());
    }

    /// Every name in the code of a file. One as short as `h2` or `s3` is also what a minifier calls a variable, so it counts
    /// as what the program asks for only behind a dot, or in a text or a key ([`Words::add_short_names`]), or if the reader
    /// has followed it to its holder: `const { s3 } = Bun`.
    pub fn add_names(&mut self, code: &[u8]) {
        let (mut names, mut members) = (FxHashSet::default(), FxHashSet::default());
        for name in identifiers(code) {
            if names.insert(name) {
                self.add(b"w:", name);
                if !is_short(name) {
                    self.add(b"q:", name);
                }
            }
            let start = name.as_ptr() as usize - code.as_ptr() as usize;
            if is_short(name) && code[..start].ends_with(b".") && members.insert(name) {
                self.add(b"q:", name);
            }
        }
    }

    /// The names in a text or a key that [`Words::add_names`] leaves out. `kind` is as in [`Words::note`].
    pub fn add_short_names(&mut self, kind: u32, text: &[u8]) {
        if !matches!(kind, 5 | 12) {
            return;
        }
        let is_of_s3 = |scheme: &[u8]| scheme.eq_ignore_ascii_case(b"s3://");
        if text.get(..5).is_some_and(is_of_s3) {
            self.add(b"q:", b"s3");
        }
        for name in identifiers(text).filter(|name| is_short(name)) {
            self.add(b"q:", name);
        }
    }

    /// The words for a value of `--keep` (`keep.rs`), as if the program used them. To be called before [`Words::finish`],
    /// which draws from a word what follows from it.
    pub fn keep(&mut self, words: Vec<Vec<u8>>) {
        for word in words {
            if let Some(module) = word.strip_prefix(b"i:") {
                self.add_module(module);
                continue;
            }
            self.keeps_every_language |= word == languages::EVERY;
            let global = word.strip_prefix(b"g:").or(word.strip_prefix(b"n:"));
            self.runs_text |= global.is_some_and(|name| RUN_TEXT.contains(&name));
            self.words.push(word);
        }
    }

    /// What `--compile-exec-argv` asks for: the reader of options, and what some of them start before the program. `argv` has
    /// the options as the start splits them, which reads quotation marks and backslashes.
    pub fn add_run_options(&mut self, argv: &[Vec<u8>]) {
        self.add(b"build:", b"options");
        for (option, prefix, name) in STARTS_WITH_OPTION {
            if argv.iter().any(|word| word.starts_with(option)) {
                self.add(prefix, name);
            }
        }
    }

    /// The program can use everything, and `reason` says why. The first reason is the one that is told.
    pub fn keep_all(&mut self, reason: String) {
        self.reason_to_keep_all.get_or_insert(reason);
    }

    /// Where the reader saw a use, for one that the build tells of.
    pub fn note_place(&mut self, kind: u32, name: &[u8], file: &[u8], line: u32) {
        if kind == 10 && name.is_empty() {
            let file = String::from_utf8_lossy(file);
            self.any_language_place.get_or_insert_with(|| format!("{file}:{line}"));
        }
    }

    /// A use that the reader of the bytecode reports. `kind` is an `LkUseKind` of `src/quickjs/uses.h`, in the order there.
    pub fn note(&mut self, kind: u32, name: &[u8]) {
        if matches!(kind, 0 | 2 | 7) {
            self.note_command_line(name);
        }
        match kind {
            0 => self.add_path(name, false),
            1 => self.add_all_of(name),
            2 => self.add_module(name),
            3 | 4 => self.load_any_module(),
            13 => self.loads_by_computed_name = true,
            5 => self.texts.push(name.into()),
            7 => self.add_path(name, true),
            8 => {
                self.runs_text = true;
                self.add_global(b"Function", true);
                self.evaluates_in_place |= name == b"eval";
            }
            9 if matches!(name, b"fetch" | b"Bun.fetch" | DEFAULT_EXPORT) => {}
            9 => self.unread_options.push(name.into()),
            10 => self.add_language(name),
            11 => {}
            12 => self.keys.push(name.into()),
            _ => self.keep_all(String::from_utf8_lossy(name).into_owned()),
        }
    }

    fn note_command_line(&mut self, name: &[u8]) {
        if NEEDS_COMMAND_LINE.contains(&name) {
            let name = || String::from_utf8_lossy(name).into_owned();
            self.of_command_line.get_or_insert_with(name);
        }
    }

    fn load_any_module(&mut self) {
        self.loads_by_computed_name = true;
        self.loads_any_module = true;
    }

    /// A module that the program loads by a name which is only known at run time can be each of `modules`. Without this call it
    /// can be each one that a text names with its prefix: `--only-named-modules`.
    pub fn can_load(&mut self, modules: Vec<Box<[u8]>>) {
        self.modules = modules;
    }

    fn add_any_module(&mut self) {
        if self.loads_any_module {
            for name in core::mem::take(&mut self.modules) {
                self.add_module(&name);
            }
        }
    }

    /// Every word of the program, or why it can use everything.
    ///
    /// Code that is made from text (`eval`, `Function`) can name what a text of the program says as code would
    /// (`code_text.rs`).
    pub fn finish(mut self) -> Result<Needs, String> {
        if let Some(reason) = self.reason_to_keep_all.take() {
            return Err(reason);
        }
        let texts = core::mem::take(&mut self.texts);
        self.add_parts_of_names(&texts);
        self.runs_text |= self.loads_text_as_module(&texts);
        let has_read_code = self.runs_text;
        if has_read_code {
            self.add_code(&texts);
        }
        self.add_any_module();
        let mut names_without_prefix = match self.loads_by_computed_name {
            true => self.add_loadable(&texts),
            false => Vec::new(),
        };
        self.add_database(&texts);
        let has_text = |name: &[u8]| texts.iter().any(|text| **text == *name);
        if self.has_one_of(&[b"p:process.emit"]) && has_text(b"warning") {
            self.add(b"p:", b"process.emitWarning");
        }
        let names_in_objects = self.names_in_objects(&texts);
        if self.loads_by_computed_name {
            let is_bun = |name: &[u8]| name == b"bun";
            for name in names_in_objects.iter().filter(|name| has_prefix(name) && !needs_command_line(name) || is_bun(name)) {
                self.add_module(name);
            }
            if texts.iter().any(|text| is_bun(text)) {
                self.add_module(b"bun");
            }
            let without_prefix = |name: &&Box<[u8]>| can_be_module(name) && !has_prefix(name) && !needs_command_line(name);
            names_without_prefix.extend(names_in_objects.iter().filter(without_prefix).cloned());
        }
        self.add_any_module();
        self.runs_text |= self.loads_text_as_module(&texts);
        if self.runs_text && !has_read_code {
            self.add_code(&texts);
        }
        self.add_any_module();
        if (self.runs_text || self.loads_by_computed_name)
            && texts.iter().chain(&names_in_objects).any(|text| is_add_on(text))
        {
            self.add(b"p:", b"process.dlopen");
        }
        if self.loads_text_as_module(&texts) {
            self.add(b"build:", b"transpiler");
        }
        if self.loads_by_computed_name {
            self.add(b"build:", b"computed");
            self.add(b"build:", b"files");
        }
        if self.runs_text {
            self.add_global(b"RegExp", false);
        }
        self.add_languages(&texts);
        for (name, is_made) in core::mem::take(&mut self.globals) {
            self.add(b"g:", &name);
            if is_made {
                self.add(b"n:", &name);
            }
        }
        for name in GLOBAL_OBJECTS {
            if self.has_one_of(&[&[b"q:", name].concat()]) {
                self.add(b"g:", name);
            }
        }
        let can_be_message = self.names_a_channel_event(&texts) || self.has_one_of(&[LISTENS_TO_ANY]);
        if self.has_one_of(&LISTENS) && can_be_message {
            self.add(b"p:", b"process.channel");
        }
        if self.has_one_of(&OPENS_CHANNEL) {
            self.add(b"p:", b"process.send");
        }
        let hears_children = self.has_one_of(&[b"p:Bun.spawn", b"p:Bun.*"]) && self.has_one_of(&[b"q:ipc"]);
        if self.has_one_of(&[b"p:process.send"]) {
            self.add(b"p:", TAKES_HANDLES);
        } else if hears_children {
            self.add(b"p:", TAKES_HANDLES);
            self.words.push(HANDLES_OF_CHILDREN.to_vec());
        }
        if self.has_one_of(&TRANSPILES) {
            self.add(b"g:", b"Bun");
            self.add(b"g:", b"console");
            self.add(b"p:", b"Bun.registerMacro");
            self.add(b"p:", b"console.error");
        }
        if self.has_one_of(&[b"w:upgradeTLS"]) {
            self.add(b"q:", b"tls");
        }
        let has_options_of_server = self.unread_options.iter().any(|function| **function == *b"Bun.serve");
        let of_server = PARTS_OF_SERVER_OPTIONS.iter().filter(|_| has_options_of_server);
        let of_any = PARTS_OF_OPTIONS.iter().filter(|_| !self.unread_options.is_empty());
        for part in of_any.chain(of_server).copied().collect::<Vec<_>>() {
            let word = [b"q:", part].concat();
            if !self.has_one_of(&[&word]) {
                self.words.push([FOR_OPTIONS, &word].concat());
                self.words.push(word);
            }
        }
        if self.has_one_of(&[b"i:http"]) && self.has_one_of(&[b"q:WebSocket"]) {
            self.add(b"n:", b"WebSocket");
        }
        let from_program = self.takes_any_language && !self.keeps_every_language;
        Ok(Needs {
            words: self.words,
            loads_any_module: self.loads_any_module,
            names_without_prefix,
            unread_options: self.unread_options,
            language_from_program: from_program.then(|| self.any_language_place.unwrap_or_default()),
            of_command_line: self.of_command_line,
        })
    }

    fn add_language(&mut self, tag: &[u8]) {
        if tag.is_empty() {
            self.take_any_language();
        } else {
            self.words.extend(languages::words_of_tag(tag));
        }
    }

    fn take_any_language(&mut self) {
        self.takes_any_language = true;
        self.words.push(languages::EVERY.to_vec());
    }

    /// What follows for languages from the words and texts of the whole program. Code that is made from text can ask for
    /// any if a text names a function that takes one, and the list of all orders of letters is read from every language.
    /// Some options need ICU in English too, and so does the segmentation of words, whose dictionaries a text of any
    /// language can need.
    fn add_languages(&mut self, texts: &[Box<[u8]>]) {
        let is_function = |name: &[u8]| languages::FUNCTIONS.contains(&name);
        if self.runs_text && texts.iter().flat_map(|text| identifiers(text)).any(is_function) {
            self.take_any_language();
        }
        let names = |name: &[u8]| self.has_one_of(&[&[b"q:", name].concat()]);
        let takes_language = languages::FUNCTIONS.iter().any(|name| names(name));
        let needs_english = languages::ENGLISH_NEEDS_ICU.iter().any(|name| names(name))
            || names(b"Segmenter") && (names(b"word") || names(b"isWordLike"));
        let lists_collations = names(b"supportedValuesOf") && names(b"collation");
        if takes_language && lists_collations {
            self.take_any_language();
        }
        if takes_language && needs_english {
            self.words.push(languages::ENGLISH.to_vec());
        }
        if self.words.iter().any(|word| word.starts_with(languages::PREFIX)) {
            self.words.push(languages::ANY.to_vec());
        }
    }

    /// Adds each module that a text names with its prefix, and gives the texts that could be names of modules without one.
    /// One of those modules can be `node:vm`, which runs text: then what a text quotes counts as well.
    fn add_loadable(&mut self, texts: &[Box<[u8]>]) -> Vec<Box<[u8]>> {
        let mut names_without_prefix = Vec::new();
        for text in texts.iter().filter(|text| can_be_module(text) && !needs_command_line(text)) {
            match has_prefix(text) {
                true => self.add_module(text),
                false => names_without_prefix.push(text.clone()),
            }
        }
        if self.runs_text {
            let quoted = texts.iter().flat_map(|text| code_text::quoted_names(text));
            for name in quoted.filter(|name| has_prefix(name) && !needs_command_line(name)) {
                self.add_module(name);
            }
        }
        names_without_prefix
    }

    /// The program starts a Worker or imports a module from a URL that it makes from text, or that has the text. The loader
    /// reads such a text as it reads a file, and what it names counts as what the program names.
    fn loads_text_as_module(&self, texts: &[Box<[u8]>]) -> bool {
        let is_worker = |name: &[u8]| name == b"Worker";
        let starts_worker = self.has_one_of(&[b"i:worker_threads"])
            || (self.globals.iter()).any(|(name, is_made)| *is_made && is_worker(name));
        let is_code = |text: &[u8]| {
            text.strip_prefix(b"data:").is_some_and(|rest| {
                let mut parts = bun_core::strings::split_any(rest, b",;");
                parts.next().is_some_and(|kind| kind.ends_with(b"script"))
            })
        };
        texts.iter().any(|text| is_code(text))
            || (starts_worker || self.loads_by_computed_name)
                && self.has_one_of(&[b"q:createObjectURL"])
            || self.has_one_of(&[b"i:worker_threads"]) && self.has_one_of(&[b"q:eval"])
    }

    /// The module of `import db from "./t.db" with { type: "sqlite" }` is a text of ours that opens the file
    /// (`lokma_data_files.rs`), so it needs the parser and `bun:sqlite`.
    fn add_database(&mut self, texts: &[Box<[u8]>]) {
        let has_key = |name: &[u8]| self.keys.iter().any(|key| **key == *name);
        if has_key(b"with") && has_key(b"type") && texts.iter().any(|text| **text == *b"sqlite") {
            self.add_module(b"bun:sqlite");
            self.add(b"build:", b"texts");
        }
    }

    /// The keys of the program's objects and classes, and those in its texts that look like JSON.
    fn names_in_objects(&mut self, texts: &[Box<[u8]>]) -> Vec<Box<[u8]>> {
        let is_json = |text: &&Box<[u8]>| matches!(text.trim_ascii_start().first(), Some(b'{' | b'['));
        let in_json = texts.iter().filter(is_json).flat_map(|text| code_text::quoted_names(text));
        let mut names: Vec<Box<[u8]>> = in_json.map(Box::from).collect();
        names.append(&mut self.keys);
        names
    }

    /// A text is the name of such an event, or code that is made from text quotes one.
    fn names_a_channel_event(&self, texts: &[Box<[u8]>]) -> bool {
        let is_event = |name: &[u8]| CHANNEL_EVENTS.contains(&name);
        let mut quoted = texts.iter().flat_map(|text| code_text::quoted_names(text));
        texts.iter().any(|text| is_event(text)) || self.runs_text && quoted.any(is_event)
    }

    fn has_one_of(&self, words: &[&[u8]]) -> bool {
        self.words.iter().any(|word| words.contains(&&word[..]))
    }

    /// What the texts can name as code. A piece of one that uses `Bun` without saying what it reads from it can be followed
    /// by a piece that does, so every name in every text counts as a member then.
    fn add_code(&mut self, texts: &[Box<[u8]>]) {
        let has_require = self.evaluates_in_place || self.loads_by_computed_name;
        for text in texts {
            for name in code_text::globals(text) {
                self.add_global(name, true);
            }
            for module in code_text::loads(text, has_require) {
                match module {
                    Some(name) => {
                        self.note_command_line(name);
                        self.add_module(name);
                    }
                    None => self.load_any_module(),
                }
            }
        }
        for holder in HOLDERS {
            let mut is_whole = false;
            for text in texts {
                for member in code_text::members(text, holder) {
                    match member {
                        Some(name) => {
                            self.note_command_line(&[holder, b".", name].concat());
                            self.add_member(holder, name);
                        }
                        None => is_whole = true,
                    }
                }
            }
            if is_whole {
                for name in texts.iter().flat_map(|text| identifiers(text)) {
                    self.add_member(holder, name);
                }
            }
        }
    }

    /// A program can put the name of a member together: `buffer["readUInt" + bits + "BE"]()`. Each text that can be a part
    /// of a name counts as its beginning (`w:readUInt*`) and as its end (`w:*Hours`), as [`Parts`] reads them.
    fn add_parts_of_names(&mut self, texts: &[Box<[u8]>]) {
        let is_part = |text: &&Box<[u8]>| text.len() >= Parts::SHORTEST && is_of_identifier(text);
        for text in texts.iter().filter(is_part) {
            self.add(b"w:", &[text, &b"*"[..]].concat());
            self.add(b"w:*", text);
        }
    }

    fn add_member(&mut self, holder: &[u8], name: &[u8]) {
        self.add(b"p:", &[holder, b".", name].concat());
    }

    /// `node:vm` and a Worker run text, and `node:module` gives a `require` that the reader does not know as one. A native
    /// add-on is loaded as `process.dlopen` loads it.
    fn add_module(&mut self, name: &[u8]) {
        if is_add_on(name) {
            self.add(b"p:", b"process.dlopen");
        }
        if name.starts_with(b"file:") {
            self.add(b"p:", RESOLVES_ADDRESSES[0]);
        }
        if [&b"/"[..], b".", b"file:"].iter().any(|beginning| name.starts_with(beginning)) {
            self.add(b"build:", b"files");
        }
        let name = without_node(name);
        self.runs_text |= matches!(name, b"vm" | b"worker_threads");
        if name == b"module" {
            self.load_any_module();
        }
        if name == b"bun" {
            self.add_global(b"Bun", false);
        }
        self.add(b"i:", name);
    }

    /// `is_made`: more happens with it than a look at its constants. The native code of a class is only for that.
    fn add_global(&mut self, name: &[u8], is_made: bool) {
        match self.globals.get_mut(name) {
            Some(before) => *before |= is_made,
            None => {
                self.globals.insert(name.to_vec(), is_made);
            }
        }
    }

    fn add_path(&mut self, path: &[u8], is_called: bool) {
        let (first, rest) = strings::split_once_char(path, b'.').unwrap_or((path, b""));
        let is_made = match rest {
            b"" => is_called,
            _ => !is_constant(rest),
        };
        self.add_global(first, is_made);
        self.runs_text |= RUN_TEXT.contains(&first) && (first != b"Worker" || is_called);
        if !rest.is_empty() && HOLDERS.contains(&first) {
            let member = strings::split_once_char(rest, b'.').map_or(rest, |(member, _)| member);
            self.add_member(first, member);
            if is_short(member) {
                self.add(b"q:", member);
            }
        }
        if path == TAKES_HANDLES {
            self.add(b"p:", path);
        }
        if RESOLVES_ADDRESSES.contains(&path) {
            self.add(b"p:", RESOLVES_ADDRESSES[0]);
        }
    }

    /// Which parts of a language stay is decided by these names.
    fn add_parts_of_intl(&mut self) {
        for name in languages::PARTS {
            self.add(b"q:", name);
        }
    }

    fn add_all_of(&mut self, path: &[u8]) {
        match path {
            b"" => {
                self.add(b"g:", b"*");
                self.add(b"n:", b"*");
                for holder in HOLDERS {
                    self.add_all_of(holder);
                }
                self.add_parts_of_intl();
            }
            b"import.meta" => self.add_path(RESOLVES_ADDRESSES[0], true),
            b"Intl" => {
                self.add_path(path, true);
                self.add_parts_of_intl();
            }
            _ if HOLDERS.contains(&path) => {
                self.add(b"g:", path);
                self.add(b"p:", &[path, b".*"].concat());
                if path == b"process" {
                    self.add(b"p:", TAKES_HANDLES);
                }
            }
            _ => self.add_path(path, true),
        }
    }
}

/// The globals whose members are cut one by one.
const HOLDERS: [&[u8]; 3] = [b"Bun", b"process", b"console"];

/// `OPEN` of `WebSocket.OPEN`, or nothing: the reader reports a path with each of its parents.
fn is_constant(member: &[u8]) -> bool {
    member
        .iter()
        .all(|byte| byte.is_ascii_uppercase() || *byte == b'_')
}

fn is_short(name: &[u8]) -> bool {
    name.len() <= 3
}

/// A module that no cut executable has. One that only stands in a text does not count: the program gets an error that it can
/// catch, as in one that was only trimmed.
fn needs_command_line(name: &[u8]) -> bool {
    NEEDS_COMMAND_LINE.contains(&name)
}

fn has_prefix(name: &[u8]) -> bool {
    name.starts_with(b"node:") || name.starts_with(b"bun:")
}

fn is_add_on(name: &[u8]) -> bool {
    name.ends_with(b".node")
}

fn can_be_module(text: &[u8]) -> bool {
    let name = without_node(text);
    let name = name.strip_prefix(b"bun:").unwrap_or(name);
    !name.is_empty()
        && name
            .iter()
            .all(|byte| byte.is_ascii_alphanumeric() || matches!(byte, b'_' | b'-' | b'/'))
}

/// What a program can put the names of members together from.
pub(crate) struct Parts<'w> {
    beginnings: BTreeSet<&'w [u8]>,
    ends: BTreeSet<&'w [u8]>,
}

impl<'w> Parts<'w> {
    /// A shorter text is no part. `BE` of `readUInt16BE` is not needed either, its beginning is enough.
    const SHORTEST: usize = 3;
    /// `read` and `write` say enough. `get` and `set` need an end beside them, as in `"get" + unit` with a text `Hours`.
    const ENOUGH: usize = 4;

    pub(crate) fn of(words: &[&'w [u8]]) -> Self {
        let names = || words.iter().filter_map(|word| word.strip_prefix(b"w:"));
        Self {
            beginnings: names().filter_map(|name| name.strip_suffix(b"*")).collect(),
            ends: names().filter_map(|name| name.strip_prefix(b"*")).collect(),
        }
    }

    /// Whether `name` begins with one of the texts, and ends with another one where the first is short.
    pub(crate) fn can_make(&self, name: &[u8]) -> bool {
        (Self::SHORTEST..name.len()).any(|at| {
            let (beginning, rest) = name.split_at(at);
            let ends = || {
                (0..=rest.len().saturating_sub(Self::SHORTEST))
                    .any(|at| self.ends.contains(&rest[at..]))
            };
            self.beginnings.contains(beginning) && (at >= Self::ENOUGH || ends())
        })
    }
}

pub(crate) fn without_node(specifier: &[u8]) -> &[u8] {
    specifier.strip_prefix(b"node:").unwrap_or(specifier)
}

/// Whether `text` can stand in a name. It can begin with a digit, as the end of one.
fn is_of_identifier(text: &[u8]) -> bool {
    text.iter()
        .all(|byte| byte.is_ascii_alphanumeric() || matches!(byte, b'_' | b'$'))
}

/// The names in a text of a program. A name with a letter outside of ASCII is none of the runtime.
pub fn identifiers(text: &[u8]) -> impl Iterator<Item = &[u8]> {
    text.split(|byte| !byte.is_ascii_alphanumeric() && !matches!(byte, b'_' | b'$'))
        .filter(|word| word.first().is_some_and(|first| !first.is_ascii_digit()))
}

#[cfg(test)]
mod tests {
    use super::*;

    const PATH: u32 = 0;
    const ALL_OF: u32 = 1;
    const MODULE: u32 = 2;
    const ANY_MODULE: u32 = 3;
    const ANY_IMPORT: u32 = 4;
    const COMPUTED_FILE: u32 = 13;
    const TEXT: u32 = 5;
    const KEY: u32 = 12;
    const EVERYTHING: u32 = 6;
    const CALL: u32 = 7;
    const RUNS_TEXT: u32 = 8;
    const LOCALE: u32 = 10;

    /// Stands for the kernel of `bun_highway`, which this crate's test binary does not have. `bun_highway` passes a slice.
    #[unsafe(no_mangle)]
    unsafe extern "C" fn highway_index_of_char(
        haystack: *const u8,
        len: usize,
        needle: u8,
    ) -> usize {
        let haystack = unsafe { core::slice::from_raw_parts(haystack, len) };
        haystack.iter().position(|&it| it == needle).unwrap_or(len)
    }

    /// The same for the kernel that looks for one of several.
    #[unsafe(no_mangle)]
    unsafe extern "C" fn highway_index_of_any_char(
        text: *const u8,
        text_len: usize,
        chars: *const u8,
        chars_len: usize,
    ) -> usize {
        let (text, chars) = unsafe {
            (
                core::slice::from_raw_parts(text, text_len),
                core::slice::from_raw_parts(chars, chars_len),
            )
        };
        let mut places = text.iter();
        places.position(|it| chars.contains(it)).unwrap_or(text_len)
    }

    fn needs(uses: &[(u32, &str)]) -> Needs {
        let mut words = Words::default();
        for &(kind, name) in uses {
            words.note(kind, name.as_bytes());
        }
        words.finish().unwrap()
    }

    fn words(uses: &[(u32, &str)]) -> Vec<String> {
        needs(uses)
            .words
            .into_iter()
            .map(|word| String::from_utf8(word).unwrap())
            .collect()
    }

    fn says(words: &[String], word: &str) -> bool {
        words.iter().any(|one| one == word)
    }

    #[test]
    fn a_name_that_is_known_only_at_run_time_can_be_each_module_with_its_prefix_in_a_text() {
        for loads in [(ANY_MODULE, ""), (ANY_IMPORT, ""), (MODULE, "node:module")] {
            let needs = needs(&[
                loads,
                (TEXT, "node:fs"),
                (TEXT, "bun:sqlite"),
                (TEXT, "http"),
                (TEXT, "child_process"),
                (TEXT, "*"),
                (TEXT, "node:*"),
                (TEXT, "see node:os"),
            ]);
            let found: Vec<_> = needs
                .words
                .iter()
                .filter(|word| *word != b"i:module" && !word.starts_with(b"w:"))
                .collect();
            assert_eq!(found, [&b"i:fs"[..], b"i:bun:sqlite", b"build:computed", b"build:files"]);
            assert_eq!(
                needs.names_without_prefix,
                [Box::from(&b"http"[..]), Box::from(&b"child_process"[..])]
            );
        }
    }

    #[test]
    fn a_name_that_can_be_any_module_keeps_them_all() {
        let modules = || [&b"zlib"[..], b"vm", b"bun:sqlite"].map(Box::from).to_vec();
        let read = |uses: &[(u32, &str)], can_load: Vec<Box<[u8]>>| {
            let mut words = Words::default();
            words.can_load(can_load);
            for &(kind, name) in uses {
                words.note(kind, name.as_bytes());
            }
            let needs = words.finish().unwrap();
            let words = needs.words.into_iter().map(|word| String::from_utf8(word).unwrap());
            (needs.loads_any_module, words.collect::<Vec<_>>())
        };
        let in_a_text = [(PATH, "Function"), (TEXT, "return import(name)")];
        for loads in [&[(ANY_MODULE, "")][..], &[(ANY_IMPORT, "")], &[(MODULE, "node:module")], &in_a_text] {
            let (loads_any, words) = read(loads, modules());
            assert!(loads_any, "{loads:?}");
            for word in ["i:zlib", "i:vm", "i:bun:sqlite", "build:computed", "g:RegExp"] {
                assert!(says(&words, word), "{loads:?} {word}");
            }
            assert!(!says(&read(loads, Vec::new()).1, "i:zlib"), "{loads:?}");
        }
        let (_, runs_text) = read(&[(ANY_IMPORT, ""), (TEXT, "new File([], 'x')")], modules());
        assert!(says(&runs_text, "g:File"));
        let (loads_any, file) = read(&[(COMPUTED_FILE, "import"), (TEXT, "node:os")], modules());
        assert!(!loads_any);
        assert!(says(&file, "build:computed"));
        assert!(says(&file, "i:os"));
        assert!(!says(&file, "i:zlib"));
        assert!(!read(&[(MODULE, "node:zlib")], modules()).0);
        for (name, is_file) in [("/etc/a.toml", true), ("file:///a.toml", true), ("./a.toml", true), ("zod", false)] {
            assert_eq!(says(&read(&[(MODULE, name)], modules()).1, "build:files"), is_file, "{name}");
        }
    }

    #[test]
    fn a_key_without_a_prefix_is_told_as_a_text_is() {
        let needs = needs(&[(ANY_MODULE, ""), (KEY, "zlib"), (TEXT, r#"{ "http": 1 }"#)]);
        let mut told = needs.names_without_prefix;
        told.retain(|name| !name.starts_with(b"{"));
        assert_eq!(told, [Box::from(&b"http"[..]), Box::from(&b"zlib"[..])]);
        assert!(!needs.words.iter().any(|word| word == b"i:zlib" || word == b"i:http"));
    }

    #[test]
    fn a_computed_load_of_a_module_that_runs_text_makes_the_texts_count() {
        for module in ["node:vm", "node:worker_threads"] {
            let words = words(&[
                (ANY_MODULE, ""),
                (TEXT, "new File([], 'x')"),
                (TEXT, module),
            ]);
            assert!(says(&words, "g:File"), "{module}");
            assert!(says(&words, "n:File"), "{module}");
        }
        let quoted = words(&[
            (ANY_MODULE, ""),
            (TEXT, "node:vm"),
            (TEXT, "return import(flag ? 'node:os' : name)"),
        ]);
        assert!(says(&quoted, "i:os"));
        let from_a_text = words(&[
            (ANY_MODULE, ""),
            (TEXT, "node:vm"),
            (TEXT, "new File(import(name))"),
        ]);
        assert!(says(&from_a_text, "g:File"));
    }

    #[test]
    fn a_worker_that_is_made_runs_text() {
        let text = (TEXT, "new File([], 'x')");
        for made in [(CALL, "Worker"), (ALL_OF, "Worker")] {
            assert!(says(&words(&[(PATH, "Worker"), made, text]), "g:File"));
        }
        assert!(!says(&words(&[(PATH, "Worker"), text]), "g:File"));
    }

    fn kept_words(uses: &[(u32, &str)], kept: &[&str]) -> Vec<Vec<u8>> {
        let mut words = Words::default();
        for &(kind, name) in uses {
            words.note(kind, name.as_bytes());
        }
        words.keep(kept.iter().map(|word| word.as_bytes().to_vec()).collect());
        words.finish().unwrap().words
    }

    #[test]
    fn what_is_kept_has_what_follows_from_it() {
        let mut words = Words::default();
        words.add(b"q:", b"WebSocket");
        words.keep(vec![b"i:http".to_vec()]);
        let words = words.finish().unwrap().words;
        assert!(words.contains(&b"n:WebSocket".to_vec()));
        let words = kept_words(&[(TEXT, "new File([], 'x')")], &["i:vm"]);
        assert!(words.contains(&b"g:File".to_vec()));
        for global in ["g:Worker", "g:Function"] {
            let words = kept_words(&[(TEXT, "new File([], 'x')")], &[global]);
            assert!(words.contains(&b"g:File".to_vec()), "{global}");
        }
        let words = kept_words(&[(TEXT, "message")], &["p:process.on"]);
        assert!(words.contains(&b"p:process.channel".to_vec()));
    }

    #[test]
    fn an_option_that_connects_brings_its_client() {
        let words = |argv: &[u8]| {
            let mut words = Words::default();
            let argv: Vec<_> = argv.split(|byte| *byte == b' ').map(<[u8]>::to_vec).collect();
            words.add_run_options(&argv);
            words.finish().unwrap().words
        };
        let fetch = b"g:fetch".to_vec();
        assert!(words(b"--fetch-preconnect=http://a").contains(&fetch));
        for argv in [&b"--define A=1"[..], b"-d A=1", b"--drop=console"] {
            assert!(!words(argv).contains(&b"build:transpiler".to_vec()));
        }
        assert!(words(b"--experimental-http2-fetch").contains(&b"q:http2".to_vec()));
        let smol = words(b"--smol");
        assert!(smol.contains(&b"build:options".to_vec()) && !smol.contains(&fetch));
    }

    #[test]
    fn a_socket_that_is_upgraded_needs_tls_whatever_its_options_say() {
        let has_tls = |code: &[u8]| {
            let mut words = Words::default();
            words.add_names(code);
            words.finish().unwrap().words.contains(&b"q:tls".to_vec())
        };
        assert!(has_tls(b"socket.upgradeTLS({ ...options })"));
        assert!(!has_tls(b"socket.upgrade({ ...options })"));
    }

    #[test]
    fn a_parent_that_hears_its_children_reads_handles() {
        let reads = |kind: u32, path: &[u8], key: &[u8]| {
            let mut words = Words::default();
            words.add_short_names(KEY, key);
            words.note(kind, path);
            words.finish().unwrap().words.contains(&[b"p:", TAKES_HANDLES].concat())
        };
        assert!(reads(PATH, b"Bun.spawn", b"ipc"));
        assert!(reads(ALL_OF, b"Bun", b"ipc"));
        assert!(!reads(PATH, b"Bun.spawn", b"cmd"));
        assert!(!reads(PATH, b"Bun.spawnSync", b"ipc"));
        let gives_reason = |paths: &[&[u8]]| {
            let mut words = Words::default();
            words.add_short_names(KEY, b"ipc");
            paths.iter().for_each(|path| words.note(PATH, path));
            words.finish().unwrap().words.contains(&HANDLES_OF_CHILDREN.to_vec())
        };
        assert!(gives_reason(&[b"Bun.spawn"]));
        assert!(!gives_reason(&[b"Bun.spawn", b"process.send"]));
    }

    #[test]
    fn a_short_member_counts_in_every_spelling() {
        assert!(says(&words(&[(PATH, "Bun.s3")]), "q:s3"));
        assert!(says(&words(&[(PATH, "Bun.s3.list")]), "q:s3"));
        assert!(!says(&words(&[(PATH, "Bun.serve")]), "q:serve"));
    }

    #[test]
    fn a_transpiler_brings_what_the_text_of_a_macro_names() {
        for used in ["Bun.Transpiler", "Bun.plugin"] {
            assert!(says(&words(&[(PATH, used)]), "p:Bun.registerMacro"), "{used}");
        }
        assert!(!says(&words(&[(PATH, "Bun.serve")]), "p:Bun.registerMacro"));
    }

    #[test]
    fn a_program_that_resolves_addresses_has_a_word_for_it() {
        let word = "p:import.meta.resolve";
        for used in [(PATH, "import.meta.resolve"), (CALL, "import.meta.resolveSync"), (ALL_OF, "import.meta")] {
            assert!(says(&words(&[used]), word), "{used:?}");
        }
        assert!(says(&words(&[(MODULE, "file://b\u{fc}cher.example/x")]), word));
        assert!(!says(&words(&[(PATH, "import.meta"), (PATH, "import.meta.dir"), (MODULE, "node:fs")]), word));
    }

    #[test]
    fn what_needs_the_command_line_is_told() {
        let of = |uses: &[(u32, &str)]| needs(uses).of_command_line;
        let code = (TEXT, "return Bun.build");
        for uses in [
            &[(PATH, "Bun.build")][..],
            &[(CALL, "Bun.build")],
            &[(RUNS_TEXT, "Function"), code],
        ] {
            assert_eq!(of(uses).as_deref(), Some("Bun.build"));
        }
        for module in ["bun:test", "bun:test/vitest", "node:test", "bun:internal-for-testing"] {
            assert_eq!(of(&[(MODULE, module)]).as_deref(), Some(module));
        }
        for one in [
            (PATH, "Bun.buildings"),
            (TEXT, "bun:test"),
            (MODULE, "node:tty"),
            code,
            (ALL_OF, "Bun"),
        ] {
            assert_eq!(of(&[one]), None, "{}", one.1);
        }
    }

    #[test]
    fn whoever_opens_the_channel_can_get_a_message() {
        let (channel, send) = ("p:process.channel", "p:process.send");
        let uses = |path: &'static str| words(&[(PATH, path)]);
        for path in ["process.channel", "process.connected", "process.disconnect"] {
            assert!(says(&uses(path), send), "{path}");
        }
        assert!(!says(&uses("process.on"), send));
        let listens = words(&[(PATH, "process.on"), (TEXT, "message")]);
        assert!(says(&listens, channel) && says(&listens, send));
        let handles = "p:process.channel.handle";
        for path in ["process.channel", "process.connected", "process.disconnect", "process.send"] {
            assert!(says(&uses(path), handles), "{path}");
        }
        assert!(says(&listens, handles) && !says(&uses("process.on"), handles));
        let any_event = words(&[(PATH, "process.on"), (PATH, "process.anyEvent")]);
        assert!(says(&any_event, send) && says(&any_event, handles));
    }

    #[test]
    fn a_short_name_counts_only_where_no_minifier_puts_it() {
        let of = |code: &str, uses: &[(u32, &str)]| {
            let mut words = Words::default();
            words.add_names(code.as_bytes());
            for &(kind, name) in uses {
                words.note(kind, name.as_bytes());
                words.add_short_names(kind, name.as_bytes());
            }
            let words = words.finish().unwrap().words;
            let text = |word: Vec<u8>| String::from_utf8(word).unwrap();
            words.into_iter().map(text).collect::<Vec<_>>()
        };
        assert!(!says(&of("function h2(s3){return s3}", &[]), "q:h2"));
        assert!(!says(&of("function h2(s3){return s3}", &[]), "q:s3"));
        assert!(says(&of("function h2(s3){return s3}", &[]), "w:h2"));
        assert!(says(&of("var s3=1;a.s3", &[]), "q:s3"));
        assert!(says(&of("var a=b?.tls", &[]), "q:tls"));
        assert!(says(&of("a", &[(TEXT, "h2")]), "q:h2"));
        assert!(says(&of("a", &[(TEXT, "s3://bucket/x")]), "q:s3"));
        assert!(says(&of("a", &[(TEXT, "S3://bucket/x")]), "q:s3"));
        assert!(!says(&of("a", &[(TEXT, "the S3 of a bucket")]), "q:s3"));
        assert!(says(&of("a", &[(KEY, "tls")]), "q:tls"));
        assert!(says(&of("function http2(){}", &[]), "q:http2"));
    }

    #[test]
    fn a_listener_with_a_handle_brings_its_word() {
        let word = "p:process.channel.handle";
        assert!(says(&words(&[(PATH, "process.channel.handle")]), word));
        assert!(says(&words(&[(ALL_OF, "process")]), word));
        assert!(says(&words(&[(ALL_OF, "")]), word));
        assert!(!says(&words(&[(ALL_OF, "Bun")]), word));
        assert!(include_str!("conditions.txt").contains(word));
    }

    #[test]
    fn a_text_does_not_bring_the_test_runner() {
        const ANY_IMPORT: (u32, &str) = (4, "");
        let found = words(&[ANY_IMPORT, (TEXT, "bun:test"), (TEXT, "bun:ffi"), (KEY, "bun:test")]);
        assert!(!says(&found, "i:bun:test") && says(&found, "i:bun:ffi"));
    }

    #[test]
    fn a_name_that_may_be_bun_brings_the_object() {
        const ANY_MODULE: (u32, &str) = (3, "");
        assert!(says(&words(&[(2, "bun")]), "g:Bun"));
        assert!(says(&words(&[ANY_MODULE, (TEXT, "bun")]), "g:Bun"));
        assert!(says(&words(&[ANY_MODULE, (KEY, "bun")]), "g:Bun"));
        assert!(!says(&words(&[ANY_MODULE, (TEXT, "bun")]), "p:Bun.*"));
        assert!(!says(&words(&[(TEXT, "bun")]), "g:Bun"));
    }

    #[test]
    fn a_warning_that_the_program_emits_is_one() {
        let emits = (PATH, "process.emit");
        assert!(says(&words(&[emits, (TEXT, "warning")]), "p:process.emitWarning"));
        assert!(!says(&words(&[emits, (TEXT, "exit")]), "p:process.emitWarning"));
        assert!(!says(&words(&[(TEXT, "warning")]), "p:process.emitWarning"));
    }

    #[test]
    fn an_import_of_a_database_brings_what_opens_it() {
        let import = words(&[(KEY, "with"), (KEY, "type"), (TEXT, "sqlite")]);
        assert!(says(&import, "i:bun:sqlite") && says(&import, "build:texts"));
        assert!(!says(&words(&[(KEY, "type"), (TEXT, "sqlite")]), "build:texts"));
        assert!(!says(&words(&[(KEY, "with"), (KEY, "type"), (TEXT, "json")]), "build:texts"));
    }

    #[test]
    fn a_key_of_an_object_is_a_name_like_a_text() {
        let channel = "p:process.channel";
        let (on, any_event) = ((PATH, "process.on"), (PATH, "process.anyEvent"));
        assert!(says(&words(&[on, any_event, (KEY, "message")]), channel));
        assert!(says(&words(&[on, any_event]), channel));
        assert!(!says(&words(&[on, (KEY, "message")]), channel));
        assert!(!says(&words(&[(KEY, "message")]), channel));
        let any = (ANY_IMPORT, "");
        assert!(says(&words(&[any, (KEY, "node:os")]), "i:os"));
        assert!(says(&words(&[any, (TEXT, r#"["node:os"]"#)]), "i:os"));
        assert!(!says(&words(&[(KEY, "node:os")]), "i:os"));
        assert!(!says(&words(&[any, (KEY, "os")]), "i:os"));
        assert!(says(&words(&[any, (KEY, "./a.node")]), "p:process.dlopen"));
    }

    #[test]
    fn code_in_a_text_listens_for_messages_of_the_parent() {
        let code = (TEXT, "process.on('message', f)");
        let channel = "p:process.channel";
        assert!(says(&words(&[(RUNS_TEXT, "eval"), code]), channel));
        assert!(!says(&words(&[(CALL, "process.on"), code]), channel));
        let other = (TEXT, "process.on('exit', f)");
        assert!(!says(&words(&[(RUNS_TEXT, "eval"), other]), channel));
    }

    #[test]
    fn each_global_is_told_once_in_an_order_that_the_uses_do_not_give() {
        let uses = [(PATH, "b"), (PATH, "a"), (CALL, "b"), (PATH, "a")];
        assert_eq!(words(&uses)[..3], ["g:a", "g:b", "n:b"]);
    }

    #[test]
    fn text_that_runs_without_a_name_for_it_counts_as_function() {
        for how in ["eval", "the constructor of a function"] {
            let words = words(&[(RUNS_TEXT, how)]);
            assert!(says(&words, "g:Function"), "{how}");
        }
        assert!(!says(&words(&[(PATH, "Worker")]), "g:Function"));
    }

    #[test]
    fn the_name_of_an_add_on_loads_one() {
        for uses in [
            &[(MODULE, "./plugin.node")][..],
            &[(RUNS_TEXT, "eval"), (TEXT, "./plugin.node")],
            &[(ANY_MODULE, ""), (TEXT, "./plugin.node")],
        ] {
            assert!(says(&words(uses), "p:process.dlopen"), "{uses:?}");
        }
        for uses in [&[(MODULE, "./node.js")][..], &[(TEXT, "./plugin.node")]] {
            assert!(!says(&words(uses), "p:process.dlopen"), "{uses:?}");
        }
    }

    #[test]
    fn code_in_a_text_names_modules_where_it_loads_them() {
        let texts = [
            (TEXT, "require('bun:sqlite').Database"),
            (TEXT, "await import(\"node:fs/promises\")"),
            (TEXT, "require(`string_decoder`)"),
            (TEXT, "node:os"),
        ];
        let with = |runs| words(&[&[runs], &texts[..]].concat());
        let evaluated = with((RUNS_TEXT, "eval"));
        for word in ["i:bun:sqlite", "i:fs/promises", "i:string_decoder"] {
            assert!(says(&evaluated, word), "{word}");
        }
        assert!(!says(&evaluated, "i:os"));
        let made = with((CALL, "Function"));
        assert!(says(&made, "i:fs/promises"));
        assert!(!says(&made, "i:string_decoder"));
        let computed = words(&[
            (PATH, "Function"),
            (TEXT, "return import(name) ?? load('bun:sqlite')"),
            (TEXT, "node:os"),
        ]);
        assert!(says(&computed, "i:os"));
        assert!(says(&computed, "i:bun:sqlite"));
        assert!(says(&computed, "build:computed"));
        assert!(!says(&evaluated, "build:computed"));
        assert!(says(&evaluated, "g:RegExp"));
        assert!(!says(&words(&texts), "g:RegExp"));
    }

    #[test]
    fn code_in_a_text_names_globals_and_their_members() {
        let words = words(&[
            (RUNS_TEXT, "eval"),
            (TEXT, "return new WebSocket(Bun.env.URL)"),
            (TEXT, "the fetch failed"),
        ]);
        for word in ["g:WebSocket", "n:WebSocket", "g:Bun", "p:Bun.env"] {
            assert!(says(&words, word), "{word}");
        }
        assert!(!says(&words, "g:fetch"));
        assert!(!says(&words, "p:Bun.fetch"));
    }

    #[test]
    fn a_piece_of_code_with_a_bare_object_lets_every_name_be_a_member() {
        let words = words(&[(PATH, "Function"), (TEXT, "return Bun"), (TEXT, ".serve(")]);
        assert!(says(&words, "p:Bun.serve"));
        assert!(!says(&words, "p:process.serve"));
    }

    #[test]
    fn a_global_counts_as_the_native_one_unless_only_its_constants_are_read() {
        let constant = [(PATH, "WebSocket"), (PATH, "WebSocket.OPEN")];
        assert_eq!(words(&constant), ["g:WebSocket"]);
        let handed_on = [&constant[..], &[(ALL_OF, "WebSocket.OPEN")]].concat();
        assert_eq!(words(&handed_on), ["g:WebSocket"]);
        for made in [
            (CALL, "WebSocket"),
            (ALL_OF, "WebSocket"),
            (PATH, "WebSocket.prototype"),
        ] {
            assert_eq!(
                words(&[&constant[..], &[made]].concat()),
                ["g:WebSocket", "n:WebSocket"]
            );
        }
        assert!(says(&words(&[(ALL_OF, "")]), "n:*"));
        assert!(!says(&words(&[(ALL_OF, "Bun")]), "n:*"));
    }

    #[test]
    fn a_listener_for_messages_opens_the_channel_to_the_parent() {
        let listens = |event| {
            let words = words(&[(CALL, "process.on"), (TEXT, event)]);
            says(&words, "p:process.channel")
        };
        assert!(listens("message"));
        assert!(listens("disconnect"));
        assert!(!listens("exit"));
    }

    #[test]
    fn the_global_object_counts_by_the_names_in_the_text_of_the_program() {
        let mut words = Words::default();
        words.add(b"q:", b"global");
        assert_eq!(
            words.finish().unwrap().words,
            [&b"q:global"[..], b"g:global"]
        );
    }

    #[test]
    fn options_that_nobody_can_read_are_told_and_bring_what_they_can_ask_for() {
        let with = needs(&[(CALL, "Bun.serve"), (9, "Bun.serve")]);
        let without = needs(&[(CALL, "Bun.serve")]);
        assert_eq!(with.unread_options, [Box::from(&b"Bun.serve"[..])]);
        let brought = |parts: &[&str]| -> Vec<Vec<u8>> {
            let words = parts.iter().flat_map(|part| [format!("build:for-options:q:{part}"), format!("q:{part}")]);
            words.map(String::into_bytes).collect()
        };
        let of_server = brought(&["tls", "http2", "http3", "perMessageDeflate"]);
        assert_eq!(with.words, [without.words, of_server].concat());
        let listens = needs(&[(CALL, "Bun.listen"), (9, "Bun.listen")]);
        let without = needs(&[(CALL, "Bun.listen")]);
        assert_eq!(listens.words, [without.words, brought(&["tls"])].concat());
    }

    #[test]
    fn a_program_that_names_tls_has_it_for_itself() {
        let mut words = Words::default();
        words.add(b"q:", b"tls");
        words.note(9, b"Bun.serve");
        let words = words.finish().unwrap().words;
        assert!(!words.contains(&b"build:for-options:q:tls".to_vec()));
    }

    #[test]
    fn the_websocket_of_node_http_is_the_native_one() {
        let has_native = |name: &[u8]| {
            let mut words = Words::default();
            words.note(MODULE, b"node:http");
            words.add(b"q:", name);
            words
                .finish()
                .unwrap()
                .words
                .contains(&b"n:WebSocket".to_vec())
        };
        assert!(has_native(b"WebSocket"));
        assert!(!has_native(b"createServer"));
    }

    #[test]
    fn the_beginning_of_a_name_makes_every_name_that_begins_with_it() {
        let made = |texts: &[&str], name: &str| {
            let uses: Vec<_> = texts.iter().map(|&text| (TEXT, text)).collect();
            let words = needs(&uses).words;
            let words: Vec<_> = words.iter().map(|word| &word[..]).collect();
            Parts::of(&words).can_make(name.as_bytes())
        };
        for (texts, name) in [
            (&["readUInt", "BE"][..], "readUInt16BE"),
            (&["read"], "readInt8"),
            (&["toLocale"], "toLocaleDateString"),
            (&["get", "Hours"], "getHours"),
            (&["get", "UTC", "Hours"], "getUTCHours"),
        ] {
            assert!(made(texts, name), "{name} of {texts:?}");
        }
        for (texts, name) in [
            (&["BE"][..], "readUInt16BE"),
            (&["get"], "getHours"),
            (&["Hours"], "getHours"),
            (&["getHo", "x"], "setHours"),
            (&["getHours"], "getHours"),
            (&["to"], "toString"),
            (&["read the "], "readInt8"),
        ] {
            assert!(!made(texts, name), "{name} of {texts:?}");
        }
    }

    #[test]
    fn a_text_that_is_loaded_as_a_module_needs_the_transpiler() {
        let needs = |uses: &[(u32, &str)], names: &[&str]| {
            let mut words = Words::default();
            for &(kind, name) in uses {
                words.note(kind, name.as_bytes());
            }
            for name in names {
                words.add(b"q:", name.as_bytes());
            }
            let words = words.finish().unwrap().words;
            words.contains(&b"build:transpiler".to_vec())
        };
        let url = &["createObjectURL"][..];
        assert!(needs(&[(CALL, "Worker")], url));
        assert!(needs(&[(ANY_IMPORT, "")], url));
        assert!(needs(&[(MODULE, "node:worker_threads")], &["eval"]));
        assert!(needs(
            &[(TEXT, "data:text/javascript,export default 1")],
            &[]
        ));
        assert!(!needs(
            &[(CALL, "Worker"), (TEXT, "data:text/css,a{}")],
            &[]
        ));
        assert!(!needs(&[(PATH, "Worker")], url));
        assert!(!needs(&[(TEXT, "data:")], &["eval"]));
    }

    #[test]
    fn the_code_of_a_url_that_is_loaded_as_a_module_counts() {
        let version = "p:Bun.version";
        let code = "data:text/javascript,export default Bun.version";
        assert!(says(&words(&[(ANY_IMPORT, ""), (TEXT, code)]), version));
        let style = "data:text/css,Bun.version";
        assert!(!says(&words(&[(ANY_IMPORT, ""), (TEXT, style)]), version));
        let mut made = Words::default();
        made.note(ANY_IMPORT, b"");
        made.note(TEXT, b"export default Bun.version");
        made.add(b"q:", b"createObjectURL");
        let made = made.finish().unwrap().words;
        assert!(made.contains(&version.as_bytes().to_vec()));
    }

    #[test]
    fn a_text_counts_only_where_code_is_made_from_text() {
        let words = words(&[(MODULE, "node:fs"), (TEXT, "bun:sqlite")]);
        assert_eq!(words, ["i:fs"]);
    }

    #[test]
    fn a_call_is_a_use_of_its_name() {
        let words = words(&[(CALL, "Bun.serve")]);
        assert!(says(&words, "p:Bun.serve"));
    }

    #[test]
    fn a_text_counts_where_the_reader_sees_that_text_is_run() {
        let words = words(&[
            (RUNS_TEXT, "the constructor of a function"),
            (TEXT, "fetch"),
        ]);
        assert!(says(&words, "g:fetch"));
        assert!(!says(&words, "g:the"));
    }

    fn languages_of(uses: &[(u32, &str)], names: &[&str]) -> Vec<String> {
        let mut words = Words::default();
        for &(kind, name) in uses {
            words.note(kind, name.as_bytes());
        }
        for name in names {
            words.add(b"q:", name.as_bytes());
        }
        let words = words.finish().unwrap().words;
        let words = words.into_iter().map(|word| String::from_utf8(word).unwrap());
        let mut words: Vec<_> = words.filter(|word| word.starts_with("locale:")).collect();
        words.sort();
        words.dedup();
        words
    }

    #[test]
    fn languages_are_asked_for_by_a_tag_and_not_by_english() {
        let asks = |tag| needs(&[(LOCALE, tag)]).asks_for_languages();
        assert!(asks("de-DE") && asks("en-GB") && asks(""));
        assert!(!asks("en-US") && !asks("en"));
        assert!(!needs(&[(PATH, "console.log")]).asks_for_languages());
    }

    #[test]
    fn a_tag_names_its_language_and_those_that_come_with_it() {
        for (tag, expected) in [
            ("de-DE", &["locale:any", "locale:de"][..]),
            ("DE", &["locale:any", "locale:de"]),
            ("de-u-co-phonebk", &["locale:any", "locale:de"]),
            ("zh-Hant-TW", &["locale:any", "locale:zh"]),
            ("yue", &["locale:any", "locale:yue", "locale:zh"]),
            ("hi", &["locale:any", "locale:en", "locale:hi"]),
            ("nn-NO", &["locale:any", "locale:nb", "locale:nn", "locale:no"]),
            ("iw-IL", &["locale:any", "locale:he", "locale:iw"]),
            ("tl", &["locale:any", "locale:fil", "locale:tl"]),
            ("und", &["locale:any", "locale:und"]),
            ("en-GB", &["locale:any", "locale:en"]),
            ("en-US-u-ca-buddhist", &["locale:any", "locale:en"]),
            ("en-u-nu-thai", &["locale:any", "locale:en"]),
            ("en", &[]),
            ("en-US", &[]),
            ("en-us", &[]),
            ("eng", &[]),
            ("", &["locale:*", "locale:any"]),
            ("x-mine", &[]),
            ("12", &[]),
        ] {
            assert_eq!(languages_of(&[(LOCALE, tag)], &[]), expected, "{tag:?}");
        }
    }

    #[test]
    fn a_program_that_names_no_language_has_no_word_for_one() {
        let uses = [(PATH, "Intl"), (CALL, "Intl.NumberFormat"), (TEXT, "de-DE")];
        assert!(languages_of(&uses, &["Intl", "NumberFormat", "toLocaleString"]).is_empty());
    }

    #[test]
    fn code_in_a_text_can_ask_for_any_language() {
        let code = (TEXT, "return x.toLocaleDateString(l)");
        let any = ["locale:*", "locale:any"];
        assert_eq!(languages_of(&[(RUNS_TEXT, "eval"), code], &[]), any);
        assert_eq!(languages_of(&[(MODULE, "node:vm"), (TEXT, "Intl")], &[]), any);
        assert!(languages_of(&[(MODULE, "node:fs"), code], &[]).is_empty());
        assert!(languages_of(&[(RUNS_TEXT, "eval"), (TEXT, "return 1")], &[]).is_empty());
    }

    #[test]
    fn some_options_need_icu_in_english() {
        let english = ["locale:any", "locale:en"];
        for names in [
            &["calendar", "toLocaleDateString"][..],
            &["numberingSystem", "Intl"],
            &["roundingIncrement", "toLocaleString"],
            &["shortGeneric", "Intl"],
            &["longGeneric", "toLocaleTimeString"],
            &["Segmenter", "word", "Intl"],
        ] {
            assert_eq!(languages_of(&[], names), english, "{names:?}");
        }
        let collations = ["supportedValuesOf", "collation", "Intl"];
        assert_eq!(languages_of(&[], &collations), ["locale:*", "locale:any"]);
        for names in [
            &["calendar"][..],
            &["toLocaleString", "toLocaleDateString"],
            &["Segmenter", "Intl"],
            &["word", "Intl"],
        ] {
            assert!(languages_of(&[], names).is_empty(), "{names:?}");
        }
    }

    #[test]
    fn a_program_that_holds_intl_names_all_its_parts() {
        for uses in [(ALL_OF, "Intl"), (ALL_OF, "")] {
            let words = words(&[uses]);
            for word in ["q:Collator", "q:Segmenter", "q:DisplayNames"] {
                assert!(says(&words, word), "{word}");
            }
        }
        assert!(!says(&words(&[(PATH, "Intl")]), "q:Collator"));
    }

    #[test]
    fn the_build_tells_of_a_program_that_asks_for_any_language() {
        let needs = |tag: &str, kept: &[&str]| {
            let mut words = Words::default();
            words.note(LOCALE, tag.as_bytes());
            words.note_place(LOCALE, tag.as_bytes(), b"app.js", 7);
            words.keep(kept.iter().map(|word| word.as_bytes().to_vec()).collect());
            words.finish().unwrap().language_from_program
        };
        assert_eq!(needs("", &[]).as_deref(), Some("app.js:7"));
        assert_eq!(needs("", &["locale:*"]), None);
        assert_eq!(needs("de", &[]), None);
        assert_eq!(needs("de", &["locale:*"]), None);
    }

    #[test]
    fn a_program_that_needs_the_command_line_asks_for_no_language_by_that() {
        for used in [(CALL, "Bun.build"), (PATH, "Bun.jest"), (MODULE, "bun:test")] {
            let needs = needs(&[used]);
            assert!(needs.of_command_line.is_some(), "{used:?}");
            assert!(!needs.asks_for_languages(), "{used:?}");
            assert!(!languages_of(&[used, (LOCALE, "de")], &[]).is_empty(), "{used:?}");
        }
    }

    #[test]
    fn what_the_reader_does_not_follow_keeps_everything() {
        let mut words = Words::default();
        words.note(EVERYTHING, b"the first");
        words.keep_all("the second".into());
        assert_eq!(words.finish(), Err("the first".into()));
    }
}
