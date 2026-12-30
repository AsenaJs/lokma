//! What lets a part of the runtime stay: `scripts/build/lokma/cut-rules.ts` works it out for every program, and says there
//! what the nodes and the words are.

use std::collections::BTreeSet;

use crate::placement::TEXT_IN_ROW;
use crate::tables::Stream;
use crate::words::Parts;
use crate::{Error, Tables};
use bun_sort::{SharedSort as _, SortByNumber as _};

/// The bits of a section, as `SectionFlag` in `scripts/build/lokma/cut-rules.ts` has them.
pub(crate) mod flag {
    /// Every program has it.
    pub(crate) const ROOT: u8 = 1;
    /// Its references let nothing stay by themselves, only the rules do.
    pub(crate) const EXPLICIT: u8 = 2;
    /// A reference from it to what is left out becomes zero.
    pub(crate) const ZEROED: u8 = 4;
    /// What stands in its place does nothing. `silentFunctions` in `scripts/build/lokma/cut-rules.ts` has them all.
    pub(crate) const SILENT: u8 = 16;
    /// It never reads the data that it refers to and that is left out.
    pub(crate) const READS_NO_LEFT_OUT_DATA: u8 = 32;
}

/// Lists of numbers, one for each node.
#[derive(Debug, Default)]
struct Lists {
    starts: Vec<u32>,
    numbers: Vec<u32>,
}

impl Lists {
    fn of(&self, node: usize) -> &[u32] {
        &self.numbers[self.starts[node] as usize..self.starts[node + 1] as usize]
    }

    /// The nodes that have `number` in their list.
    fn having(&self, number: u32) -> Vec<usize> {
        (0..self.starts.len() - 1)
            .filter(|&node| self.of(node).contains(&number))
            .collect()
    }

    /// Sorts `pairs` of a node and a number of it into lists.
    fn from_pairs(count: usize, pairs: &[(u32, u32)]) -> Self {
        let mut starts = vec![0; count + 1];
        for &(node, _) in pairs {
            starts[node as usize + 1] += 1;
        }
        for node in 0..count {
            starts[node + 1] += starts[node];
        }
        let mut next = starts.clone();
        let mut numbers = vec![0; pairs.len()];
        for &(node, number) in pairs {
            let at = &mut next[node as usize];
            numbers[*at as usize] = number;
            *at += 1;
        }
        Self { starts, numbers }
    }
}

#[derive(Debug)]
struct Condition {
    holder: u32,
    target: u32,
}

/// A piece of a built-in module that can go alone.
#[derive(Debug)]
struct Piece {
    node: usize,
    text: Box<[u8]>,
    members: Vec<(usize, Box<[u8]>)>,
    separator: Box<[u8]>,
    end: Box<[u8]>,
    /// The names in a call of `hideFromStack`, each with the pieces that declare it. The last one is `hideFromStack`.
    hidden: Vec<(Box<[u8]>, Vec<u32>)>,
}

/// A built-in module or function, and the row that has its text.
#[derive(Debug)]
pub(crate) struct Builtin {
    pub(crate) is_module: bool,
    pub(crate) name: Box<[u8]>,
    pub(crate) node: usize,
    /// The section of the table, and the number of the row in it.
    pub(crate) table: usize,
    pub(crate) row: usize,
    open: Box<[u8]>,
    close: Box<[u8]>,
    pieces: Vec<Piece>,
}

/// The name under which a module exports the member with this text. None for one without a name in the text, and for the
/// mark of a module that was ESM, which others look for in every module.
fn name_of_export(member: &[u8]) -> Option<&[u8]> {
    let member = [&b"async "[..], b"get ", b"set ", b"*"]
        .iter()
        .fold(member, |rest, word| {
            rest.strip_prefix(*word).unwrap_or(rest)
        });
    let is_name = |byte: &&u8| byte.is_ascii_alphanumeric() || matches!(byte, b'_' | b'$');
    let (name, behind) = member.split_at(member.iter().take_while(is_name).count());
    let ends = matches!(behind.first(), None | Some(b':' | b'('));
    (ends && !name.is_empty() && name != b"__esModule").then_some(name)
}

/// The `length` of a function whose text goes on with `behind`, from the parenthesis of its parameters on: how many of
/// them stand before the first one with a value of its own, or that takes the rest.
fn length_of_function(behind: &[u8]) -> usize {
    let (mut length, mut depth, mut is_open, mut quote) = (0, 0, false, None);
    let mut bytes = behind.iter().skip(1);
    while let Some(&byte) = bytes.next() {
        match (quote, byte) {
            (Some(_), b'\\') => _ = bytes.next(),
            (Some(mark), _) => quote = (byte != mark).then_some(mark),
            (None, b'"' | b'\'' | b'`') => quote = Some(byte),
            (None, b',') if depth == 0 => {
                length += usize::from(is_open);
                is_open = false;
            }
            (None, b'=' | b'.') if depth == 0 => return length,
            (None, b')' | b']' | b'}') if depth == 0 => break,
            (None, b'(' | b'[' | b'{') => (depth, is_open) = (depth + 1, true),
            (None, b')' | b']' | b'}') => depth -= 1,
            (None, _) => is_open |= !byte.is_ascii_whitespace(),
        }
    }
    length + usize::from(is_open)
}

/// The beginning of a method, a getter or a setter of a class as in its text, with as many parameters as its `length` says,
/// and its name. An `async` one stays that: it rejects, and prints itself, as the whole one does.
fn head_of_method(member: &[u8]) -> Option<(Vec<u8>, &[u8])> {
    let (mut head, mut rest) = (Vec::new(), member);
    for word in [
        &b"static "[..],
        b"async ",
        b"async*",
        b"*",
        b"get ",
        b"set ",
    ] {
        if let Some(behind) = rest.strip_prefix(word) {
            head.extend_from_slice(word);
            rest = behind;
        }
    }
    let name = name_of_export(rest)?;
    head.extend_from_slice(name);
    let length = match rest.get(name.len()) {
        Some(b'(') => length_of_function(&rest[name.len()..]),
        _ => 0,
    };
    let is_setter = head.windows(4).any(|word| word == b"set ");
    let parameters: Vec<String> = match is_setter && length == 0 {
        true => vec!["_0=0".to_owned()],
        false => (0..length).map(|index| format!("_{index}")).collect(),
    };
    head.extend_from_slice(format!("({})", parameters.join(",")).as_bytes());
    Some((head, name))
}

