//! `ResolveLocale`: which locale of ICU a list of requested ones gets, with its calendar and its digits.
//!
//! A resolved locale is a number. 0 is `en-US` without anything of its own, which `bun_intl` formats without ICU, and so
//! are the numbers with `OWN`. There is one number for each resolved locale, so there are not more than ICU has.

use super::recent::{Recent, is_concat};
use super::text::{joined, leaked, owned, to_text, utf16_string};
use super::{Failed, run};
use crate::common::charstr::ByteSink;
use crate::common::cstring::split_once;
use crate::common::locavailable::{uloc_count_available, uloc_get_available};
use crate::common::locid::Locale;
use crate::common::maps::Set;
use crate::common::memory::{
    best_effort, get_or_try_init, try_collect, try_concat, try_extend, try_extend_from_slice, try_push,
    try_set_insert, try_to_vec,
};
use crate::common::sorting::sort_in_place;
use crate::common::uenum::{Item, StringEnumeration};
use crate::common::uloc::ulocimp_canonicalize;
use crate::common::uloc_keytype::{ulocimp_to_bcp_type, ulocimp_to_legacy_type};
use crate::common::uloc_tag::{ulocimp_for_language_tag, ulocimp_to_language_tag_to};
use crate::common::utypes::{U_MISSING_RESOURCE_ERROR, UErrorCode};
use crate::i18n::calendar::CalendarType;
use crate::i18n::numsys::NumberingSystem;
use crate::sys::engine::locale_of_process;
use std::cell::RefCell;
use std::sync::{OnceLock, RwLock};

/// Set in the number of a locale that `bun_intl` formats.
pub const OWN: u32 = 1 << 31;

/// Which keywords count.
#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Keywords {
    None,
    Numbers,
    Dates,
}

/// What a call asks for.
#[derive(Clone, Copy)]
pub struct Request<'a> {
    /// Canonical tags, each followed by a NUL.
    pub tags: &'a [u8],
    pub keywords: Keywords,
    /// The options of these names, or empty.
    pub numbering: &'a [u8],
    pub calendar: &'a [u8],
    /// The option `hourCycle`, 1 to 4 for `h11` to `h24`, or 0.
    pub hour_cycle: u8,
    pub has_hour12: bool,
}

#[derive(Clone, Copy, PartialEq, Eq)]
pub(super) struct Entry<'a> {
    /// What `resolvedOptions` says.
    tag: &'a str,
    /// The tag without keywords.
    pub(super) base: &'a str,
    /// The locale in ICU's form with its digits, and with its calendar if the request says one: for `uz-Arab-AF`, ICU has
    /// another pattern for the calendar that the region has by itself.
    pub(super) icu: &'a [u8],
    pub(super) numbering: &'a str,
    pub(super) calendar: &'a str,
}

impl<'a> Entry<'a> {
    /// `collation` stands in the place of the digits, which a collator does not have.
    pub(super) const fn of_collator(tag: &'a str, base: &'a str, icu: &'a [u8], collation: &'a str) -> Self {
        Self {
            tag,
            base,
            icu,
            numbering: if collation.is_empty() { "default" } else { collation },
            calendar: "",
        }
    }

    /// A copy that is kept for the life of the process.
    fn keep(self) -> Result<Entry<'static>, UErrorCode> {
        Ok(Entry {
            tag: leaked(self.tag)?,
            base: leaked(self.base)?,
            icu: try_to_vec(self.icu)?.leak(),
            numbering: leaked(self.numbering)?,
            calendar: leaked(self.calendar)?,
        })
    }
}

const fn built_in(tag: &'static str, icu: &'static [u8]) -> Entry<'static> {
    Entry {
        tag,
        base: tag,
        icu,
        numbering: "latn",
        calendar: "gregory",
    }
}

/// The first numbers, which need no memory: `en-US` and `en` without anything of their own, then their collators.
static BUILT_IN: [Entry<'static>; 4] = [
    built_in("en-US", b"en_US@numbers=latn"),
    built_in("en", b"en@numbers=latn"),
    Entry::of_collator("en-US", "en-US", b"en_US", ""),
    Entry::of_collator("en", "en", b"en", ""),
];

