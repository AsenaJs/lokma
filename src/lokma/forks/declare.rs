//! What the names of a module stand for, and where: imports, `require`, variables, parameters, and the functions and classes
//! that hide a name of an outer scope.

use std::collections::BTreeMap;

use crate::{Module, Range};

/// A built-in module that starts processes from a file.
#[derive(Clone, Copy, PartialEq, Eq)]
pub(crate) enum Library {
    ChildProcess,
    Cluster,
}

impl Library {
    pub(crate) fn named(specifier: &[u8]) -> Option<Library> {
        match specifier.strip_prefix(b"node:").unwrap_or(specifier) {
            b"child_process" => Some(Library::ChildProcess),
            b"cluster" => Some(Library::Cluster),
            _ => None,
        }
    }

    /// Whether its property `member` takes a file to start.
    pub(crate) fn starts(self, member: &[u8]) -> bool {
        match self {
            Library::ChildProcess => member == b"fork",
            Library::Cluster => matches!(member, b"setupPrimary" | b"setupMaster"),
        }
    }
}

#[derive(Clone, Copy)]
pub(crate) enum Value<'a> {
    Initializer(Range),
    /// `function` is the name that the function is bound to, and where that name is declared.
    Parameter {
        function: Option<(&'a [u8], usize)>,
        index: usize,
    },
    Library(Library),
    Starter(Library),
    Unknown,
}

pub(crate) struct Declaration<'a> {
    at: usize,
    scope: Range,
    value: Value<'a>,
}

/// Under each name what declares it.
pub(crate) type Declarations<'a> = BTreeMap<&'a [u8], Vec<Declaration<'a>>>;

#[derive(Default)]
struct Declaring<'a> {
    declarations: Declarations<'a>,
    /// Under where an initializer begins the name that it is bound to, and where that stands.
    bound: BTreeMap<usize, (&'a [u8], usize)>,
}

impl<'a> Declaring<'a> {
    fn add(&mut self, name: &'a [u8], at: usize, scope: Range, value: Value<'a>) {
        let declaration = Declaration { at, scope, value };
        self.declarations.entry(name).or_default().push(declaration);
    }

    fn library(&self, name: &[u8]) -> Option<Library> {
        match self.declarations.get(name)?.last()?.value {
            Value::Library(library) => Some(library),
            _ => None,
        }
    }
}

/// The declaration of `name` that holds at `at`: of those around it the innermost, and of those the last one before. The
/// list of a name is sorted by where its scope begins and then by where it stands, and scopes lie in each other or apart:
/// the first that holds, going back from `at`, is the innermost.
fn around<'d, 'a>(
    declarations: &'d Declarations<'a>,
    name: &[u8],
    at: usize,
) -> Option<&'d Declaration<'a>> {
    let named = declarations.get(name)?;
    let mut end = named.partition_point(|it| it.scope.0 <= at);
    while end > 0 {
        let start = named[end - 1].scope.0;
        let begin = named[..end].partition_point(|it| it.scope.0 < start);
        let of_scope = &named[begin..end];
        let later = of_scope.partition_point(|it| it.at <= at);
        let nearest = of_scope[..later].iter().rev().chain(&of_scope[later..]);
        if let Some(found) = { nearest }.find(|it| at < it.scope.1) {
            return Some(found);
        }
        end = begin;
    }
    None
}

