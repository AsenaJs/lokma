//! The paths that an expression may stand for, as the text shows them.

use crate::declare::Value;
use crate::{Kind, Module, Range};

/// How many paths one expression, or calls one function, may stand for.
pub(crate) const PATHS: usize = 256;

/// How many names are followed from one use.
const DEPTH: u8 = 4;

#[derive(Clone, PartialEq, Eq)]
pub(crate) struct Path {
    pub(crate) text: Vec<u8>,
    /// It hangs on the module, or begins at the root: the folder that a process starts in does not move it.
    pub(crate) is_anchored: bool,
}

/// Empty if the expression cannot be followed.
pub(crate) type Paths = Vec<Path>;

fn add(paths: &mut Paths, more: impl IntoIterator<Item = Path>) {
    for path in more {
        if paths.len() < PATHS && !paths.contains(&path) {
            paths.push(path);
        }
    }
}

fn anchored(mut paths: Paths) -> Paths {
    for path in &mut paths {
        path.is_anchored = true;
    }
    paths
}

/// The folder of the module.
fn own_folder() -> Paths {
    vec![Path {
        text: b".".to_vec(),
        is_anchored: true,
    }]
}

fn join(head: &Path, part: &Path, restarts: bool) -> Path {
    if restarts && part.is_anchored {
        return part.clone();
    }
    let below = part.text.strip_prefix(b"/").unwrap_or(&part.text);
    Path {
        text: [head.text.as_slice(), b"/", below].concat(),
        is_anchored: head.is_anchored || part.is_anchored,
    }
}