/// What has the numbers after those of `BUILT_IN`.
static ENTRIES: RwLock<Vec<Entry<'static>>> = RwLock::new(Vec::new());

pub(super) fn entry(id: u32) -> Option<Entry<'static>> {
    let index = (id & !OWN) as usize;
    match BUILT_IN.get(index) {
        Some(entry) => Some(*entry),
        None => ENTRIES.read().ok()?.get(index - BUILT_IN.len()).copied(),
    }
}

pub(super) fn intern(new: Entry<'_>) -> Result<u32, UErrorCode> {
    let is_own = matches!(new.base, "en" | "en-US") && new.numbering == "latn" && new.calendar == "gregory";
    if BUILT_IN.first() == Some(&new) {
        return Ok(0);
    }
    let index = match BUILT_IN.iter().position(|known| *known == new) {
        Some(index) => index,
        None => {
            let Ok(mut entries) = ENTRIES.write() else {
                return Ok(0);
            };
            let index = match entries.iter().position(|known| *known == new) {
                Some(index) => index,
                None => {
                    try_push(&mut entries, new.keep()?)?;
                    entries.len() - 1
                }
            };
            BUILT_IN.len() + index
        }
    };
    Ok(index as u32 | if is_own { OWN } else { 0 })
}

/// The number of `en-US`, or of `en`, without anything of its own, which needs nothing of ICU's data.
pub fn english(is_us: bool) -> u32 {
    if is_us { 0 } else { 1 | OWN }
}

/// What `english` is for a collator, whose root order is built in.
pub fn english_collator(is_us: bool) -> u32 {
    if is_us { 2 | OWN } else { 3 | OWN }
}

/// The three texts of a resolved locale that JavaScript sees.
pub fn tag(id: u32) -> &'static str {
    entry(id).map_or("en-US", |entry| entry.tag)
}

pub fn numbering(id: u32) -> &'static str {
    entry(id).map_or("latn", |entry| entry.numbering)
}

pub fn calendar(id: u32) -> &'static str {
    entry(id).map_or("gregory", |entry| entry.calendar)
}

pub(super) fn to_tag(id: &[u8]) -> Result<String, UErrorCode> {
    let mut tag = Vec::new();
    ulocimp_to_language_tag_to(id, &mut tag as &mut ByteSink)?;
    Ok(to_text(tag))
}

pub(super) fn to_icu(tag: &str) -> Result<Vec<u8>, UErrorCode> {
    Ok(ulocimp_for_language_tag(tag.as_bytes())?.0)
}

/// The locales that ICU has, as tags. One with a script and a region is there without the script too: `zh-TW`.
pub(super) fn available() -> &'static Set<String> {
    static AVAILABLE: OnceLock<Set<String>> = OnceLock::new();
    static NOTHING: OnceLock<Set<String>> = OnceLock::new();
    get_or_try_init(&AVAILABLE, || {
        let ids = (0..uloc_count_available()).filter_map(uloc_get_available);
        let known = with_scriptless(ids.filter_map(|id| to_tag(id.to_bytes()).ok()))?;
        if known.is_empty() { Err(U_MISSING_RESOURCE_ERROR) } else { Ok(known) }
    })
    .unwrap_or_else(|_| NOTHING.get_or_init(Set::default))
}

pub(super) fn with_scriptless(tags: impl Iterator<Item = String>) -> Result<Set<String>, UErrorCode> {
    let mut known = Set::default();
    for tag in tags {
        let mut subtags = tag.split('-');
        if let (Some(language), Some(script), Some(region), None) =
            (subtags.next(), subtags.next(), subtags.next(), subtags.next())
            && script.len() == 4
            && region.len() <= 3
        {
            try_set_insert(&mut known, joined(&[language, "-", region])?)?;
        }
        try_set_insert(&mut known, tag)?;
    }
    Ok(known)
}

/// `BestAvailableLocale`
pub(super) fn best_available<'a>(available: &Set<String>, tag: &'a str) -> Option<&'a str> {
    let mut candidate = tag;
    loop {
        if available.contains(candidate) {
            return Some(candidate);
        }
        candidate = candidate.rsplit_once('-')?.0;
        if let Some((shorter, last)) = candidate.rsplit_once('-')
            && last.len() == 1
        {
            candidate = shorter;
        }
    }
}