/// What `hideFromStack` of `internal:shared` does.
const HIDES_FROM_STACK: &[u8] = b"function $hideFromStack(...all){for(const one of all)Object.defineProperty(one,\"name\",{value:\"::bunternal::\"})}\n";

impl Builtin {
    /// The text with the pieces and the members that stay. An export that is left out throws an error with its name when it is
    /// read, and a method of a class when it is called: a program or native code can take one by a name that the build does
    /// not see. Functions that hide from a stack do so without the module that hides them for the whole runtime.
    fn text(&self, lives: &[bool]) -> Vec<u8> {
        let mut text = self.open.to_vec();
        let mut has_missing_export = false;
        let mut has_missing_method = false;
        let mut hides_alone = false;
        for piece in &self.pieces {
            if let Some(((_, declaring), names)) = piece.hidden.split_last() {
                let is_there = |nodes: &[u32]| nodes.iter().any(|&node| lives[node as usize]);
                let names: Vec<&[u8]> = names
                    .iter()
                    .filter(|(_, declaring)| declaring.is_empty() || is_there(declaring))
                    .map(|(name, _)| &name[..])
                    .collect();
                if !names.is_empty() {
                    let has_helper = is_there(declaring);
                    hides_alone |= !has_helper;
                    text.extend_from_slice(match has_helper {
                        true => b"hideFromStack(",
                        false => b"$hideFromStack(",
                    });
                    text.extend_from_slice(&names.join(&b","[..]));
                    text.extend_from_slice(b");\n");
                }
                continue;
            }
            if !lives[piece.node] {
                continue;
            }
            text.extend_from_slice(&piece.text);
            let holds_exports = self.is_module && *piece.separator == *b",";
            let mut is_first = true;
            for (node, member) in &piece.members {
                let stub = match lives[*node] {
                    true => None,
                    false if holds_exports => match name_of_export(member) {
                        Some(name) => Some(([b"get ", name, b"()"].concat(), name)),
                        None => continue,
                    },
                    false => match head_of_method(member) {
                        Some(stub) => Some(stub),
                        None => continue,
                    },
                };
                if !is_first {
                    text.extend_from_slice(&piece.separator);
                }
                is_first = false;
                let Some((head, name)) = stub else {
                    text.extend_from_slice(member);
                    continue;
                };
                let function = match holds_exports {
                    true => {
                        has_missing_export = true;
                        &b"$leftOut"[..]
                    }
                    false => {
                        has_missing_method = true;
                        b"$leftOutMethod"
                    }
                };
                for part in [&head, &b"{return "[..], function, b"(\"", name, b"\")}"] {
                    text.extend_from_slice(part);
                }
            }
            text.extend_from_slice(&piece.end);
            text.push(b'\n');
        }
        if hides_alone {
            text.extend_from_slice(HIDES_FROM_STACK);
        }
        if has_missing_export {
            text.extend_from_slice(b"function $leftOut(name){throw new TypeError(name+\" of ");
            text.extend_from_slice(&self.name);
            text.extend_from_slice(
                b" was left out of this executable. To keep it, build with --keep=x:",
            );
            text.extend_from_slice(&self.name);
            text.extend_from_slice(b":\"+name)}\n");
        }
        if has_missing_method {
            text.extend_from_slice(
                b"function $leftOutMethod(name){throw new TypeError(name+\" of ",
            );
            text.extend_from_slice(&self.name);
            text.extend_from_slice(
                b" was left out of this executable. To keep it, build with --keep=w:\"+name)}\n",
            );
        }
        text.extend_from_slice(&self.close);
        text
    }
}

/// The sections that stand in the place of what is left out (`src/quickjs/glue/cut.c`).
#[derive(Debug, Clone, Copy)]
pub(crate) struct Stubs {
    pub(crate) call: usize,
    pub(crate) throw: usize,
    pub(crate) nothing: usize,
    pub(crate) data: usize,
}

#[derive(Debug)]
pub struct Rules {
    words: Vec<Box<[u8]>>,
    flags: Vec<u8>,
    node_count: usize,
    edges: Lists,
    learned: Lists,
    conditions: Vec<Condition>,
    conditions_of_holder: Lists,
    conditions_of_word: Lists,
    /// Whether a node stays only when one of some words is known.
    is_guarded: Vec<bool>,
    guarded_by_word: Lists,
    /// For a guarded node, the word among those of its guard that an error names. By node, without those that no word keeps.
    words_to_keep: Vec<(u32, u32)>,
    /// By section, the name of a function that a program can name.
    names: Vec<(u32, Box<[u8]>)>,
    pub(crate) stubs: Stubs,
    /// The name of a removable feature, and the functions that do its work.
    features: Vec<(Box<[u8]>, Vec<u32>)>,
    has_bytecode: bool,
    pub(crate) builtins: Vec<Builtin>,
}

/// What stays in one program.
#[derive(Debug)]
pub struct Kept {
    pub(crate) lives: Vec<bool>,
    /// For each node that was reached, the one it was first reached from. A guard can keep such a node out.
    reasons: Vec<Option<u32>>,
    /// For each word of the rules, whether it is known.
    is_known: Vec<bool>,
    /// For each word, the node that brought it. The program brings those without one.
    sources: Vec<Option<u32>>,
    /// By the index of the built-in module in the rules.
    pub(crate) texts: Vec<(usize, Vec<u8>)>,
}

impl Kept {
    /// The node that let `node` stay first, a section or a further node of the rules. A root is its own reason.
    pub fn reason_of(&self, node: usize) -> usize {
        self.reasons[node].unwrap_or_default() as usize
    }

