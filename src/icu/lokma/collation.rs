//! `Intl.Collator` and `localeCompare` in the languages that do not have CLDR's root order, which `bun_collation.rs` has.

use super::locale::{self, Entry, OWN, best_available, divide, first_known, to_icu, to_tag, with_scriptless};
use super::recent::{Recent, is_concat};
use super::text::{joined, owned, to_text};
use super::{Failed, run};
use crate::common::maps::Set;
use crate::common::memory::{
    Appendable, best_effort, get_or_try_init, try_box, try_concat, try_extend_from_slice, try_push,
};
use crate::common::sorting::sort_in_place;
use crate::common::uenum::StringEnumeration;
use crate::common::uloc_keytype::ulocimp_to_bcp_type;
use crate::common::utypes::{U_MISSING_RESOURCE_ERROR, UErrorCode};
use crate::i18n::coll::{self, AvailableLocales};
use crate::i18n::rulebasedcollator::RuleBasedCollator;
use crate::i18n::ucol_res;
use crate::i18n::unicode::ucol::*;
use std::cell::RefCell;
use std::sync::{OnceLock, RwLock};

/// What a call asks for. -1 is "not said".
pub struct Request<'a> {
    /// Canonical tags, each followed by a NUL.
    pub tags: &'a [u8],
    /// The option `collation`, or empty.
    pub collation: &'a [u8],
    pub is_search: bool,
    pub is_numeric: i8,
    /// 0 for "false", 1 for "lower", 2 for "upper".
    pub case_first: i8,
}

/// What it gets.
#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct Resolved {
    /// The number of the locale, with `OWN` for the root order.
    pub locale: u32,
    pub is_numeric: bool,
    pub case_first: i8,
    /// What the option `ignorePunctuation` is if it is not said.
    pub ignores_punctuation: bool,
}

fn available() -> &'static Set<String> {
    static AVAILABLE: OnceLock<Set<String>> = OnceLock::new();
    static NOTHING: OnceLock<Set<String>> = OnceLock::new();
    get_or_try_init(&AVAILABLE, || {
        let locales = AvailableLocales::load().ok_or(U_MISSING_RESOURCE_ERROR)?;
        let ids = (0..locales.count()).filter_map(|index| locales.get(index));
        with_scriptless(ids.filter_map(|id| to_tag(id.to_bytes()).ok()))
    })
    .unwrap_or_else(|_| NOTHING.get_or_init(Set::default))
}

/// Whether `Intl.Collator.supportedLocalesOf` keeps this tag.
pub fn is_supported(tag: &[u8]) -> bool {
    run(|| {
        let tag = std::str::from_utf8(tag).ok().and_then(locale::canonical);
        let Some(tag) = tag else {
            return Ok(false);
        };
        Ok(best_available(available(), divide(&tag)?.0).is_some())
    })
    .unwrap_or(false)
}

fn names(mut values: impl StringEnumeration) -> Result<Vec<String>, UErrorCode> {
    let mut result = Vec::new();
    while let Some(item) = values.next()? {
        let mut name = locale::item_text(item)?;
        if let Some(bcp) = ulocimp_to_bcp_type(b"collation", name.as_bytes()) {
            name = owned(bcp.to_str().unwrap_or_default())?;
        }
        if !matches!(name.as_str(), "standard" | "search") {
            try_push(&mut result, name)?;
        }
    }
    Ok(result)
}

/// The collations of a locale beside its standard one.
pub(super) fn collations(base: &str) -> Result<Vec<String>, UErrorCode> {
    names(ucol_res::keyword_values_for_locale(&to_icu(base)?)?)
}

pub fn supported_collations() -> Result<Vec<String>, Failed> {
    run(|| {
        let mut result = names(ucol_res::keyword_values()?)?;
        try_push(&mut result, owned("emoji")?)?;
        try_push(&mut result, owned("eor")?)?;
        sort_in_place(&mut result);
        result.dedup();
        Ok(result)
    })
}

const CASE_FIRST: [&str; 3] = ["false", "lower", "upper"];

impl Request<'_> {
    fn flags(&self) -> [u8; 3] {
        [self.is_search.into(), self.is_numeric as u8, self.case_first as u8]
    }
}

thread_local! {
    static RESOLVED: RefCell<Recent<Vec<u8>, Resolved>> = const { RefCell::new(Recent::new()) };
}

pub fn resolve(request: &Request<'_>) -> Result<Resolved, Failed> {
    let flags = request.flags();
    let key: [&[u8]; 4] = [&flags, request.collation, b"\0", request.tags];
    if let Some(known) = RESOLVED.with_borrow_mut(|resolved| resolved.find(|known| is_concat(known, &key))) {
        return Ok(*known);
    }
    let result = resolve_anew(request)?;
    RESOLVED.with_borrow_mut(|resolved| best_effort(|| resolved.add(try_concat(&key)?, result)));
    Ok(result)
}