/// How the parameters that an expression hangs on are followed.
pub(crate) struct Follow<'a, 'c> {
    /// The one call, of the function that is declared there, whose arguments its parameters stand for.
    call: Option<(usize, &'c [Range])>,
    /// Whether a parameter of another function is followed, to what all of its calls give it.
    follows_calls: bool,
    /// The first function whose parameter was followed to all of its calls.
    pub(crate) met: Option<(&'a [u8], usize)>,
}

impl<'a, 'c> Follow<'a, 'c> {
    pub(crate) fn all_calls() -> Self {
        Follow {
            call: None,
            follows_calls: true,
            met: None,
        }
    }

    pub(crate) fn one_call(function: usize, arguments: &'c [Range]) -> Self {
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

impl<'a> Module<'a> {
    /// The paths that the expression in `range` may stand for. The folder of the module is `.`.
    pub(crate) fn path(&self, range: Range, follow: &mut Follow<'a, '_>) -> Paths {
        self.expression(range, DEPTH, follow)
    }

    /// The `{` of the object that the expression is or names.
    pub(crate) fn object(&self, mut range: Range) -> Option<usize> {
        for _ in 0..DEPTH {
            let (start, end) = range;
            if start >= end {
                return None;
            }
            if self.is(start, b"{") {
                return Some(start);
            }
            if end != start + 1 {
                return None;
            }
            match self.value(self.word(start)?, start)? {
                Value::Initializer(initializer) => range = initializer,
                _ => return None,
            }
        }
        None
    }

    /// The paths that the property `key` of the object at `open` names, if the object has it. A shorthand is read at `at`.
    pub(crate) fn property(
        &self,
        open: usize,
        key: &[u8],
        at: usize,
        follow: &mut Follow<'a, '_>,
    ) -> Option<Paths> {
        self.parts(open).into_iter().find_map(|(start, end)| {
            let is_key = self.tokens[start].text == key
                && matches!(self.tokens[start].kind, Kind::Word | Kind::Text);
            if !is_key {
                None
            } else if end == start + 1 {
                Some(self.name(key, at, DEPTH, follow))
            } else if self.is(start + 1, b":") {
                Some(self.path((start + 2, end), follow))
            } else {
                None
            }
        })
    }

    fn name(&self, name: &[u8], at: usize, depth: u8, follow: &mut Follow<'a, '_>) -> Paths {
        let mut paths = Vec::new();
        if depth == 0 {
            return paths;
        }
        match self.value(name, at) {
            Some(Value::Initializer(range)) => return self.expression(range, depth - 1, follow),
            Some(Value::Parameter {
                function: Some(function),
                index,
            }) => match follow.call {
                Some((of, arguments)) if of == function.1 => {
                    if let Some(&argument) = arguments.get(index) {
                        return self.expression(argument, depth - 1, &mut Follow::at_a_call());
                    }
                }
                _ if follow.follows_calls => {
                    follow.met.get_or_insert(function);
                    let calls = self.calls_named(function.0);
                    for arguments in calls.get(&function.1).into_iter().flatten() {
                        if let Some(&argument) = arguments.get(index) {
                            let given =
                                self.expression(argument, depth - 1, &mut Follow::at_a_call());
                            add(&mut paths, given);
                        }
                    }
                }
                _ => {}
            },
            _ => {}
        }
        paths
    }

    fn is_import_meta(&self, at: usize, property: &[u8]) -> bool {
        self.word(at) == Some(b"import")
            && self.is(at + 1, b".")
            && self.word(at + 2) == Some(b"meta")
            && self.is(at + 3, b".")
            && self.word(at + 4) == Some(property)
    }

    fn expression(&self, (start, mut end): Range, depth: u8, follow: &mut Follow<'a, '_>) -> Paths {
        let mut at = start;
        while at < end {
            if matches!(self.word(at), Some(b"as" | b"satisfies")) && at > start {
                end = at;
                break;
            }
            at = self.step(at);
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
            return Vec::new();
        }
        if end == start + 1 {
            let token = &self.tokens[start];
            return match token.kind {
                Kind::Text => vec![Path {
                    text: token.text.to_vec(),
                    is_anchored: token.text.starts_with(b"/"),
                }],
                Kind::Word if token.text == b"__dirname" => own_folder(),
                Kind::Word => self.name(token.text, start, depth, follow),
                _ => Vec::new(),
            };
        }
        if end == start + 5
            && (self.is_import_meta(start, b"dirname") || self.is_import_meta(start, b"dir"))
        {
            return own_folder();
        }
        self.call(start, end, depth, follow)
    }

    fn call(&self, start: usize, end: usize, depth: u8, follow: &mut Follow<'a, '_>) -> Paths {
        let is_new = self.word(start) == Some(b"new");
        let mut at = start + usize::from(is_new);
        let mut callee = Vec::new();
        while let Some(word) = self.word(at) {
            callee.push(word);
            at += 1;
            if !self.is(at, b".") {
                break;
            }
            at += 1;
        }
        if callee.is_empty() || !self.is(at, b"(") || self.after(at) != end {
            return Vec::new();
        }
        let arguments = self.parts(at);
        let Some(&first) = arguments.first() else {
            return Vec::new();
        };
        if is_new {
            let is_beside_module = arguments.len() == 2
                && arguments[1].1 == arguments[1].0 + 5
                && self.is_import_meta(arguments[1].0, b"url");
            return match callee == [&b"URL"[..]] && is_beside_module {
                true => anchored(self.expression(first, depth, follow)),
                false => Vec::new(),
            };
        }
        match callee.as_slice() {
            [b"import", b"meta", b"resolve"]
            | [b"require", b"resolve"]
            | [.., b"fileURLToPath" | b"pathToFileURL"] => {
                anchored(self.expression(first, depth, follow))
            }
            [.., joins @ (b"join" | b"resolve")] => {
                let restarts = *joins == b"resolve".as_slice();
                let mut joined = self.expression(first, depth, follow);
                for &range in &arguments[1..] {
                    let parts = self.expression(range, depth, follow);
                    let mut longer = Vec::new();
                    for head in &joined {
                        add(
                            &mut longer,
                            parts.iter().map(|part| join(head, part, restarts)),
                        );
                    }
                    joined = longer;
                }
                match restarts {
                    true => anchored(joined),
                    false => joined,
                }
            }
            _ => Vec::new(),
        }
    }
}