    /// The node that brought a word of [`Rules::words`]. The program itself brings those without one.
    pub fn source_of(&self, word: usize) -> Option<usize> {
        self.sources[word].map(|node| node as usize)
    }

    /// Whether the built-in module `name` can lack some of its exports.
    pub(crate) fn is_in_part(&self, rules: &Rules, name: &[u8]) -> bool {
        let mut modules = rules.builtins.iter().filter(|builtin| builtin.is_module);
        modules.any(|builtin| *builtin.name == *name && self.is_partial(rules, builtin))
    }

    /// Whether nobody takes the module as a whole, so that exports of it can be missing.
    pub(crate) fn is_partial(&self, rules: &Rules, builtin: &Builtin) -> bool {
        let all = [b"x:", &builtin.name[..], b":*"].concat();
        let mut words = rules.words.iter().zip(&self.is_known);
        words.any(|(word, is_known)| **word == *all && !is_known)
    }

    /// Whether a section, or a further node of the rules, stays.
    pub fn has_node(&self, node: usize) -> bool {
        self.lives[node]
    }
}

impl Rules {
    /// The built-in modules and functions that stay: the name that the engine compiles each one under, and its text.
    pub fn texts<'k>(&'k self, kept: &'k Kept) -> impl Iterator<Item = (&'k [u8], &'k [u8])> {
        kept.texts.iter().map(|(index, text)| {
            let builtin = &self.builtins[*index];
            let name = if builtin.is_module {
                &builtin.name[..]
            } else {
                b"native"
            };
            (name, &text[..])
        })
    }

    /// Whether the built-in modules of the runtime are bytecode. If not, it compiles their texts itself.
    pub fn has_bytecode(&self) -> bool {
        self.has_bytecode
    }

    /// The whole name of a built-in module that a program can write without its prefix: `node:fs` for `fs`.
    pub(crate) fn module_named(&self, name: &[u8]) -> Vec<u8> {
        let with_node = [b"node:", name].concat();
        let has = |name: &[u8]| {
            let mut modules = self.builtins.iter().filter(|builtin| builtin.is_module);
            modules.any(|builtin| *builtin.name == *name)
        };
        match has(name) && !has(&with_node) {
            true => name.to_vec(),
            false => with_node,
        }
    }

    /// The names of the features of which no function stays.
    pub(crate) fn gone_features<'k>(&'k self, kept: &'k Kept) -> impl Iterator<Item = &'k [u8]> {
        let is_gone = |nodes: &[u32]| nodes.iter().all(|&node| !kept.has_node(node as usize));
        let features = self.features.iter();
        features
            .filter(move |(_, nodes)| is_gone(nodes))
            .map(|(name, _)| &name[..])
    }

    /// Whether the program can load no code but its own: it was cut without the transpiler.
    pub fn reads_no_code(&self, kept: &Kept) -> bool {
        self.gone_features(kept)
            .any(|name| name == b"RuntimeTranspiler")
    }

    /// The sections come first, then the further nodes.
    pub fn node_count(&self) -> usize {
        self.node_count
    }

    /// Every word that a condition of the rules has: those that a program can add are among them.
    pub fn words(&self) -> impl Iterator<Item = &[u8]> {
        self.words.iter().map(|word| &word[..])
    }

    /// Those of the words of a program that say something here, each once, and the parts of names (`w:read*`). A large program
    /// has a hundred times as many.
    pub fn known_of(&self, words: &[Vec<u8>]) -> Vec<Vec<u8>> {
        let mut known: BTreeSet<&[u8]> = self.words().collect();
        let mut parts = BTreeSet::new();
        let mut says_something = |word: &[u8]| {
            let name = word.strip_prefix(b"w:");
            let is_part = name.is_some_and(|name| name.starts_with(b"*") || name.ends_with(b"*"));
            known.remove(word) || is_part && parts.insert(word.to_vec())
        };
        let words = words.iter().filter(|word| says_something(word));
        words.cloned().collect()
    }
}

/// What would have let a node stay that is left out.
#[derive(Debug, PartialEq, Eq)]
pub enum Missing<'a> {
    /// Something that stays refers to it, but a line of `conditions.txt` asks for one of these words.
    Guard(Vec<&'a [u8]>),
    /// It would stay with one of these words: names of rows in tables, of exports, of tasks.
    Words(Vec<&'a [u8]>),
    /// Nothing leads to it from what stays. If it runs, then the tables lack a reference.
    Reference,
}

/// For each node, those that let it stay, with or without a condition. For questions after a cut.
pub struct Backwards(Lists);

struct Reader<'a> {
    stream: Stream<'a>,
    node_count: usize,
}

impl Reader<'_> {
    fn text(&mut self) -> Result<Box<[u8]>, Error> {
        let length = self.stream.length()?;
        Ok(self.stream.take(length)?.into())
    }

    fn node(&mut self) -> Result<usize, Error> {
        let node = self.stream.length()?;
        self.check(node, self.node_count)
    }

    fn check(&self, number: usize, limit: usize) -> Result<usize, Error> {
        (number < limit)
            .then_some(number)
            .ok_or(Error::MalformedTables)
    }

    /// A list of numbers below `limit`, each as its distance to the one before, the first to `near`.
    fn list(&mut self, near: usize, limit: usize) -> Result<Vec<u32>, Error> {
        let mut before = near as i64;
        (0..self.stream.length()?)
            .map(|_| {
                before = before
                    .checked_add(self.stream.signed()?)
                    .ok_or(Error::MalformedTables)?;
                let number = usize::try_from(before).map_err(|_| Error::MalformedTables)?;
                self.check(number, limit).map(|number| number as u32)
            })
            .collect()
    }

    fn lists(&mut self, is_near: bool, limit: usize) -> Result<Lists, Error> {
        let mut pairs = Vec::new();
        let mut node = 0;
        for _ in 0..self.stream.length()? {
            let next = node + self.stream.length()?;
            node = self.check(next, self.node_count)?;
            let numbers = self.list(if is_near { node } else { 0 }, limit)?;
            pairs.extend(numbers.into_iter().map(|number| (node as u32, number)));
        }
        Ok(Lists::from_pairs(self.node_count, &pairs))
    }

    fn piece(&mut self) -> Result<Piece, Error> {
        let mut piece = Piece {
            node: self.node()?,
            text: self.text()?,
            members: Vec::new(),
            separator: Box::default(),
            end: Box::default(),
            hidden: Vec::new(),
        };
        let count = self.stream.length()?;
        if count > 0 {
            piece.separator = self.text()?;
            piece.end = self.text()?;
        }
        for _ in 0..count {
            piece.members.push((self.node()?, self.text()?));
        }
        for _ in 0..self.stream.length()? {
            piece
                .hidden
                .push((self.text()?, self.list(0, self.node_count)?));
        }
        Ok(piece)
    }
}