fn resolve_anew(request: &Request<'_>) -> Result<Resolved, Failed> {
    run(|| {
        let (base, keywords) = match first_known(available(), request.tags)? {
            Some(known) => known,
            None => (locale::default_tag()?, Vec::new()),
        };
        let keyword = |name: &str| keywords.iter().find(|(key, _)| key == name).map(|(_, value)| value.as_str());
        let mut additions = Vec::new();

        let option;
        let mut collation = "";
        if request.is_search {
            collation = "search";
        } else {
            let known = collations(&base).unwrap_or_default();
            if let Some(asked) = keyword("co").filter(|asked| known.iter().any(|name| name == asked)) {
                collation = asked;
            }
            option = locale::current(b"collation", request.collation)?;
            if known.contains(&option) && option != collation {
                collation = &option;
            } else if !collation.is_empty() {
                additions.add_all(b"-co-");
                additions.add_all(collation.as_bytes());
            }
        }

        let mut case_first = 0;
        if let Some(asked) = keyword("kf").and_then(|asked| CASE_FIRST.iter().position(|name| *name == asked)) {
            case_first = asked as i8;
            if request.case_first < 0 || request.case_first == case_first {
                try_extend_from_slice(&mut additions, b"-kf-")?;
                try_extend_from_slice(&mut additions, CASE_FIRST.get(asked).copied().unwrap_or_default().as_bytes())?;
            }
        }
        if request.case_first >= 0 {
            case_first = request.case_first;
        }

        let mut is_numeric = false;
        if let Some(asked) = keyword("kn").filter(|asked| matches!(*asked, "" | "true" | "false")) {
            is_numeric = asked != "false";
            if request.is_numeric < 0 || (request.is_numeric != 0) == is_numeric {
                try_extend_from_slice(&mut additions, if is_numeric { b"-kn" } else { b"-kn-false" })?;
            }
        }
        if request.is_numeric >= 0 {
            is_numeric = request.is_numeric != 0;
        }

        let mut icu = to_icu(&base)?;
        let u = if base.contains("-u-") { "" } else { "-u" };
        if !collation.is_empty() {
            icu = to_icu(&joined(&[&base, u, "-co-", collation])?)?;
        }
        let extended;
        let tag = if additions.is_empty() {
            base.as_str()
        } else {
            extended = to_text(try_concat(&[base.as_bytes(), u.as_bytes(), &additions])?);
            &extended
        };
        let is_root = matches!(base.as_str(), "en" | "en-US") && (collation.is_empty() || request.is_search) && !super::reads_files();
        let ignores_punctuation =
            !is_root && coll::open(&icu)?.attribute(UCOL_ALTERNATE_HANDLING)? == UCOL_SHIFTED;
        let id = locale::intern(Entry::of_collator(tag, &base, &icu, if request.is_search { "" } else { collation }))?;
        Ok(Resolved {
            locale: if is_root { id | OWN } else { id & !OWN },
            is_numeric,
            case_first,
            ignores_punctuation,
        })
    })
}

/// The collators that are open, which stay for as long as the process runs: there is one for each locale and setting.
static OPEN: RwLock<Vec<(u32, &'static RuleBasedCollator)>> = RwLock::new(Vec::new());

/// The collator of `settings`, whose bits from `shift` on are the number of its locale. `set` gives it its attributes.
///
/// A cut leaves this function out by its name (`src/lokma/cut/conditions.txt`) where no language is asked for.
#[inline(never)]
pub(crate) fn collator(
    settings: u32,
    shift: u32,
    set: impl FnOnce(&mut RuleBasedCollator) -> Result<(), UErrorCode>,
) -> Option<&'static RuleBasedCollator> {
    let find = |open: &[(u32, &'static RuleBasedCollator)]| open.iter().find(|(known, _)| *known == settings).map(|&(_, it)| it);
    if let Some(known) = find(&OPEN.read().ok()?) {
        return Some(known);
    }
    let icu = match settings >> shift {
        0 => b"en_US".as_slice(),
        id => locale::entry(id)?.icu,
    };
    let made = run(|| {
        let mut collator = coll::open(icu)?;
        set(&mut collator)?;
        try_box(collator)
    });
    let made = made.ok()?;
    let mut open = OPEN.write().ok()?;
    if let Some(known) = find(&open) {
        return Some(known);
    }
    run(|| open.reserve_append(1)).ok()?;
    let made: &'static RuleBasedCollator = Box::leak(made);
    open.add((settings, made));
    Some(made)
}