/// The tag without its extensions, and the types of the keywords of its extension "u".
pub(super) fn divide(tag: &str) -> Result<(&str, Vec<(&str, &str)>), UErrorCode> {
    let mut base = tag.len();
    let mut keywords: Vec<(&str, &str)> = Vec::new();
    let (mut is_unicode, mut is_extension) = (false, false);
    let (mut next, mut value_start) = (0, 0);
    for (index, subtag) in tag.split('-').enumerate() {
        let start = next;
        next = start + subtag.len() + 1;
        if !is_extension {
            if index == 0 || subtag.len() != 1 {
                continue;
            }
            is_extension = true;
            base = start.saturating_sub(1);
        }
        match subtag.len() {
            1 if subtag == "x" => break,
            1 => is_unicode = subtag == "u",
            2 if is_unicode => try_push(&mut keywords, (subtag, ""))?,
            _ if is_unicode => {
                if let Some((_, value)) = keywords.last_mut() {
                    if value.is_empty() {
                        value_start = start;
                    }
                    *value = tag.get(value_start..start + subtag.len()).unwrap_or_default();
                }
            }
            _ => {}
        }
    }
    Ok((tag.get(..base).unwrap_or_default(), keywords))
}

pub(super) fn canonical(tag: &str) -> Option<String> {
    to_tag(&ulocimp_canonicalize(&to_icu(tag).ok()?).ok()?).ok()
}

/// The digits that a locale can have, those that it has by itself first.
fn numbering_systems(base: &str) -> Result<Vec<String>, UErrorCode> {
    let system = NumberingSystem::create_instance_for_locale(&Locale::new(Some(&to_icu(base)?)))?;
    let mut result = Vec::new();
    try_push(&mut result, owned(system.get_name_c_str().to_str().unwrap_or_default())?)?;
    try_extend(&mut result, digit_systems()?)?;
    Ok(result)
}

/// The canonical form of a tag, or nothing for one that ICU refuses.
pub fn canonical_tag(tag: &[u8]) -> String {
    let tag = std::str::from_utf8(tag).ok();
    run(|| Ok(tag.and_then(canonical).unwrap_or_default())).unwrap_or_default()
}

/// Whether `supportedLocalesOf` keeps this tag.
pub fn is_supported(tag: &[u8]) -> bool {
    run(|| {
        let tag = std::str::from_utf8(tag).ok().and_then(canonical);
        let Some(tag) = tag else {
            return Ok(false);
        };
        Ok(best_available(available(), divide(&tag)?.0).is_some())
    })
    .unwrap_or(false)
}

pub fn supported_calendars() -> Result<Vec<String>, Failed> {
    run(|| {
        let mut names = calendars("en-US")?;
        sort_in_place(&mut names);
        Ok(names)
    })
}

pub fn supported_numbering_systems() -> Result<Vec<String>, Failed> {
    run(|| {
        let mut names = digit_systems()?;
        sort_in_place(&mut names);
        Ok(names)
    })
}

/// The systems of ten digits, which are all that `Intl` has.
fn digit_systems() -> Result<Vec<String>, UErrorCode> {
    let mut names = NumberingSystem::get_available_names()?;
    let mut result = Vec::new();
    while let Some(item) = names.next()? {
        let name = item_text(item)?;
        if NumberingSystem::create_instance_by_name(name.as_bytes()).is_ok_and(|system| !system.is_algorithmic()) {
            try_push(&mut result, name)?;
        }
    }
    Ok(result)
}

pub(super) fn item_text(item: Item<'_>) -> Result<String, UErrorCode> {
    match item {
        Item::Chars(chars) => owned(chars.to_str().unwrap_or_default()),
        Item::UChars(units) => utf16_string(units),
        Item::Resource(text) => utf16_string(&try_collect(text.units().iter())?),
    }
}

