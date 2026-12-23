//! A text that is made of parts with a type each, as `formatToParts` gives them.

#[derive(Default)]
pub struct Parts {
    pub(crate) text: String,
    kinds: Vec<(&'static str, usize)>,
    is_text_only: bool,
}

impl Parts {
    /// Keeps the text alone, without where its parts are.
    pub(crate) fn text_only() -> Self {
        Self {
            is_text_only: true,
            ..Self::default()
        }
    }

    pub(crate) fn push(&mut self, kind: &'static str, value: &str) {
        if value.is_empty() {
            return;
        }
        self.text.push_str(value);
        if !self.is_text_only {
            self.kinds.push((kind, self.text.len()));
        }
    }

    /// Adds to the last part if it has this type, so that digits make one part.
    pub(crate) fn extend(&mut self, kind: &'static str, value: char) {
        self.text.push(value);
        if self.is_text_only {
            return;
        }
        match self.kinds.last_mut() {
            Some(last) if last.0 == kind => last.1 = self.text.len(),
            _ => self.kinds.push((kind, self.text.len())),
        }
    }

    pub(crate) fn append(&mut self, other: &Parts) {
        let length = self.text.len();
        self.text.push_str(&other.text);
        self.kinds.extend(other.kinds.iter().map(|&(kind, end)| (kind, length + end)));
    }

    /// Adds the parts of `other` that stand between these two places of its text.
    pub(crate) fn append_between(&mut self, other: &Parts, (from, to): (usize, usize)) {
        let mut start = 0;
        for &(kind, end) in &other.kinds {
            if start >= from && end <= to {
                self.push(kind, &other.text[start..end]);
            }
            start = end;
        }
    }

    /// The same kind of text as this one, without a part.
    pub(crate) fn empty(&self) -> Self {
        Self {
            is_text_only: self.is_text_only,
            ..Self::default()
        }
    }

    pub fn into_text(self) -> String {
        self.text
    }

    /// The type and the text of every part, each followed by a NUL.
    pub fn into_list(self) -> String {
        let mut list = String::with_capacity(self.text.len() + self.kinds.len() * 12);
        let mut start = 0;
        for (kind, end) in self.kinds {
            list.push_str(kind);
            list.push('\0');
            list.push_str(&self.text[start..end]);
            list.push('\0');
            start = end;
        }
        list
    }
}

/// Which end of a range a part belongs to.
#[derive(Clone, Copy)]
pub(crate) enum Source {
    Shared,
    Start,
    End,
}

/// The parts of a range, as `formatRangeToParts` gives them.
#[derive(Default)]
pub struct Ranged {
    parts: Parts,
    /// The number of parts after each stretch of one source.
    sources: Vec<(Source, usize)>,
}

impl Ranged {
    pub(crate) fn add(&mut self, source: Source, write: impl FnOnce(&mut Parts)) {
        write(&mut self.parts);
        self.sources.push((source, self.parts.kinds.len()));
    }

    /// What `add` does, but a literal at the start or at the end of what is written belongs to both.
    pub(crate) fn add_between_literals(&mut self, source: Source, write: impl FnOnce(&mut Parts)) {
        let first = self.parts.kinds.len();
        write(&mut self.parts);
        let kinds = &self.parts.kinds[first..];
        let is_literal = |part: Option<&(&str, usize)>| part.is_some_and(|part| part.0 == "literal");
        let before = usize::from(is_literal(kinds.first()));
        let after = usize::from(kinds.len() > before && is_literal(kinds.last()));
        let (start, end) = (first + before, self.parts.kinds.len() - after);
        self.sources.extend([(Source::Shared, start), (source, end), (Source::Shared, end + after)]);
    }

    pub fn into_text(self) -> String {
        self.parts.text
    }

    /// The type, the text and the source of every part, each followed by a NUL. Literals that are next to each other are
    /// one part with the source of the first.
    pub fn into_list(self) -> String {
        let mut list = String::with_capacity(self.parts.text.len() + self.parts.kinds.len() * 24);
        let mut sources = self.sources.iter();
        let mut current = sources.next();
        let mut start = 0;
        let mut kinds = self.parts.kinds.iter().enumerate().peekable();
        while let Some((index, &(kind, mut end))) = kinds.next() {
            while current.is_some_and(|&(_, count)| count <= index) {
                current = sources.next();
            }
            let source = match current {
                Some((Source::Start, _)) => "startRange",
                Some((Source::End, _)) => "endRange",
                _ => "shared",
            };
            while kind == "literal"
                && let Some((_, &(_, next_end))) = kinds.next_if(|(_, next)| next.0 == "literal")
            {
                end = next_end;
            }
            for text in [kind, &self.parts.text[start..end], source] {
                list.push_str(text);
                list.push('\0');
            }
            start = end;
        }
        list
    }
}
