//! Which files the text of a module hands to `fork()`. An executable that was built with `--aot` runs only what the build
//! has put into it, and Lokma has no compiler that follows the calls, so this reads the text: the path that is written at a
//! call of `fork()`, or as `exec` for `cluster.setupPrimary()`, together with the `cwd` of the same call. A name is followed
//! to its initializer in the module, and a parameter of a function once to what the calls of that function give it. What
//! cannot be followed names nothing.

mod tokens;

use tokens::{Kind, Token, tokens};

/// A path that a call names, and the folder that the same call starts it in. Both as written: relative to nothing yet.
#[derive(Debug, PartialEq, Eq)]
pub struct Named {
    pub path: Vec<u8>,
    pub folder: Option<Vec<u8>>,
}

/// How many names are followed from one use.
const DEPTH: u8 = 4;

type Range = (usize, usize);

struct Declaration<'a> {
    name: &'a [u8],
    at: usize,
    scope: Range,
    value: Value<'a>,
}

#[derive(Clone, Copy)]
enum Value<'a> {
    Initializer(Range),
    Parameter { function: &'a [u8], index: usize },
    Unknown,
}

struct Module<'a> {
    tokens: Vec<Token<'a>>,
    partners: Vec<usize>,
    declarations: Vec<Declaration<'a>>,
}