/// The calendars of a locale as BCP 47 names them, the one that it has by itself first. ECMA-402 leaves out those that go by the
/// sight of the moon.
fn calendars(base: &str) -> Result<Vec<String>, UErrorCode> {
    let mut names = CalendarType::keyword_values_for_locale(&to_icu(base)?, false)?;
    let mut result = Vec::new();
    while let Some(item) = names.next()? {
        let mut name = item_text(item)?;
        if let Some(bcp) = ulocimp_to_bcp_type(b"calendar", name.as_bytes()) {
            name = owned(bcp.to_str().unwrap_or_default())?;
        }
        if !matches!(name.as_str(), "islamic" | "islamic-rgsa") {
            try_push(&mut result, name)?;
        }
    }
    Ok(result)
}

/// The current name of a type: `islamic-civil` for `islamicc`.
pub(super) fn current(key: &[u8], value: &[u8]) -> Result<String, UErrorCode> {
    let mut value = try_to_vec(value)?;
    value.make_ascii_lowercase();
    match ulocimp_to_legacy_type(key, &value).and_then(|legacy| ulocimp_to_bcp_type(key, legacy.to_bytes())) {
        Some(bcp) => owned(bcp.to_str().unwrap_or_default()),
        None => Ok(to_text(value)),
    }
}

/// The Islamic calendar that goes by the sight of the moon is not there: the one of tables is meant.
fn without_sighting(calendar: &str) -> &str {
    if calendar == "islamic" { "islamic-tbla" } else { calendar }
}

/// The locale of a call that names none which is there: `en-US`, unless native code of the program has set another one. A
/// name of `setlocale` that is no language stands for ICU's own default, that of the variables of the process.
pub(super) fn default_tag() -> Result<String, UErrorCode> {
    let name = locale_of_process().unwrap_or_default();
    let (name, _) = split_once(&name, b'.');
    if name.is_empty() || name.eq_ignore_ascii_case(b"C") || name.eq_ignore_ascii_case(b"POSIX") {
        return owned("en-US");
    }
    let tag = to_text(try_collect(name.iter().map(|&byte| if byte == b'_' { b'-' } else { byte }))?);
    let language = tag.split('-').next().unwrap_or_default();
    let is_language = matches!(language.len(), 2 | 3 | 5..=8) && language.bytes().all(|byte| byte.is_ascii_alphabetic());
    let found = if is_language {
        canonical(&tag)
    } else {
        std::str::from_utf8(Locale::get_default().get_name()).ok().and_then(|id| to_tag(id.as_bytes()).ok())
    };
    match found.filter(|tag| !tag.is_empty()) {
        Some(tag) => Ok(tag),
        None => owned("en-US"),
    }
}

/// A locale without its extensions, and the keywords that were said.
pub(super) type Known = (String, Vec<(String, String)>);

/// The first of `tags` that there is a locale for, without its extensions, and the keywords that it says.
pub(super) fn first_known(available: &Set<String>, tags: &[u8]) -> Result<Option<Known>, UErrorCode> {
    let mut rest = tags;
    while let (tag, Some(after)) = split_once(rest, b'\0') {
        rest = after;
        let Some(tag) = std::str::from_utf8(tag).ok().and_then(canonical) else {
            continue;
        };
        let (base, keywords) = divide(&tag)?;
        if let Some(base) = best_available(available, base) {
            let mut said = Vec::new();
            for (key, value) in keywords {
                try_push(&mut said, (owned(key)?, owned(value)?))?;
            }
            return Ok(Some((owned(base)?, said)));
        }
    }
    Ok(None)
}

/// The value of a keyword of `tags`, and the one that a locale gets: the one that is asked for if it is among `values`,
/// else the first of them. With it the value of the keyword if the tag keeps it, and whether anything has said one.
fn choose<'v, 'a, V: AsRef<str>>(
    asked: Option<&'a str>,
    name: &[u8],
    option: &[u8],
    values: &'v [V],
) -> Result<(&'v str, Option<&'a str>, bool), UErrorCode> {
    let find = |wanted: &str| values.iter().map(AsRef::as_ref).find(|value| *value == wanted);
    let mut value = values.first().map(AsRef::as_ref).unwrap_or_default();
    let (mut addition, mut is_said) = (None, false);
    if let Some(asked) = asked
        && let Some(known) = find(without_sighting(asked))
    {
        value = known;
        addition = Some(asked);
        is_said = true;
    }
    if !option.is_empty() {
        let option = current(name, option)?;
        if let Some(option) = find(without_sighting(&option)) {
            is_said = true;
            if option != value {
                value = option;
                addition = None;
            }
        }
    }
    Ok((value, addition, is_said))
}