impl Rules {
    pub(crate) fn decode(bytes: &[u8], section_count: usize) -> Result<Self, Error> {
        let mut reader = Reader {
            stream: Stream(bytes),
            node_count: 0,
        };
        let node_count = reader.stream.length()?;
        if node_count < section_count || node_count > section_count + bytes.len() {
            return Err(Error::MalformedTables);
        }
        reader.node_count = node_count;
        let words = (0..reader.stream.length()?)
            .map(|_| reader.text())
            .collect::<Result<Vec<_>, _>>()?;
        let flags = reader.stream.take(section_count)?.to_vec();
        let edges = reader.lists(true, node_count)?;
        let learned = reader.lists(false, words.len())?;
        let mut conditions = Vec::new();
        let mut of_holder = Vec::new();
        let mut of_word = Vec::new();
        for index in 0..reader.stream.length()? {
            let holder = reader.node()?;
            let target = (holder as i64)
                .checked_add(reader.stream.signed()?)
                .and_then(|target| usize::try_from(target).ok())
                .ok_or(Error::MalformedTables)?;
            conditions.push(Condition {
                holder: holder as u32,
                target: reader.check(target, node_count)? as u32,
            });
            of_holder.push((holder as u32, index as u32));
            for word in reader.list(0, words.len())? {
                of_word.push((word, index as u32));
            }
        }
        let mut is_guarded = vec![false; node_count];
        let mut guarded = Vec::new();
        let mut words_to_keep = Vec::new();
        for _ in 0..reader.stream.length()? {
            let node = reader.node()?;
            is_guarded[node] = true;
            if let Some(word) = reader.stream.length()?.checked_sub(1) {
                words_to_keep.push((node as u32, reader.check(word, words.len())? as u32));
            }
            for word in reader.list(0, words.len())? {
                guarded.push((word, node as u32));
            }
        }
        let mut names = (0..reader.stream.length()?)
            .map(|_| {
                let node = reader.node()?;
                Ok((node as u32, reader.text()?))
            })
            .collect::<Result<Vec<_>, Error>>()?;
        names.sort_by_number(|&(node, _)| node);
        words_to_keep.sort_by_number(|&(node, _)| node);
        let mut stub = || {
            let node = reader.node()?;
            reader.check(node, section_count)
        };
        let stubs = Stubs {
            call: stub()?,
            throw: stub()?,
            nothing: stub()?,
            data: stub()?,
        };
        let features = (0..reader.stream.length()?)
            .map(|_| Ok((reader.text()?, reader.list(0, section_count)?)))
            .collect::<Result<Vec<_>, Error>>()?;
        let has_bytecode = reader.stream.take(1)?[0] != 0;
        let mut builtins = Vec::new();
        for _ in 0..reader.stream.length()? {
            builtins.push(Builtin {
                is_module: reader.stream.take(1)?[0] != 0,
                name: reader.text()?,
                node: reader.node()?,
                table: {
                    let node = reader.node()?;
                    reader.check(node, section_count)?
                },
                row: reader.stream.length()?,
                open: reader.text()?,
                close: reader.text()?,
                pieces: (0..reader.stream.length()?)
                    .map(|_| reader.piece())
                    .collect::<Result<_, _>>()?,
            });
        }
        Ok(Self {
            conditions_of_holder: Lists::from_pairs(node_count, &of_holder),
            conditions_of_word: Lists::from_pairs(words.len(), &of_word),
            is_guarded,
            guarded_by_word: Lists::from_pairs(words.len(), &guarded),
            words_to_keep,
            words,
            flags,
            node_count,
            edges,
            learned,
            conditions,
            names,
            stubs,
            features,
            has_bytecode,
            builtins,
        })
    }

    /// Rules without words, for sections with `flags`.
    #[cfg(test)]
    pub(crate) fn of(flags: &[u8], names: &[(u32, &str)], stubs: Stubs) -> Self {
        let lists = |count| Lists::from_pairs(count, &[]);
        Self {
            words: Vec::new(),
            flags: flags.to_vec(),
            node_count: flags.len(),
            edges: lists(flags.len()),
            learned: lists(flags.len()),
            conditions: Vec::new(),
            conditions_of_holder: lists(flags.len()),
            conditions_of_word: lists(0),
            is_guarded: vec![false; flags.len()],
            guarded_by_word: lists(0),
            words_to_keep: Vec::new(),
            names: names
                .iter()
                .map(|&(node, name)| (node, name.as_bytes().into()))
                .collect(),
            stubs,
            features: Vec::new(),
            has_bytecode: false,
            builtins: Vec::new(),
        }
    }

    /// Rules that only know `words`.
    #[cfg(test)]
    pub(crate) fn of_words(words: &[&str]) -> Self {
        let stubs = Stubs {
            call: 0,
            throw: 0,
            nothing: 0,
            data: 0,
        };
        let mut rules = Self::of(&[], &[], stubs);
        rules.words = words.iter().map(|word| word.as_bytes().into()).collect();
        rules
    }