/// The paths that the calls in `source` name.
pub fn forked(source: &[u8]) -> Vec<Named> {
    let module = Module::read(source);
    let mut found = Vec::new();
    for at in 0..module.tokens.len() {
        let call = match module.word(at) {
            Some(b"fork") => module.fork_at(at),
            Some(b"setupPrimary" | b"setupMaster") => module.setup_at(at),
            _ => None,
        };
        if let Some(named) = call
            && !found.contains(&named)
        {
            found.push(named);
        }
    }
    found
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
            declarations: Vec::new(),
        };
        module.declare();
        module
    }

    fn word(&self, at: usize) -> Option<&'a [u8]> {
        let token = self.tokens.get(at)?;
        (token.kind == Kind::Word).then_some(token.text)
    }

    fn is(&self, at: usize, punctuator: &[u8]) -> bool {
        self.tokens
            .get(at)
            .is_some_and(|token| token.kind == Kind::Punctuator && token.text == punctuator)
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
            at = if self.opens(at) {
                self.after(at)
            } else {
                at + 1
            };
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
            at = if self.opens(at) {
                self.after(at)
            } else {
                at + 1
            };
        }
        if start < end {
            parts.push((start, end));
        }
        parts
    }

    fn declare(&mut self) {
        let mut declarations = Vec::new();
        let mut blocks: Vec<usize> = Vec::new();
        for at in 0..self.tokens.len() {
            if self.is(at, b"{") {
                blocks.push(at);
            } else if self.is(at, b"}") {
                blocks.pop();
            } else if matches!(self.word(at), Some(b"const" | b"let" | b"var")) {
                let scope = blocks
                    .last()
                    .map_or((0, self.tokens.len()), |&open| (open, self.after(open)));
                self.declare_variables(at + 1, scope, &mut declarations);
            } else if self.is(at, b"=>") {
                self.declare_arrow(at, &mut declarations);
            } else if self.is(at, b"(") {
                self.declare_function(at, &mut declarations);
            }
        }
        self.declarations = declarations;
    }

    fn declare_variables(
        &self,
        mut at: usize,
        scope: Range,
        declarations: &mut Vec<Declaration<'a>>,
    ) {
        loop {
            let mut declare = |name, at, value| {
                declarations.push(Declaration {
                    name,
                    at,
                    scope,
                    value,
                });
            };
            if let Some(name) = self.word(at) {
                let mut equals = at + 1;
                if self.is(equals, b":") {
                    equals = self.end_of_type(equals + 1);
                }
                if !self.is(equals, b"=") {
                    declare(name, at, Value::Unknown);
                    at = equals;
                } else {
                    let end = self.end_of_expression(equals + 1);
                    declare(name, at, Value::Initializer((equals + 1, end)));
                    at = end;
                }
            } else if self.is(at, b"{") || self.is(at, b"[") {
                let end = self.after(at);
                for inner in at..end {
                    if let Some(name) = self.word(inner) {
                        declare(name, inner, Value::Unknown);
                    }
                }
                at = end;
                if self.is(at, b"=") {
                    at = self.end_of_expression(at + 1);
                }
            } else {
                return;
            }
            if !self.is(at, b",") {
                return;
            }
            at += 1;
        }
    }

    fn end_of_type(&self, mut at: usize) -> usize {
        let mut angles = 0usize;
        while at < self.tokens.len() {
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
            at = if self.opens(at) {
                self.after(at)
            } else {
                at + 1
            };
        }
        at
    }

    /// The name that the function is bound to, if its parameters begin at `start` in `const name = …`.
    fn bound_name(&self, mut start: usize) -> &'a [u8] {
        if start > 0 && self.word(start - 1) == Some(b"async") {
            start -= 1;
        }
        if start >= 2 && self.is(start - 1, b"=") {
            self.word(start - 2).unwrap_or(b"")
        } else {
            b""
        }
    }

    fn declare_parameters(
        &self,
        open: usize,
        function: &'a [u8],
        scope: Range,
        declarations: &mut Vec<Declaration<'a>>,
    ) {
        for (index, (start, end)) in self.parts(open).into_iter().enumerate() {
            let mut declare = |name, at, value| {
                declarations.push(Declaration {
                    name,
                    at,
                    scope,
                    value,
                });
            };
            if let Some(name) = self.word(start) {
                declare(name, start, Value::Parameter { function, index });
                continue;
            }
            for inner in start..end {
                if let Some(name) = self.word(inner) {
                    declare(name, inner, Value::Unknown);
                }
            }
        }
    }

    fn declare_arrow(&self, arrow: usize, declarations: &mut Vec<Declaration<'a>>) {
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
            self.declare_parameters(open, self.bound_name(open), (open, end), declarations);
        } else if let Some(name) = self.word(arrow - 1) {
            let function = self.bound_name(arrow - 1);
            declarations.push(Declaration {
                name,
                at: arrow - 1,
                scope: (arrow - 1, end),
                value: Value::Parameter { function, index: 0 },
            });
        }
    }

    fn declare_function(&self, open: usize, declarations: &mut Vec<Declaration<'a>>) {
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
        let function = match before {
            Some(b"function") => self.bound_name(open - 1),
            Some(name) if open >= 2 && self.word(open - 2) == Some(b"function") => name,
            _ => b"",
        };
        self.declare_parameters(open, function, (open, self.after(body)), declarations);
    }

    /// What `name` stands for at `at`: of the declarations around it the innermost, and of those the last one before.
    fn declaration(&self, name: &[u8], at: usize) -> Option<&Declaration<'a>> {
        let around = self.declarations.iter().filter(|declaration| {
            declaration.name == name && declaration.scope.0 <= at && at < declaration.scope.1
        });
        around.min_by_key(|declaration| {
            let width = declaration.scope.1 - declaration.scope.0;
            let is_later = declaration.at > at;
            (width, is_later, declaration.at.abs_diff(at))
        })
    }

    fn call_at(&self, at: usize) -> Option<Vec<Range>> {
        let open = at + 1;
        if !self.is(open, b"(") || (at > 0 && self.word(at - 1) == Some(b"function")) {
            return None;
        }
        let close = self.partners[open];
        if close == usize::MAX || self.is(close + 1, b"{") {
            return None;
        }
        Some(self.parts(open))
    }

    fn fork_at(&self, at: usize) -> Option<Named> {
        let arguments = self.call_at(at)?;
        let path = self.path(*arguments.first()?, DEPTH, true)?;
        let folder = arguments
            .iter()
            .skip(1)
            .filter_map(|&options| self.object(options, DEPTH))
            .find_map(|object| self.property(object, b"cwd", at));
        Some(Named { path, folder })
    }

    fn setup_at(&self, at: usize) -> Option<Named> {
        let arguments = self.call_at(at)?;
        let object = self.object(*arguments.first()?, DEPTH)?;
        let path = self.property(object, b"exec", at)?;
        let folder = self.property(object, b"cwd", at);
        Some(Named { path, folder })
    }

    /// The `{` of the object that the expression is or names.
    fn object(&self, (start, end): Range, depth: u8) -> Option<usize> {
        if start >= end {
            return None;
        }
        if self.is(start, b"{") {
            return Some(start);
        }
        if depth == 0 || end != start + 1 {
            return None;
        }
        match self.declaration(self.word(start)?, start)?.value {
            Value::Initializer(range) => self.object(range, depth - 1),
            _ => None,
        }
    }

    /// The path that the property `key` of the object at `open` names.
    fn property(&self, open: usize, key: &[u8], at: usize) -> Option<Vec<u8>> {
        self.parts(open).into_iter().find_map(|(start, end)| {
            let is_key = self.tokens[start].text == key
                && matches!(self.tokens[start].kind, Kind::Word | Kind::Text);
            if !is_key {
                None
            } else if end == start + 1 {
                self.name(key, at, DEPTH, true)
            } else if self.is(start + 1, b":") {
                self.path((start + 2, end), DEPTH, true)
            } else {
                None
            }
        })
    }

    fn name(&self, name: &[u8], at: usize, depth: u8, follows_calls: bool) -> Option<Vec<u8>> {
        if depth == 0 {
            return None;
        }
        match self.declaration(name, at)?.value {
            Value::Initializer(range) => self.path(range, depth - 1, follows_calls),
            Value::Parameter { function, index } if follows_calls && !function.is_empty() => (0
                ..self.tokens.len())
                .filter(|&at| self.word(at) == Some(function) && !(at > 0 && self.is(at - 1, b".")))
                .filter_map(|at| self.call_at(at))
                .find_map(|arguments| self.path(*arguments.get(index)?, depth - 1, false)),
            _ => None,
        }
    }

    fn is_import_meta(&self, at: usize, property: &[u8]) -> bool {
        self.word(at) == Some(b"import")
            && self.is(at + 1, b".")
            && self.word(at + 2) == Some(b"meta")
            && self.is(at + 3, b".")
            && self.word(at + 4) == Some(property)
    }

    /// The path that an expression stands for. The folder of the module is `.`.
    fn path(&self, (start, mut end): Range, depth: u8, follows_calls: bool) -> Option<Vec<u8>> {
        let mut at = start;
        while at < end {
            if matches!(self.word(at), Some(b"as" | b"satisfies")) && at > start {
                end = at;
                break;
            }
            at = if self.opens(at) {
                self.after(at)
            } else {
                at + 1
            };
        }
        while end > start && self.is(end - 1, b"!") {
            end -= 1;
        }
        if end >= start + 2
            && self.is(end - 2, b".")
            && matches!(self.word(end - 1), Some(b"pathname" | b"href"))
        {
            end -= 2;
        }
        if start >= end {
            return None;
        }
        if end == start + 1 {
            let token = &self.tokens[start];
            return match token.kind {
                Kind::Text => Some(token.text.to_vec()),
                Kind::Word if token.text == b"__dirname" => Some(b".".to_vec()),
                Kind::Word => self.name(token.text, start, depth, follows_calls),
                _ => None,
            };
        }
        if end == start + 5
            && (self.is_import_meta(start, b"dirname") || self.is_import_meta(start, b"dir"))
        {
            return Some(b".".to_vec());
        }
        self.call(start, end, depth, follows_calls)
    }

    fn call(&self, start: usize, end: usize, depth: u8, follows_calls: bool) -> Option<Vec<u8>> {
        let is_new = self.word(start) == Some(b"new");
        let mut at = start + usize::from(is_new);
        let mut callee = Vec::new();
        loop {
            callee.push(self.word(at)?);
            at += 1;
            if !self.is(at, b".") {
                break;
            }
            at += 1;
        }
        if !self.is(at, b"(") || self.after(at) != end {
            return None;
        }
        let arguments = self.parts(at);
        let value = |range: Range| self.path(range, depth, follows_calls);
        let first = *arguments.first()?;
        if is_new {
            let is_beside_module = arguments.len() == 2
                && arguments[1].1 == arguments[1].0 + 5
                && self.is_import_meta(arguments[1].0, b"url");
            return (callee == [&b"URL"[..]] && is_beside_module)
                .then(|| value(first))
                .flatten();
        }
        match callee.as_slice() {
            [b"import", b"meta", b"resolve"] | [b"require", b"resolve"] => value(first),
            [.., b"fileURLToPath" | b"pathToFileURL"] => value(first),
            [.., joins @ (b"join" | b"resolve")] => {
                let mut joined: Vec<u8> = Vec::new();
                for range in arguments {
                    let part = value(range)?;
                    let restarts = *joins == b"resolve".as_slice() && part.starts_with(b"/");
                    if joined.is_empty() || restarts {
                        joined = part;
                        continue;
                    }
                    joined.push(b'/');
                    joined.extend_from_slice(part.strip_prefix(b"/").unwrap_or(&part));
                }
                (!joined.is_empty()).then_some(joined)
            }
            _ => None,
        }
    }
}

#[cfg(test)]
mod tests;