/// Appends the keyword `key` to the extension "u" of `tag`.
fn add_keyword(tag: &mut Vec<u8>, key: &str, value: &str) -> Result<(), UErrorCode> {
    let separator: &[u8] = if bun_core::strings::contains(tag, b"-u-") { b"-" } else { b"-u-" };
    for part in [separator, key.as_bytes(), b"-", value.as_bytes()] {
        try_extend_from_slice(tag, part)?;
    }
    Ok(())
}

const HOUR_CYCLES: [&str; 4] = ["h11", "h12", "h23", "h24"];

impl Request<'_> {
    fn flags(self) -> [u8; 3] {
        [self.keywords as u8, self.hour_cycle, self.has_hour12.into()]
    }
}

thread_local! {
    static RESOLVED: RefCell<Recent<Vec<u8>, (u32, u8)>> = const { RefCell::new(Recent::new()) };
}

/// The number of the resolved locale, and its hour cycle if a keyword or an option says one.
pub fn resolve(request: Request<'_>) -> Result<(u32, u8), Failed> {
    let flags = request.flags();
    let key: [&[u8]; 6] = [&flags, request.numbering, b"\0", request.calendar, b"\0", request.tags];
    if let Some(known) = RESOLVED.with_borrow_mut(|resolved| resolved.find(|known| is_concat(known, &key))) {
        return Ok(*known);
    }
    let result = resolve_anew(request)?;
    RESOLVED.with_borrow_mut(|resolved| best_effort(|| resolved.add(try_concat(&key)?, result)));
    Ok(result)
}

fn resolve_anew(request: Request<'_>) -> Result<(u32, u8), Failed> {
    run(|| {
        let (base, keywords) = match first_known(available(), request.tags)? {
            Some(known) => known,
            None => (default_tag()?, Vec::new()),
        };
        let keyword = |name: &str| keywords.iter().find(|(key, _)| key == name).map(|(_, value)| value.as_str());
        let mut tag = try_to_vec(base.as_bytes())?;

        let (calendar_values, numbering_values);
        let (mut calendar, mut says_calendar) = ("gregory", false);
        let mut numbering = "latn";
        if request.keywords == Keywords::Dates {
            calendar_values = calendars(&base)?;
            let (value, addition, is_said) = choose(keyword("ca"), b"calendar", request.calendar, &calendar_values)?;
            (calendar, says_calendar) = (value, is_said);
            if let Some(addition) = addition {
                add_keyword(&mut tag, "ca", addition)?;
            }
        }
        let mut hour_cycle = request.hour_cycle;
        if request.keywords == Keywords::Dates
            && !request.has_hour12
            && let Some(index) = keyword("hc").and_then(|asked| HOUR_CYCLES.iter().position(|cycle| *cycle == asked))
            && (hour_cycle == 0 || usize::from(hour_cycle) == index + 1)
        {
            hour_cycle = index as u8 + 1;
            let cycle = HOUR_CYCLES.get(index).copied().unwrap_or_default();
            if let (_, Some(addition), _) = choose(keyword("hc"), b"hours", b"", &[cycle])? {
                add_keyword(&mut tag, "hc", addition)?;
            }
        }
        if request.keywords != Keywords::None {
            numbering_values = numbering_systems(&base)?;
            let (value, addition, _) = choose(keyword("nu"), b"numbers", request.numbering, &numbering_values)?;
            numbering = value;
            if let Some(addition) = addition {
                add_keyword(&mut tag, "nu", addition)?;
            }
        }
        let [ca, of_calendar, after] = if says_calendar { ["ca-", calendar, "-"] } else { [""; 3] };
        let u = if base.contains("-u-") { "" } else { "u-" };
        let icu = to_icu(&joined(&[&base, "-", u, ca, of_calendar, after, "nu-", numbering])?)?;
        let entry = Entry {
            tag: &to_text(tag),
            base: &base,
            icu: &icu,
            numbering,
            calendar,
        };
        Ok((intern(entry)?, hour_cycle))
    })
}