    /// Where the row of a built-in module starts in the section of its table.
    pub(crate) fn row_of(&self, tables: &Tables, builtin: &Builtin) -> usize {
        let rows = self.builtins.iter();
        let count = rows.filter(|other| other.table == builtin.table).count();
        builtin.row * (tables.sections[builtin.table].size as usize / count)
    }

    pub(crate) fn has_flag(&self, section: usize, flag: u8) -> bool {
        self.flags[section] & flag != 0
    }

    pub(crate) fn name_of(&self, section: usize) -> Option<&[u8]> {
        let index = self
            .names
            .binary_search_by_key(&(section as u32), |&(node, _)| node)
            .ok()?;
        Some(&self.names[index].1)
    }

    /// The word among those of the guard of a node that an error names.
    pub(crate) fn word_to_keep(&self, node: usize) -> Option<&[u8]> {
        let index = self
            .words_to_keep
            .binary_search_by_key(&(node as u32), |&(node, _)| node)
            .ok()?;
        Some(&self.words[self.words_to_keep[index].1 as usize])
    }

    /// What the error says for a section that is left out and is needed after all (`lokma_cut_call` in
    /// `src/quickjs/glue/cut.c`): the name of its part and, behind a tab, what `--keep` takes for it, if a word keeps the
    /// section. A word that begins with `no:` is only the name of a part that nothing keeps.
    pub(crate) fn part_of(&self, kept: &Kept, section: usize) -> Vec<u8> {
        let word = self.word_to_keep(section).or_else(|| {
            if self.is_guarded[section] {
                return None;
            }
            let mut conditions = self.conditions.iter().enumerate();
            let (index, _) = conditions.find(|(_, condition)| {
                condition.target as usize == section && kept.lives[condition.holder as usize]
            })?;
            let words = self.conditions_of_word.having(index as u32);
            let mut words = self.texts_of(words).into_iter();
            words.find(|word| !word.ends_with(b"*"))
        });
        let Some(word) = word else {
            return Vec::new();
        };
        if let Some(name) = word.strip_prefix(b"no:") {
            return name.to_vec();
        }
        const NAMES: [&[u8]; 9] = [
            b"w:", b"q:", b"g:", b"n:", b"p:", b"b:", b"x:", b"i:", b"m:",
        ];
        let name = NAMES.iter().find_map(|kind| word.strip_prefix(*kind));
        let name = name.unwrap_or(word);
        [name, b"\t", word].concat()
    }

    /// Whether a cut leaves something in the place of a section that does nothing and says nothing.
    pub fn is_silent(&self, section: usize) -> bool {
        self.flags
            .get(section)
            .is_some_and(|flags| flags & flag::SILENT != 0)
    }

    /// Whether the references of a section to what is left out become zero.
    pub fn is_zeroed(&self, section: usize) -> bool {
        self.has_flag(section, flag::ZEROED)
    }

    /// The references and edges of the rules, turned around.
    pub fn backwards(&self, tables: &Tables) -> Backwards {
        let mut pairs = Vec::new();
        for node in 0..self.node_count {
            pairs.extend(self.edges.of(node).iter().map(|&to| (to, node as u32)));
            if node < self.flags.len() && !self.has_flag(node, flag::EXPLICIT) {
                let references = tables.references_of(node).iter();
                pairs.extend(references.map(|reference| (reference.target, node as u32)));
            }
        }
        Backwards(Lists::from_pairs(self.node_count, &pairs))
    }

    /// Why a node is left out. Goes back from it over others that are left out, to the first that miss only a word.
    pub fn missing(&self, backwards: &Backwards, kept: &Kept, node: usize) -> Missing<'_> {
        let mut queue = vec![node];
        let mut seen = vec![false; self.node_count];
        seen[node] = true;
        let mut at = 0;
        while let Some(&node) = queue.get(at) {
            at += 1;
            if kept.reasons[node].is_some() && !kept.lives[node] {
                let words = self.guarded_by_word.having(node as u32);
                return Missing::Guard(self.texts_of(words));
            }
            let mut words = Vec::new();
            for (index, condition) in self.conditions.iter().enumerate() {
                if condition.target as usize != node {
                    continue;
                }
                if kept.lives[condition.holder as usize] {
                    words.extend(self.conditions_of_word.having(index as u32));
                } else if !core::mem::replace(&mut seen[condition.holder as usize], true) {
                    queue.push(condition.holder as usize);
                }
            }
            if !words.is_empty() {
                return Missing::Words(self.texts_of(words));
            }
            for &from in backwards.0.of(node) {
                if !kept.lives[from as usize] && !core::mem::replace(&mut seen[from as usize], true)
                {
                    queue.push(from as usize);
                }
            }
        }
        Missing::Reference
    }

    fn texts_of(&self, words: Vec<usize>) -> Vec<&[u8]> {
        words
            .into_iter()
            .map(|word| &self.words[word][..])
            .collect()
    }

    /// The node of the built-in module whose row has the pointer to its text at `address`, with its name.
    pub fn builtin_at(&self, tables: &Tables, address: u64) -> Option<(usize, &[u8])> {
        self.builtins.iter().find_map(|builtin| {
            let row = tables.sections[builtin.table].address + self.row_of(tables, builtin) as u64;
            (row + TEXT_IN_ROW as u64 == address).then_some((builtin.node, &builtin.name[..]))
        })
    }

    /// Follows the rules from what every program has and from the words that this one uses.
    pub fn keep<'w>(&self, tables: &Tables, words: impl IntoIterator<Item = &'w [u8]>) -> Kept {
        let mut marker = Marker {
            rules: self,
            tables,
            lives: vec![false; self.node_count],
            is_known: vec![false; self.words.len()],
            is_fulfilled: vec![false; self.conditions.len()],
            is_closed: self.is_guarded.clone(),
            reasons: vec![None; self.node_count],
            sources: vec![None; self.words.len()],
            open: Vec::new(),
        };
        let mut used: Vec<&[u8]> = words.into_iter().collect();
        used.shared_sort_unstable();
        let parts = Parts::of(&used);
        for (number, word) in self.words.iter().enumerate() {
            let is_made = || {
                word.strip_prefix(b"w:")
                    .is_some_and(|name| parts.can_make(name))
            };
            if used.binary_search(&&word[..]).is_ok() || is_made() {
                marker.learn(number, None);
            }
        }
        let Stubs {
            call,
            throw,
            nothing,
            data,
        } = self.stubs;
        let roots = (0..self.flags.len()).filter(|&section| self.has_flag(section, flag::ROOT));
        for section in roots.chain([call, throw, nothing, data]) {
            marker.add(section, section);
        }
        marker.run();
        let Marker {
            lives,
            is_known,
            reasons,
            sources,
            ..
        } = marker;
        let texts = self
            .builtins
            .iter()
            .enumerate()
            .filter(|(_, builtin)| lives[builtin.node])
            .map(|(index, builtin)| (index, builtin.text(&lives)))
            .collect();
        Kept {
            lives,
            is_known,
            reasons,
            sources,
            texts,
        }
    }
}

