//! What code that is made from text (`eval`, `Function`) can name, read from the texts of the program.
//!
//! A program puts such code together from pieces, so a text is seldom a whole program, and most texts are none at all. Each
//! one is read by itself, and a name counts only where code could have it:
//!
//! | In a text | |
//! |---|---|
//! | `new File(`, `typeof File`, `File` alone | the global `File` |
//! | `File closed`, `a File`, `File ` | prose: in code two names never stand side by side, only a keyword and a name do |
//! | `x.File`, `{ File: 1 }`, `'File'` | a property, a key, a string |
//! | `globalThis.File`, `this['File']` | the global again |
//!
//! What this misses is left out, and throws an error that says so when the program asks for it.

use bun_core::strings;

const GLOBAL_OBJECTS: [&[u8]; 5] = [b"globalThis", b"global", b"self", b"window", b"this"];

/// The keywords that a name can follow on the same line. After `const` or `function` the name is a new one.
const BEFORE_A_NAME: [&[u8]; 16] = [
    b"await",
    b"case",
    b"default",
    b"delete",
    b"do",
    b"else",
    b"extends",
    b"in",
    b"instanceof",
    b"new",
    b"of",
    b"return",
    b"throw",
    b"typeof",
    b"void",
    b"yield",
];
const BEHIND_A_NAME: [&[u8]; 2] = [b"in", b"instanceof"];

/// The functions that load a module by its name.
const LOADERS: [&[u8]; 3] = [b"import", b"require", b"getBuiltinModule"];

/// The names in `text` that can be those of a global.
pub(crate) fn globals(text: &[u8]) -> impl Iterator<Item = &[u8]> {
    places(text)
        .filter(Place::can_be_global)
        .map(|place| place.name)
}

/// What the code in `text` reads from the global `holder`, `Bun` or `process`: a name, or `None` where it does something
/// else with the object.
pub(crate) fn members<'a>(
    text: &'a [u8],
    holder: &'a [u8],
) -> impl Iterator<Item = Option<&'a [u8]>> {
    places(text)
        .filter(move |place| place.name == holder && place.can_be_global())
        .map(|place| {
            let behind = place.behind.trim_ascii_start();
            let member = behind.strip_prefix(b"?.").or(behind.strip_prefix(b"."))?;
            let name = leading_name(member.trim_ascii_start());
            (!name.is_empty()).then_some(name)
        })
}

/// The modules that the code in `text` loads: the name of one, or `None` for a name that the text does not have. `require`
/// is there only for the code of a direct `eval`, which `has_require` says.
pub(crate) fn loads(text: &[u8], has_require: bool) -> impl Iterator<Item = Option<&[u8]>> {
    places(text)
        .filter(move |place| {
            LOADERS.contains(&place.name)
                && (has_require || place.name != b"require")
                && !place.is_prose()
        })
        .filter_map(|place| {
            let behind = place.behind.trim_ascii_start();
            if behind.is_empty() {
                return Some(None);
            }
            let argument = behind.strip_prefix(b"(")?.trim_ascii_start();
            Some(quoted(argument))
        })
}

/// What stands between two quotes in `text`, without a look at which of them opens a string.
pub(crate) fn quoted_names(text: &[u8]) -> impl Iterator<Item = &[u8]> {
    text.split(|&byte| is_quote(byte)).skip(1)
}

/// The argument of a call that is `text`, if it is one string and nothing else: `)` or `,` follows it. Anything else, such
/// as `'' + name` or a text that ends here, is a name that the text does not have.
fn quoted(text: &[u8]) -> Option<&[u8]> {
    let (&quote, rest) = text.split_first()?;
    let end = strings::index_of_char_usize(rest, quote)?;
    let name = &rest[..end];
    let behind = rest[end + 1..].trim_ascii_start();
    let is_whole = matches!(behind.first(), Some(b')' | b','));
    (is_quote(quote) && is_whole && !strings::contains_char(name, b'$')).then_some(name)
}

fn is_quote(byte: u8) -> bool {
    matches!(byte, b'"' | b'\'' | b'`')
}

/// A part of a name. What is outside of ASCII counts as a letter, so that no name begins or ends beside it.
fn is_of_name(byte: u8) -> bool {
    byte.is_ascii_alphanumeric() || matches!(byte, b'_' | b'$') || !byte.is_ascii()
}

fn leading_name(text: &[u8]) -> &[u8] {
    let end = text.iter().position(|&byte| !is_of_name(byte));
    &text[..end.unwrap_or(text.len())]
}

fn trailing_name(text: &[u8]) -> &[u8] {
    let start = text.iter().rposition(|&byte| !is_of_name(byte));
    &text[start.map_or(0, |at| at + 1)..]
}

/// A name in a text, with what stands before and behind it.
struct Place<'a> {
    before: &'a [u8],
    name: &'a [u8],
    behind: &'a [u8],
    /// A `?` stands somewhere before the name.
    follows_question: bool,
}

fn places(text: &[u8]) -> impl Iterator<Item = Place<'_>> {
    let question = strings::index_of_char_usize(text, b'?');
    let mut at = 0;
    core::iter::from_fn(move || {
        loop {
            at += text[at..].iter().position(|&byte| is_of_name(byte))?;
            let start = at;
            let name = leading_name(&text[start..]);
            at += name.len();
            if name.is_ascii() && !name[0].is_ascii_digit() {
                return Some(Place {
                    before: &text[..start],
                    name,
                    behind: &text[at..],
                    follows_question: question.is_some_and(|first| first < start),
                });
            }
        }
    })
}

