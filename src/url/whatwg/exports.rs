//! What `module.c` and `module_mock.c` in `src/quickjs/glue` call. Their `ModuleUrl` and `ModuleMockUrl` are the memory of a [`Parsed`].

use core::mem::MaybeUninit;

use bun_core::{EncodedSlice, String};

use super::{Parsed, URL};

const _: () = assert!(size_of::<Parsed>() == 48 && align_of::<Parsed>() <= 8);

/// Writes to `storage` only if it returns true. [`URL__deinit`] ends what it wrote.
#[unsafe(no_mangle)]
extern "C" fn URL__fromString(
    storage: &mut MaybeUninit<Parsed>,
    text: &String,
    base: Option<&URL>,
) -> bool {
    let Some(url) = Parsed::from_string_with_base(text, base) else {
        return false;
    };
    storage.write(url);
    true
}

/// # Safety
/// [`URL__fromString`] wrote `url`, and nothing uses it any more.
#[unsafe(no_mangle)]
unsafe extern "C" fn URL__deinit(url: &mut MaybeUninit<Parsed>) {
    unsafe { url.assume_init_drop() }
}

#[unsafe(no_mangle)]
extern "C" fn URL__fileSystemPath(url: &Parsed) -> String {
    url.file_system_path()
}

/// Borrowed from `url`.
#[unsafe(no_mangle)]
extern "C" fn URL__queryWithLeadingQuestionMark(url: &Parsed) -> EncodedSlice<'_> {
    url.query_with_leading_question_mark()
}

#[unsafe(no_mangle)]
extern "C" fn URL__setQuery(url: &mut Parsed, query: &EncodedSlice<'_>) {
    url.set_query(*query)
}

#[unsafe(no_mangle)]
extern "C" fn URL__href(url: &Parsed) -> String {
    url.href()
}

#[unsafe(no_mangle)]
extern "C" fn URL__getFileURLString(path: &String) -> String {
    super::file_url_from_string(path)
}

#[unsafe(no_mangle)]
extern "C" fn URL__pathFromFileURL(url: &String) -> String {
    super::path_from_file_url(url)
}

#[unsafe(no_mangle)]
extern "C" fn URL__getHrefJoin(base: &String, relative: &String, exclude_fragment: bool) -> String {
    if exclude_fragment {
        super::join_without_fragment(base, relative)
    } else {
        super::join(base, relative)
    }
}