struct Marker<'a> {
    rules: &'a Rules,
    tables: &'a Tables,
    lives: Vec<bool>,
    is_known: Vec<bool>,
    /// For each condition, whether one of its words is known.
    is_fulfilled: Vec<bool>,
    /// The guarded nodes of whose words none is known yet.
    is_closed: Vec<bool>,
    /// For each node that was reached, closed or not, from where it was first.
    reasons: Vec<Option<u32>>,
    sources: Vec<Option<u32>>,
    open: Vec<usize>,
}

impl Marker<'_> {
    fn add(&mut self, node: usize, reason: usize) {
        self.reasons[node].get_or_insert(reason as u32);
        if !self.is_closed[node] && !core::mem::replace(&mut self.lives[node], true) {
            self.open.push(node);
        }
    }

    fn learn(&mut self, word: usize, source: Option<usize>) {
        if core::mem::replace(&mut self.is_known[word], true) {
            return;
        }
        self.sources[word] = source.map(|node| node as u32);
        let rules = self.rules;
        for &node in rules.guarded_by_word.of(word) {
            self.is_closed[node as usize] = false;
            if let Some(reason) = self.reasons[node as usize] {
                self.add(node as usize, reason as usize);
            }
        }
        for &index in rules.conditions_of_word.of(word) {
            let condition = &rules.conditions[index as usize];
            self.is_fulfilled[index as usize] = true;
            if self.lives[condition.holder as usize] {
                self.add(condition.target as usize, condition.holder as usize);
            }
        }
    }

    fn run(&mut self) {
        let rules = self.rules;
        while let Some(node) = self.open.pop() {
            for &target in rules.edges.of(node) {
                self.add(target as usize, node);
            }
            let is_section = node < rules.flags.len();
            if is_section && !rules.has_flag(node, flag::EXPLICIT) {
                for reference in self.tables.references_of(node) {
                    self.add(reference.target as usize, node);
                }
            }
            for &word in rules.learned.of(node) {
                self.learn(word as usize, Some(node));
            }
            for &index in rules.conditions_of_holder.of(node) {
                if self.is_fulfilled[index as usize] {
                    self.add(rules.conditions[index as usize].target as usize, node);
                }
            }
        }
    }
}

#[cfg(test)]
pub(crate) mod tests {
    use super::*;
    use crate::{Reference, ReferenceKind};

    /// Writes what `encodeRules` in `scripts/build/lokma/cut-tables.ts` writes.
    #[derive(Default)]
    struct Writer(Vec<u8>);

    impl Writer {
        fn number(&mut self, mut value: u64) -> &mut Self {
            while value > 0x7F {
                self.0.push((value & 0x7F) as u8 | 0x80);
                value >>= 7;
            }
            self.0.push(value as u8);
            self
        }

        fn signed(&mut self, value: i64) -> &mut Self {
            self.number(((value << 1) ^ (value >> 63)).cast_unsigned())
        }

        fn text(&mut self, text: &str) -> &mut Self {
            self.number(text.len() as u64);
            self.0.extend_from_slice(text.as_bytes());
            self
        }

        fn list(&mut self, near: i64, numbers: &[i64]) -> &mut Self {
            self.number(numbers.len() as u64);
            let mut before = near;
            for &number in numbers {
                self.signed(number - before);
                before = number;
            }
            self
        }
    }

    /// Eight sections and a module of three pieces. Section 0 is a root with an explicit list: it leads to nothing by
    /// itself, to 1 with the word `g:fetch`, to the module 8 with `i:fs`, and with `g:fetch` to 9, which is guarded and has no
    /// word but the name `a tool`. Section 1 refers to 2, which `x:read` guards. The module declares
    /// `read` (10) and `write` (12), its exports (11) have a member for each (13, 14).
    pub(crate) fn rules() -> (Tables, Vec<u8>) {
        let to = |target| Reference {
            offset: 0,
            kind: ReferenceKind::Mark,
            addend: 0,
            target,
        };
        let references = [[to(2)], [to(2)]];
        let sections: Vec<(u64, u64, u64, u32, &[Reference])> = (0..8)
            .map(|index| {
                let list: &[Reference] = references.get(index).map_or(&[], |list| list);
                (index as u64 * 16, 16, 1, 0, list)
            })
            .collect();
        let tables = Tables::of(&[".text"], &sections);
        let mut out = Writer::default();
        out.number(15).number(7);
        for word in [
            "g:fetch",
            "i:fs",
            "x:read",
            "x:write",
            "x:node:fs:*",
            "w:useBoth",
            "no:a tool",
        ] {
            out.text(word);
        }
        out.0.extend_from_slice(&[3, 0, 0, 0, 0, 0, 0, 0]);
        out.number(3);
        out.number(8).list(8, &[11]);
        out.number(5).list(13, &[10]);
        out.number(1).list(14, &[12]);
        out.number(1).number(1).list(0, &[3]);
        out.number(7);
        for (holder, target, words) in [
            (0, 1, &[0_i64][..]),
            (0, 8, &[1]),
            (0, 8, &[5]),
            (11, 13, &[2]),
            (11, 14, &[3]),
            (3, 4, &[0]),
            (0, 9, &[0]),
        ] {
            out.number(holder)
                .signed(target - holder as i64)
                .list(0, words);
        }
        out.number(2);
        out.number(2).number(3).list(0, &[2]);
        out.number(9).number(7).list(0, &[]);
        out.number(1).number(1).text("fetch");
        out.number(4).number(5).number(6).number(7);
        out.number(1).text("FileResolution").list(0, &[2]);
        out.0.push(1);
        out.number(1);
        out.0.push(1);
        out.text("node:fs").number(8).number(3).number(0);
        out.text("(function(){").text("return $;})").number(4);
        for (node, text) in [(10, "function read(){}"), (12, "function write(){}")] {
            out.number(node).text(text).number(0).number(0);
        }
        out.number(11)
            .text("var $={")
            .number(2)
            .text(",")
            .text("};");
        out.number(13)
            .text("read")
            .number(14)
            .text("write")
            .number(0);
        out.number(9).text("").number(0).number(3);
        out.text("read").list(0, &[10]);
        out.text("write").list(0, &[12]);
        out.text("").list(0, &[10]);
        (tables, out.0)
    }