impl<'a> Module<'a> {
    pub(crate) fn value(&self, name: &[u8], at: usize) -> Option<Value<'a>> {
        around(&self.declarations, name, at).map(|declaration| declaration.value)
    }

    pub(crate) fn declared_at(&self, name: &[u8], at: usize) -> Option<usize> {
        around(&self.declarations, name, at).map(|declaration| declaration.at)
    }

    pub(crate) fn library(&self, name: &[u8], at: usize) -> Option<Library> {
        match self.value(name, at)? {
            Value::Library(library) => Some(library),
            _ => None,
        }
    }

    pub(crate) fn starter(&self, name: &[u8], at: usize) -> Option<Library> {
        match self.value(name, at)? {
            Value::Starter(library) => Some(library),
            _ => None,
        }
    }

    pub(crate) fn declare(&mut self) {
        let mut declaring = Declaring::default();
        let mut blocks: Vec<usize> = Vec::new();
        for at in 0..self.tokens.len() {
            if self.is(at, b"{") {
                blocks.push(at);
                continue;
            }
            if self.is(at, b"}") {
                blocks.pop();
                continue;
            }
            let scope = blocks
                .last()
                .map_or((0, self.tokens.len()), |&open| (open, self.after(open)));
            let is_property = at > 0 && self.is_member_dot(at - 1);
            match self.word(at) {
                Some(b"import") if !is_property => self.declare_import(at, &mut declaring),
                Some(b"const" | b"let" | b"var") if !is_property => {
                    self.declare_variables(at + 1, scope, &mut declaring);
                }
                Some(b"function") if !is_property => {
                    self.declare_function(at, scope, &mut declaring);
                }
                Some(b"class" | b"enum") if !is_property => {
                    if let Some(name) = self.word(at + 1) {
                        declaring.add(name, at + 1, scope, Value::Unknown);
                    }
                }
                _ if self.is(at, b"=>") => self.declare_arrow(at, &mut declaring),
                _ if self.is(at, b"(") => self.declare_parameter_list(at, &mut declaring),
                _ => {}
            }
        }
        let starts = |it: &Declaration| matches!(it.value, Value::Starter(_));
        let names = declaring.declarations.iter();
        let starters = names.filter(|(_, declared)| declared.iter().any(starts));
        self.starters = starters.map(|(&name, _)| name).collect();
        for declared in declaring.declarations.values_mut() {
            declared.sort_by_key(|it| (it.scope.0, it.at));
        }
        self.declarations = declaring.declarations;
    }

    fn declare_import(&self, at: usize, declaring: &mut Declaring<'a>) {
        let mut next = at + 1;
        let is_of_types = self.word(next) == Some(b"type")
            && (self.is(next + 1, b"{")
                || self.is(next + 1, b"*")
                || self
                    .word(next + 1)
                    .is_some_and(|word| word != b"from".as_slice()));
        if is_of_types || self.is(next, b"(") || self.is(next, b".") {
            return;
        }
        let mut bound: Vec<(&'a [u8], usize, Option<&'a [u8]>)> = Vec::new();
        loop {
            if self.is(next, b"*") {
                if let Some(name) = self.word(next + 2) {
                    bound.push((name, next + 2, None));
                }
                next += 3;
            } else if self.is(next, b"{") {
                for (start, _) in self.parts(next) {
                    let key = self.word(start).or_else(|| self.text(start));
                    let renamed = self.word(start + 1) == Some(b"as");
                    let place = if renamed { start + 2 } else { start };
                    if let (Some(key), Some(name)) = (key, self.word(place)) {
                        bound.push((name, place, Some(key)));
                    }
                }
                next = self.after(next);
            } else if let Some(name) = self.word(next)
                && name != b"from".as_slice()
            {
                bound.push((name, next, None));
                next += 1;
            } else {
                break;
            }
            if !self.is(next, b",") {
                break;
            }
            next += 1;
        }
        let specifier = if self.word(next) == Some(b"from") {
            self.text(next + 1)
        } else if self.is(next, b"=") && self.word(next + 1) == Some(b"require") {
            self.text(next + 3)
        } else {
            None
        };
        let Some(library) = specifier.and_then(Library::named) else {
            return;
        };
        for (name, place, member) in bound {
            let value = match member {
                None => Value::Library(library),
                Some(b"default") => Value::Library(library),
                Some(member) if library.starts(member) => Value::Starter(library),
                Some(_) => Value::Unknown,
            };
            declaring.add(name, place, (0, self.tokens.len()), value);
        }
    }

    /// The library that `require()` or `await import()` at `start` gives, and the property of it that is taken at once.
    fn required(&self, mut start: usize) -> Option<(Library, Option<&'a [u8]>)> {
        if self.word(start) == Some(b"await") {
            start += 1;
        }
        let is_call = matches!(self.word(start), Some(b"require" | b"import"))
            && self.is(start + 1, b"(")
            && self.is(start + 3, b")");
        if !is_call {
            return None;
        }
        let library = Library::named(self.text(start + 2)?)?;
        let member = match self.is(start + 4, b".") {
            true => self.word(start + 5),
            false => None,
        };
        Some((library, member))
    }

    /// What a variable stands for that is bound to the expression in `range`.
    fn initial(&self, range: Range, declaring: &Declaring<'a>) -> Value<'a> {
        let (start, end) = range;
        let of_library = |library: Library, member: &[u8]| match library.starts(member) {
            true => Value::Starter(library),
            false => Value::Unknown,
        };
        match self.required(start) {
            Some((library, None)) => return Value::Library(library),
            Some((library, Some(member))) => return of_library(library, member),
            None => {}
        }
        let library = self.word(start).and_then(|name| declaring.library(name));
        match (library, self.word(start + 2)) {
            (Some(library), None) if end == start + 1 => Value::Library(library),
            (Some(library), Some(member)) if end == start + 3 && self.is(start + 1, b".") => {
                of_library(library, member)
            }
            _ => Value::Initializer(range),
        }
    }

    fn declare_variables(&self, mut at: usize, scope: Range, declaring: &mut Declaring<'a>) {
        loop {
            if let Some(name) = self.word(at) {
                let mut equals = at + 1;
                if self.is(equals, b":") {
                    equals = self.end_of_type(equals + 1);
                }
                if !self.is(equals, b"=") {
                    declaring.add(name, at, scope, Value::Unknown);
                    at = equals;
                } else {
                    let end = self.end_of_expression(equals + 1);
                    let value = self.initial((equals + 1, end), declaring);
                    declaring.add(name, at, scope, value);
                    declaring.bound.insert(equals + 1, (name, at));
                    at = end;
                }
            } else if self.is(at, b"{") || self.is(at, b"[") {
                at = self.declare_pattern(at, scope, declaring);
            } else {
                return;
            }
            if !self.is(at, b",") {
                return;
            }
            at += 1;
        }
    }

    /// The names of `{ … } = …` or `[ … ] = …` that begins at `open`. Gives where it ends.
    fn declare_pattern(&self, open: usize, scope: Range, declaring: &mut Declaring<'a>) -> usize {
        let mut equals = self.after(open);
        if self.is(equals, b":") {
            equals = self.end_of_type(equals + 1);
        }
        let mut library = None;
        let mut end = equals;
        if self.is(equals, b"=") {
            let start = equals + 1;
            end = self.end_of_expression(start);
            let named = self.word(start).filter(|_| end == start + 1);
            library = match self.required(start) {
                Some((library, None)) => Some(library),
                _ => named.and_then(|name| declaring.library(name)),
            };
        }
        match library.filter(|_| self.is(open, b"{")) {
            Some(library) => {
                for (start, _) in self.parts(open) {
                    let Some(key) = self.word(start).or_else(|| self.text(start)) else {
                        continue;
                    };
                    let renamed = self.is(start + 1, b":");
                    let place = if renamed { start + 2 } else { start };
                    let value = match library.starts(key) {
                        true => Value::Starter(library),
                        false if key == b"default".as_slice() => Value::Library(library),
                        false => Value::Unknown,
                    };
                    if let Some(name) = self.word(place) {
                        declaring.add(name, place, scope, value);
                    }
                }
            }
            None => {
                for inner in open..self.after(open) {
                    if let Some(name) = self.word(inner) {
                        declaring.add(name, inner, scope, Value::Unknown);
                    }
                }
            }
        }
        end
    }

    fn end_of_type(&self, start: usize) -> usize {
        let mut at = start;
        let mut angles = 0usize;
        while at < self.tokens.len() {
            let is_new_line = at > start && angles == 0 && self.tokens[at].begins_line;
            if is_new_line && self.ends_line(at - 1, at) {
                break;
            }
            if angles == 0
                && (self.is(at, b"=") || self.is(at, b",") || self.is(at, b";") || self.closes(at))
            {
                break;
            }
            if self.is(at, b"<") {
                angles += 1;
            } else if self.is(at, b">") {
                angles = angles.saturating_sub(1);
            }
            at = self.step(at);
        }
        at
    }

    /// The name of the `function` at `at`. A function that stands for a value has its name only inside of itself.
    fn declare_function(&self, at: usize, scope: Range, declaring: &mut Declaring<'a>) {
        let place = if self.is(at + 1, b"*") {
            at + 2
        } else {
            at + 1
        };
        let Some(name) = self.word(place) else {
            return;
        };
        let mut before = at;
        while before > 0
            && matches!(
                self.word(before - 1),
                Some(b"async" | b"export" | b"default")
            )
        {
            before -= 1;
        }
        let is_value = before > 0
            && (self.word(before - 1) == Some(b"return")
                || [&b"="[..], b"(", b",", b":", b"=>", b"||", b"&&", b"?"]
                    .iter()
                    .any(|punctuator| self.is(before - 1, punctuator)));
        let scope = match is_value {
            false => scope,
            true => {
                let body = (place..self.tokens.len()).find(|&it| self.is(it, b"{"));
                (at, body.map_or(self.tokens.len(), |body| self.after(body)))
            }
        };
        declaring.add(name, place, scope, Value::Unknown);
    }

    /// The name that the function is bound to whose text begins at `start`.
    fn bound_at(&self, start: usize, declaring: &Declaring<'a>) -> Option<(&'a [u8], usize)> {
        let own = declaring.bound.get(&start).copied();
        own.or_else(|| {
            let before = start.checked_sub(1)?;
            (self.word(before) == Some(b"async"))
                .then(|| declaring.bound.get(&before).copied())
                .flatten()
        })
    }

    fn declare_parameters(
        &self,
        open: usize,
        function: Option<(&'a [u8], usize)>,
        scope: Range,
        declaring: &mut Declaring<'a>,
    ) {
        for (index, (start, end)) in self.parts(open).into_iter().enumerate() {
            if let Some(name) = self.word(start) {
                let value = Value::Parameter { function, index };
                declaring.add(name, start, scope, value);
                continue;
            }
            for inner in start..end {
                if let Some(name) = self.word(inner) {
                    declaring.add(name, inner, scope, Value::Unknown);
                }
            }
        }
    }

    fn declare_arrow(&self, arrow: usize, declaring: &mut Declaring<'a>) {
        if arrow == 0 {
            return;
        }
        let body = arrow + 1;
        let end = if self.is(body, b"{") {
            self.after(body)
        } else {
            self.end_of_expression(body)
        };
        let mut close = arrow - 1;
        if close >= 2 && self.word(close).is_some() && self.is(close - 1, b":") {
            close -= 2;
        }
        if self.is(close, b")") && self.partners[close] != usize::MAX {
            let open = self.partners[close];
            let function = self.bound_at(open, declaring);
            self.declare_parameters(open, function, (open, end), declaring);
        } else if let Some(name) = self.word(arrow - 1) {
            let function = self.bound_at(arrow - 1, declaring);
            let value = Value::Parameter { function, index: 0 };
            declaring.add(name, arrow - 1, (arrow - 1, end), value);
        }
    }

    /// The parameters of a `function` or a method, whose `(` is at `open`.
    fn declare_parameter_list(&self, open: usize, declaring: &mut Declaring<'a>) {
        let close = self.partners[open];
        if close == usize::MAX || open == 0 {
            return;
        }
        let mut body = close + 1;
        if self.is(body, b":") && self.word(body + 1).is_some() {
            body += 2;
        }
        if !self.is(body, b"{") {
            return;
        }
        let before = self.word(open - 1);
        if matches!(
            before,
            Some(b"if" | b"for" | b"while" | b"switch" | b"with")
        ) {
            return;
        }
        let keyword = (1..=3)
            .filter_map(|back| open.checked_sub(back))
            .find(|&at| self.word(at) == Some(b"function"));
        let function = keyword.and_then(|keyword| {
            let declared = before
                .filter(|&name| name != b"function".as_slice())
                .map(|name| (name, open - 1));
            self.bound_at(keyword, declaring).or(declared)
        });
        self.declare_parameters(open, function, (open, self.after(body)), declaring);
    }
}