impl Place<'_> {
    /// Beside the name stands another word on the same line, or the text is this name as the beginning of a sentence.
    fn is_prose(&self) -> bool {
        let is_blank = |byte: &u8| matches!(byte, b' ' | b'\t');
        let before = &self.before[..self.before.len() - count_blanks(self.before.iter().rev())];
        let behind = &self.behind[count_blanks(self.behind.iter())..];
        let word_before = trailing_name(before);
        let word_behind = leading_name(behind);
        let begins_a_sentence =
            before.is_empty() && behind.is_empty() && self.behind.first().is_some_and(is_blank);
        begins_a_sentence
            || (!word_before.is_empty() && !BEFORE_A_NAME.contains(&word_before))
            || (!word_behind.is_empty() && !BEHIND_A_NAME.contains(&word_behind))
    }

    fn can_be_global(&self) -> bool {
        if self.is_prose() {
            return false;
        }
        let before = self.before.trim_ascii_end();
        if let Some(object) = before.strip_suffix(b".")
            && !object.ends_with(b"..")
        {
            return is_global_object(object.strip_suffix(b"?").unwrap_or(object));
        }
        if let (Some(&quote), Some(&end)) = (self.before.last(), self.behind.first())
            && quote == end
            && is_quote(quote)
        {
            let key = self.before[..self.before.len() - 1].trim_ascii_end();
            return key.strip_suffix(b"[").is_some_and(|object| {
                is_global_object(object.strip_suffix(b"?.").unwrap_or(object))
            });
        }
        let is_key = self.behind.trim_ascii_start().starts_with(b":");
        !is_key || self.follows_question || trailing_name(before) == b"case"
    }
}

fn count_blanks<'a>(bytes: impl Iterator<Item = &'a u8>) -> usize {
    bytes
        .take_while(|byte| matches!(byte, b' ' | b'\t'))
        .count()
}

/// Whether the expression that ends `text` is the global object, or can be it.
fn is_global_object(text: &[u8]) -> bool {
    GLOBAL_OBJECTS.contains(&trailing_name(text.trim_ascii_end()))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn names_file(text: &str) -> bool {
        globals(text.as_bytes()).any(|name| name == b"File")
    }

    #[test]
    fn a_global_counts_where_code_can_have_its_name() {
        for text in [
            "File",
            "new File([], 'x')",
            "return File",
            "x instanceof File",
            "File instanceof Function",
            "typeof File === 'function'",
            "a?File:b",
            "f(File)",
            "[...File]",
            "x =\nFile\nnext()",
            "switch (x) { case File: }",
            "case File :",
            "{ File, x }",
            " File(",
            "globalThis.File",
            "globalThis?.File",
            "this . File",
            "self['File']",
            "window?.[\"File\"]",
        ] {
            assert!(names_file(text), "{text}");
        }
    }

    #[test]
    fn prose_and_properties_are_no_globals() {
        for text in [
            "File ",
            "File closed: ",
            "the File",
            "No such file. File",
            "3 File",
            "File: ",
            "{ File: 1 }",
            "x.File",
            "x?.File",
            ".File(",
            "'File'",
            "x[`File`]",
            "class File {}",
            "const File = 1",
            "\u{fc}File",
            "FileReader",
        ] {
            assert!(!names_file(text), "{text}");
        }
    }

    #[test]
    fn the_members_of_an_object_are_read_one_by_one() {
        let read = |text: &'static str| members(text.as_bytes(), b"Bun").collect::<Vec<_>>();
        assert_eq!(read("return Bun.serve"), [Some(&b"serve"[..])]);
        assert_eq!(read("Bun ?. file"), [Some(&b"file"[..])]);
        assert_eq!(read("const { file } = Bun"), [None]);
        assert_eq!(read("Bun['file']"), [None]);
        assert_eq!(read("x.Bun.file"), []);
        assert_eq!(read("the Bun runtime"), []);
    }

    #[test]
    fn code_loads_a_module_where_it_calls_a_loader() {
        let read = |text: &'static str| loads(text.as_bytes(), true).collect::<Vec<_>>();
        assert_eq!(read("await import('node:fs')"), [Some(&b"node:fs"[..])]);
        assert_eq!(read("require ( `fs` )"), [Some(&b"fs"[..])]);
        assert_eq!(read("process.getBuiltinModule(\"os\")"), [Some(&b"os"[..])]);
        assert_eq!(
            read("import( 'node:fs' , { with: {} })"),
            [Some(&b"node:fs"[..])]
        );
        for text in [
            "import(name)",
            "import('' + name)",
            "require('node:' + name)",
            "import('node:fs'",
            "import(`node:${name}`)",
            "return import(",
            "require",
        ] {
            assert_eq!(read(text), [None], "{text}");
        }
        for text in [
            "decorate it (@Service) or import ",
            "] require an adapter",
            "import x from 'fs'",
            "importer('fs')",
        ] {
            assert_eq!(read(text), [], "{text}");
        }
        assert_eq!(loads(b"require('fs')", false).count(), 0);
        assert_eq!(loads(b"import('fs')", false).count(), 1);
    }
}