    fn kept(words: &[&str]) -> (Vec<usize>, Vec<String>) {
        let (tables, bytes) = rules();
        let rules = Rules::decode(&bytes, 8).unwrap();
        let kept = rules.keep(&tables, words.iter().map(|word| word.as_bytes()));
        let sections = (0..8).filter(|&section| kept.lives[section]).collect();
        let texts = kept.texts.into_iter();
        let texts = texts.map(|(_, text)| String::from_utf8(text).unwrap());
        (sections, texts.collect())
    }

    #[test]
    fn a_condition_needs_its_holder_and_a_word() {
        assert_eq!(kept(&[]).0, [0, 4, 5, 6, 7]);
        assert_eq!(kept(&["g:fetch"]).0, [0, 1, 4, 5, 6, 7]);
        assert_eq!(kept(&["g:unknown"]).0, [0, 4, 5, 6, 7]);
    }

    #[test]
    fn the_name_of_a_member_can_be_put_together() {
        let with = kept(&["w:useBoth"]);
        assert!(!with.1.is_empty());
        for parts in [&["w:useB*"][..], &["w:use*", "w:*Both"]] {
            assert_eq!(kept(parts), with, "{parts:?}");
        }
        for parts in [&["w:use*"][..], &["w:*Both"], &["x:useB*"]] {
            assert!(kept(parts).1.is_empty(), "{parts:?}");
        }
    }

    #[test]
    fn a_guarded_node_needs_a_reference_and_a_word() {
        assert_eq!(kept(&["x:read"]).0, [0, 4, 5, 6, 7]);
        assert_eq!(kept(&["g:fetch", "x:read"]).0, [0, 1, 2, 4, 5, 6, 7]);
    }

    #[test]
    fn a_module_has_the_pieces_that_are_taken() {
        const LEFT_OUT: &str = "function $leftOut(name){throw new TypeError(name+\" of node:fs was left out of this executable. To keep it, build with --keep=x:node:fs:\"+name)}\n";
        let alone = String::from_utf8_lossy(HIDES_FROM_STACK);
        assert!(kept(&["x:read"]).1.is_empty());
        assert_eq!(
            kept(&["i:fs", "x:read"]).1,
            [format!(
                "(function(){{function read(){{}}\nvar $={{read,get write(){{return $leftOut(\"write\")}}}};\nhideFromStack(read);\n{LEFT_OUT}return $;}})"
            )]
        );
        assert_eq!(
            kept(&["i:fs", "x:write"]).1,
            [format!(
                "(function(){{function write(){{}}\nvar $={{get read(){{return $leftOut(\"read\")}},write}};\n$hideFromStack(write);\n{alone}{LEFT_OUT}return $;}})"
            )]
        );
        assert_eq!(
            kept(&["i:fs", "x:read", "x:write"]).1,
            [
                "(function(){function read(){}\nfunction write(){}\nvar $={read,write};\nhideFromStack(read,write);\nreturn $;})"
            ]
        );
    }

    #[test]
    fn an_export_has_the_name_before_its_value() {
        for (member, name) in [
            ("read", Some("read")),
            ("default:Database", Some("default")),
            ("async read(a,b){}", Some("read")),
            ("get size(){return 1}", Some("size")),
            ("*all(){}", Some("all")),
            ("$one:1", Some("$one")),
            ("__esModule:!0", None),
            ("\"a-b\":1", None),
            ("[Symbol.iterator]:all", None),
            ("...rest", None),
        ] {
            assert_eq!(
                name_of_export(member.as_bytes()),
                name.map(str::as_bytes),
                "{member}"
            );
        }
    }

