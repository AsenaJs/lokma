//! The tokens of JavaScript and TypeScript, as far as the reading of calls needs them: comments are dropped, and strings,
//! templates and regular expressions are one token each, so that no bracket or name in them counts.

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub(crate) enum Kind {
    Word,
    /// A string, or a template without `${}`. Its text is what stands between the quotes.
    Text,
    /// A string with a `\`, a template with `${}`, a regular expression.
    Opaque,
    Punctuator,
}

#[derive(Debug)]
pub(crate) struct Token<'a> {
    pub(crate) kind: Kind,
    pub(crate) text: &'a [u8],
    pub(crate) begins_line: bool,
}

const LONG_PUNCTUATORS: [&[u8]; 28] = [
    b"===", b"!==", b"...", b"**=", b"&&=", b"||=", b"??=", b"=>", b"==", b"!=", b"<=", b">=",
    b"&&", b"||", b"??", b"?.", b"++", b"--", b"+=", b"-=", b"*=", b"/=", b"%=", b"&=", b"|=",
    b"^=", b"**", b"<<",
];

const BEFORE_EXPRESSION: [&[u8]; 14] = [
    b"return",
    b"typeof",
    b"instanceof",
    b"in",
    b"of",
    b"new",
    b"delete",
    b"void",
    b"throw",
    b"case",
    b"do",
    b"else",
    b"yield",
    b"await",
];

struct Reader<'a> {
    source: &'a [u8],
    at: usize,
    /// The first template that did not end. From there on a backtick begins none: trying each one again would read the rest
    /// of the text once for each.
    unended_from: usize,
}

fn is_word(byte: u8) -> bool {
    byte.is_ascii_alphanumeric() || matches!(byte, b'_' | b'$') || byte >= 0x80
}

impl<'a> Reader<'a> {
    fn peek(&self, ahead: usize) -> u8 {
        self.source.get(self.at + ahead).copied().unwrap_or(0)
    }

    /// Passes white space and comments. Gives whether a line ended in them.
    fn skip(&mut self) -> bool {
        let mut ended_line = false;
        while self.at < self.source.len() {
            let byte = self.peek(0);
            if byte.is_ascii_whitespace() {
                ended_line |= byte == b'\n';
                self.at += 1;
            } else if byte == b'/' && self.peek(1) == b'/' {
                while self.at < self.source.len() && self.peek(0) != b'\n' {
                    self.at += 1;
                }
            } else if byte == b'/' && self.peek(1) == b'*' {
                self.at += 2;
                while self.at < self.source.len() && !(self.peek(0) == b'*' && self.peek(1) == b'/')
                {
                    ended_line |= self.peek(0) == b'\n';
                    self.at += 1;
                }
                self.at = (self.at + 2).min(self.source.len());
            } else {
                break;
            }
        }
        ended_line
    }

    /// The string that begins here. `None` if its line ends first: a quote in the text of JSX.
    fn string(&mut self, quote: u8) -> Option<(Kind, &'a [u8])> {
        let mut at = self.at + 1;
        let mut kind = Kind::Text;
        while at < self.source.len() {
            match self.source[at] {
                b'\\' => {
                    kind = Kind::Opaque;
                    at += 1;
                }
                b'\n' => return None,
                byte if byte == quote => {
                    let text = &self.source[self.at + 1..at];
                    self.at = at + 1;
                    return Some((kind, text));
                }
                _ => {}
            }
            at += 1;
        }
        None
    }

    fn template(&mut self, depth: u8) -> Option<(Kind, &'a [u8])> {
        let start = self.at;
        if start >= self.unended_from {
            return None;
        }
        self.at += 1;
        let mut kind = Kind::Text;
        loop {
            if self.at >= self.source.len() {
                self.unended_from = self.unended_from.min(start);
                break;
            }
            match self.peek(0) {
                b'\\' => {
                    kind = Kind::Opaque;
                    self.at += 2;
                }
                b'`' => {
                    self.at += 1;
                    return Some((kind, &self.source[start + 1..self.at - 1]));
                }
                b'$' if self.peek(1) == b'{' => {
                    let Some(deeper) = depth.checked_sub(1) else {
                        break;
                    };
                    kind = Kind::Opaque;
                    self.at += 2;
                    self.substitution(deeper);
                }
                _ => self.at += 1,
            }
        }
        self.at = start;
        None
    }

    fn substitution(&mut self, depth: u8) {
        let mut open = 0usize;
        let mut previous = None;
        loop {
            self.skip();
            let Some((kind, text)) = self.token(previous, depth) else {
                return;
            };
            if kind == Kind::Punctuator && text == b"{" {
                open += 1;
            } else if kind == Kind::Punctuator && text == b"}" {
                if open == 0 {
                    return;
                }
                open -= 1;
            }
            previous = Some((kind, text));
        }
    }

    fn regular_expression(&mut self) -> Option<&'a [u8]> {
        let mut at = self.at + 1;
        let mut is_in_class = false;
        while at < self.source.len() {
            match self.source[at] {
                b'\\' => at += 1,
                b'\n' => return None,
                b'[' => is_in_class = true,
                b']' => is_in_class = false,
                b'/' if !is_in_class => {
                    let text = &self.source[self.at..=at];
                    self.at = at + 1;
                    return Some(text);
                }
                _ => {}
            }
            at += 1;
        }
        None
    }

    /// The token that begins here, after `previous`.
    fn token(&mut self, previous: Option<(Kind, &[u8])>, depth: u8) -> Option<(Kind, &'a [u8])> {
        let byte = *self.source.get(self.at)?;
        let start = self.at;
        if is_word(byte) {
            while self.at < self.source.len() && is_word(self.peek(0)) {
                self.at += 1;
            }
            return Some((Kind::Word, &self.source[start..self.at]));
        }
        let quoted = match byte {
            b'\'' | b'"' => self.string(byte),
            b'`' => self.template(depth),
            _ => None,
        };
        if quoted.is_some() {
            return quoted;
        }
        let takes_expression = match previous {
            None => true,
            Some((Kind::Punctuator, b"}")) => self.peek(1) != b'>',
            Some((Kind::Punctuator, text)) => !matches!(text, b")" | b"]" | b"<"),
            Some((Kind::Word, text)) => BEFORE_EXPRESSION.contains(&text),
            Some(_) => false,
        };
        if byte == b'/'
            && takes_expression
            && let Some(text) = self.regular_expression()
        {
            return Some((Kind::Opaque, text));
        }
        let rest = &self.source[start..];
        let long = LONG_PUNCTUATORS.iter().find(|long| rest.starts_with(long));
        self.at += long.map_or(1, |long| long.len());
        Some((Kind::Punctuator, &self.source[start..self.at]))
    }
}

pub(crate) fn tokens(source: &[u8]) -> Vec<Token<'_>> {
    let mut reader = Reader {
        source,
        at: 0,
        unended_from: usize::MAX,
    };
    let mut tokens: Vec<Token<'_>> = Vec::new();
    loop {
        let begins_line = reader.skip();
        let previous = tokens.last().map(|token| (token.kind, token.text));
        let Some((kind, text)) = reader.token(previous, 8) else {
            return tokens;
        };
        tokens.push(Token {
            kind,
            text,
            begins_line,
        });
    }
}