    #[test]
    fn a_method_that_is_left_out_says_its_name() {
        for (member, stub) in [
            ("run(store){return 1}", "run(_0)"),
            ("async*glob(){}", "async*glob()"),
            ("async *glob(){}", "async *glob()"),
            ("async close(){}", "async close()"),
            ("*all(){}", "*all()"),
            ("static async close(a){}", "static async close(_0)"),
            ("static bind(fn){}", "static bind(_0)"),
            ("get size(){return 1}", "get size()"),
            ("static get size(){return 1}", "static get size()"),
            ("set size(to){}", "set size(_0)"),
            ("set size(to=1){}", "set size(_0=0)"),
            ("get(key){}", "get(_0)"),
            ("set(key){}", "set(_0)"),
            ("push(one,two=1,three){}", "push(_0)"),
            ("push(one,...rest){}", "push(_0)"),
            ("push({one,two=\")\"},[three],four){}", "push(_0,_1,_2)"),
            ("push({one:{two=f(1,2)}}={},three){}", "push()"),
        ] {
            let (head, _) = head_of_method(member.as_bytes()).unwrap();
            assert_eq!(String::from_utf8(head).unwrap(), stub, "{member}");
        }
        assert!(head_of_method(b"[Symbol.iterator](){}").is_none());

        let builtin = Builtin {
            is_module: true,
            name: Box::from(*b"node:some"),
            node: 0,
            table: 0,
            row: 0,
            open: Box::from(*b"(function(){"),
            close: Box::from(*b"})"),
            pieces: vec![Piece {
                node: 0,
                text: Box::from(*b"class A{\n"),
                members: vec![
                    (0, Box::from(*b"stays(){}")),
                    (1, Box::from(*b"static async goes(a){a}")),
                ],
                separator: Box::from(*b"\n"),
                end: Box::from(*b"}"),
                hidden: Vec::new(),
            }],
        };
        assert_eq!(
            String::from_utf8(builtin.text(&[true, false])).unwrap(),
            "(function(){class A{\nstays(){}\nstatic async goes(_0){return $leftOutMethod(\"goes\")}}\n\
             function $leftOutMethod(name){throw new TypeError(name+\" of node:some was left out of this executable. To \
             keep it, build with --keep=w:\"+name)}\n})"
        );
    }

    #[test]
    fn functions_hide_from_a_stack_without_the_module_that_hides_them() {
        let piece = |node, text: &[u8], hidden| Piece {
            node,
            text: Box::from(text),
            members: Vec::new(),
            separator: Box::default(),
            end: Box::default(),
            hidden,
        };
        let name = |name: &[u8], node| (Box::from(name), vec![node]);
        let builtin = Builtin {
            is_module: true,
            name: Box::from(*b"node:some"),
            node: 0,
            table: 0,
            row: 0,
            open: Box::from(*b"(function(){"),
            close: Box::from(*b"})"),
            pieces: vec![
                piece(0, b"function a(){}", Vec::new()),
                piece(1, b"function b(){}", Vec::new()),
                piece(2, b"let{hideFromStack}=c;", Vec::new()),
                piece(
                    3,
                    b"",
                    vec![name(b"a", 0), name(b"b", 1), name(b"hideFromStack", 2)],
                ),
            ],
        };
        let text = |lives: &[bool]| String::from_utf8(builtin.text(lives)).unwrap();
        assert_eq!(
            text(&[true, false, true, true]),
            "(function(){function a(){}\nlet{hideFromStack}=c;\nhideFromStack(a);\n})"
        );
        let alone = String::from_utf8_lossy(HIDES_FROM_STACK);
        assert_eq!(
            text(&[true, false, false, true]),
            format!("(function(){{function a(){{}}\n$hideFromStack(a);\n{alone}}})")
        );
        assert_eq!(text(&[false, false, false, true]), "(function(){})");
    }

    #[test]
    fn a_module_is_partial_until_all_of_it_is_taken() {
        let (tables, bytes) = rules();
        let rules = Rules::decode(&bytes, 8).unwrap();
        let is_partial = |words: &[&'static [u8]]| {
            let kept = rules.keep(&tables, words.iter().copied());
            kept.is_partial(&rules, &rules.builtins[0])
        };
        assert!(is_partial(&[b"i:fs", b"x:read"]));
        assert!(!is_partial(&[b"i:fs", b"x:node:fs:*"]));
    }

    #[test]
    fn a_feature_is_gone_where_no_function_of_it_stays() {
        let (tables, bytes) = rules();
        let rules = Rules::decode(&bytes, 8).unwrap();
        let gone = |words: &[&[u8]]| {
            let kept = rules.keep(&tables, words.iter().copied());
            rules.gone_features(&kept).count()
        };
        assert_eq!(gone(&[b"g:fetch"]), 1);
        assert_eq!(gone(&[b"g:fetch", b"x:read"]), 0);
    }

    #[test]
    fn a_word_brings_words() {
        let (tables, bytes) = rules();
        let rules = Rules::decode(&bytes, 8).unwrap();
        assert_eq!(rules.name_of(1), Some(&b"fetch"[..]));
        assert_eq!(rules.name_of(2), None);
        let kept = rules.keep(&tables, [&b"g:fetch"[..], b"i:fs"]);
        assert!(kept.lives[14] && !kept.lives[13]);
    }

    #[test]
    fn what_is_left_out_misses_the_first_word_on_the_way_to_it() {
        let (tables, bytes) = rules();
        let rules = Rules::decode(&bytes, 8).unwrap();
        let backwards = rules.backwards(&tables);
        let nothing = rules.keep(&tables, []);
        let missing = |kept, node| rules.missing(&backwards, kept, node);
        assert_eq!(missing(&nothing, 1), Missing::Words(vec![b"g:fetch"]));
        assert_eq!(missing(&nothing, 2), Missing::Words(vec![b"g:fetch"]));
        assert_eq!(missing(&nothing, 3), Missing::Reference);
        let fetch = rules.keep(&tables, [&b"g:fetch"[..]]);
        assert_eq!(missing(&fetch, 2), Missing::Guard(vec![b"x:read"]));
        assert_eq!(missing(&fetch, 9), Missing::Guard(vec![]));
    }

    #[test]
    fn what_is_left_out_has_the_name_of_its_part_and_a_word_that_keeps_it() {
        let (tables, bytes) = rules();
        let rules = Rules::decode(&bytes, 8).unwrap();
        let nothing = rules.keep(&tables, []);
        let part = |section| String::from_utf8(rules.part_of(&nothing, section)).unwrap();
        assert_eq!(part(2), "read\tx:read");
        assert_eq!(part(1), "fetch\tg:fetch");
        assert_eq!(part(3), "");
        assert_eq!(part(9), "a tool");
    }

    #[test]
    fn damaged_rules_are_refused() {
        let (_, bytes) = rules();
        for length in 0..bytes.len() {
            assert!(Rules::decode(&bytes[..length], 8).is_err());
        }
    }
}
