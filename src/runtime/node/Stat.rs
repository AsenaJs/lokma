//! Stats and BigIntStats classes from node:fs

use bun_core::{EncodedSlice, RacyBytes, Timespec};
use bun_jsc::bindgen::{JsLocal, JsScope};
use bun_jsc::webcore::{NativeObject, NativeShape};
use bun_jsc::{JSGlobalObject, JSObject, JSValue, JsResult, MarkedValues};

use super::fs_class::{self, Class, Constructor};
use crate::generated_bindgen::stat as generated;
use crate::generated_bindgen::stat::Ino;

// `bun.sys.PosixStat` — uv-shaped stat struct. Re-exported from `bun_sys` now
// that the crate declares it; `PosixStat::init(&bun_sys::Stat)` handles the
// field copy on both POSIX and Windows there.
pub(crate) use bun_sys::PosixStat;

/// Stats and BigIntStats classes from node:fs. `BIG` selects BigIntStats vs Stats.
pub(crate) struct StatType<const BIG: bool> {
    pub value: PosixStat,
}

type StatTimespec = Timespec;

impl<const BIG: bool> StatType<BIG> {
    // The default `Box::new` / `Drop` give the needed semantics (mimalloc-backed
    // via the global allocator), so no explicit `new`/`deinit` methods are needed.

    #[inline]
    pub(crate) fn init(stat_: &PosixStat) -> Self {
        Self { value: *stat_ }
    }

    /// Matches Node's `static_cast<unsigned long>` of stat times: 32-bit wrap on win32, signed-preserving elsewhere.
    #[inline]
    fn timespec_parts(ts: StatTimespec) -> (i64, i64) {
        #[cfg(windows)]
        return (
            ((ts.sec as i32) as u32) as i64,
            ((ts.nsec as i32) as u32) as i64,
        );
        #[cfg(not(windows))]
        (ts.sec, ts.nsec)
    }

    fn to_time_ms_f64(ts: StatTimespec) -> f64 {
        let (sec, nsec) = Self::timespec_parts(ts);
        // Floating-point to preserve sub-millisecond precision (e.g. 1773248895434.0544).
        (sec as f64) * 1000.0 + (nsec as f64) / 1_000_000.0
    }

    fn get_birthtime(stat_: &PosixStat) -> StatTimespec {
        stat_.birthtim
    }

    pub(crate) fn to_js(&self, global: &JSGlobalObject) -> JsResult<JSValue> {
        JsScope::of(global, |cx| {
            MarkedValues::scope(|values| {
                Self::push_fields(cx, &self.value, values)?;
                Ok(create_record(cx, BIG, values)?.to_js())
            })
        })
    }

    pub(crate) fn get_constructor(cx: &mut JsScope<'_>) -> JSValue {
        class(BIG).constructor(cx).to_js()
    }

    /// In the order of [`NAMES`].
    fn push_fields<'a>(
        cx: &mut JsScope<'a>,
        stat_: &PosixStat,
        values: MarkedValues<'_, 'a>,
    ) -> JsResult<()> {
        let counts = [
            stat_.dev,
            stat_.ino,
            stat_.mode,
            stat_.nlink,
            stat_.uid,
            stat_.gid,
            stat_.rdev,
            stat_.size,
            stat_.blksize,
            stat_.blocks,
        ];
        let times = [
            stat_.atime(),
            stat_.mtime(),
            stat_.ctime(),
            Self::get_birthtime(stat_),
        ];

        if !BIG {
            for count in counts {
                fs_class::push(values, JsLocal::number(count as f64));
            }
            for time in times {
                fs_class::push(values, JsLocal::number(Self::to_time_ms_f64(time)));
            }
            return Ok(());
        }

        for count in counts {
            fs_class::push(values, big_int(cx, i128::from(count as i64))?);
        }
        let nanoseconds = times.map(|time| {
            let (sec, nsec) = Self::timespec_parts(time);
            i128::from(sec) * 1_000_000_000 + i128::from(nsec)
        });
        for time in nanoseconds {
            fs_class::push(values, big_int(cx, time / 1_000_000)?);
        }
        for time in nanoseconds {
            fs_class::push(values, big_int(cx, time)?);
        }
        Ok(())
    }
}

/// The fields of a `BigIntStats`. A `Stats` has the first [`SMALL_FIELDS`] of them.
const NAMES: [&str; 18] = [
    "dev",
    "ino",
    "mode",
    "nlink",
    "uid",
    "gid",
    "rdev",
    "size",
    "blksize",
    "blocks",
    "atimeMs",
    "mtimeMs",
    "ctimeMs",
    "birthtimeMs",
    "atimeNs",
    "mtimeNs",
    "ctimeNs",
    "birthtimeNs",
];
const SMALL_FIELDS: usize = 14;
/// Where in [`NAMES`] the times in milliseconds start.
const FIRST_TIME: usize = 10;
/// Where in [`NAMES`] each argument of the constructors goes, in the order of the arguments.
const OPERAND_SLOTS: [usize; SMALL_FIELDS] = [0, 2, 3, 4, 5, 6, 8, 1, 7, 9, 10, 11, 12, 13];

static STATS: Class = Class {
    tag: "Stats",
    prototype: NativeObject::StatsPrototype,
    constructor: Some(Constructor {
        slot: NativeObject::StatsConstructor,
        name: "Stats",
        length: 0,
        call: generated::Bun__Stats__call,
        construct: generated::Bun__Stats__construct,
    }),
    methods: &[
        ("isBlockDevice", generated::Bun__Stats__isBlockDevice),
        (
            "isCharacterDevice",
            generated::Bun__Stats__isCharacterDevice,
        ),
        ("isDirectory", generated::Bun__Stats__isDirectory),
        ("isFIFO", generated::Bun__Stats__isFIFO),
        ("isFile", generated::Bun__Stats__isFile),
        ("isSocket", generated::Bun__Stats__isSocket),
        ("isSymbolicLink", generated::Bun__Stats__isSymbolicLink),
    ],
    accessors: &[
        (
            "atime",
            generated::Bun__Stats__atime,
            generated::Bun__Stats__setAtime,
        ),
        (
            "mtime",
            generated::Bun__Stats__mtime,
            generated::Bun__Stats__setMtime,
        ),
        (
            "ctime",
            generated::Bun__Stats__ctime,
            generated::Bun__Stats__setCtime,
        ),
        (
            "birthtime",
            generated::Bun__Stats__birthtime,
            generated::Bun__Stats__setBirthtime,
        ),
    ],
};

static BIG_INT_STATS: Class = Class {
    tag: "BigIntStats",
    prototype: NativeObject::BigIntStatsPrototype,
    constructor: Some(Constructor {
        slot: NativeObject::BigIntStatsConstructor,
        name: "BigIntStats",
        length: 0,
        call: generated::Bun__BigIntStats__call,
        construct: generated::Bun__BigIntStats__construct,
    }),
    methods: &[
        ("isBlockDevice", generated::Bun__BigIntStats__isBlockDevice),
        (
            "isCharacterDevice",
            generated::Bun__BigIntStats__isCharacterDevice,
        ),
        ("isDirectory", generated::Bun__BigIntStats__isDirectory),
        ("isFIFO", generated::Bun__BigIntStats__isFIFO),
        ("isFile", generated::Bun__BigIntStats__isFile),
        ("isSocket", generated::Bun__BigIntStats__isSocket),
        (
            "isSymbolicLink",
            generated::Bun__BigIntStats__isSymbolicLink,
        ),
    ],
    accessors: &[
        (
            "atime",
            generated::Bun__BigIntStats__atime,
            generated::Bun__Stats__setAtime,
        ),
        (
            "mtime",
            generated::Bun__BigIntStats__mtime,
            generated::Bun__Stats__setMtime,
        ),
        (
            "ctime",
            generated::Bun__BigIntStats__ctime,
            generated::Bun__Stats__setCtime,
        ),
        (
            "birthtime",
            generated::Bun__BigIntStats__birthtime,
            generated::Bun__Stats__setBirthtime,
        ),
    ],
};

fn class(big: bool) -> &'static Class {
    if big { &BIG_INT_STATS } else { &STATS }
}

/// `values` are those of the first names of [`NAMES`].
fn create_record<'a>(
    cx: &mut JsScope<'a>,
    big: bool,
    values: MarkedValues<'_, 'a>,
) -> JsResult<JsLocal<'a, JSObject>> {
    let (shape, count) = if big {
        (NativeShape::BigIntStats, NAMES.len())
    } else {
        (NativeShape::Stats, SMALL_FIELDS)
    };
    class(big).create_instance(cx, shape, &NAMES[..count], values)
}

fn big_int<'a>(cx: &mut JsScope<'a>, value: i128) -> JsResult<JsLocal<'a>> {
    let global = cx.global();
    if let Ok(value) = i64::try_from(value) {
        let value = JSValue::from_int64_no_truncate(global, value)?;
        return Ok(JsLocal::new(&cx.heap, value));
    }
    let digits = value.unsigned_abs().to_ne_bytes();
    match cx
        .heap
        .try_create_big_int(value < 0, RacyBytes::from(&digits[..]))
    {
        Some(value) => Ok(value.as_value()),
        None => Err(cx.global().throw_out_of_memory()),
    }
}

/// What `new Stats(…)` and `Stats(…)` make. A `prototype` is that of a subclass, which gets the fields in the
/// order of the arguments.
fn from_arguments<'a>(
    cx: &mut JsScope<'a>,
    big: bool,
    arguments: &'a [JsLocal<'a>],
    prototype: Option<JsLocal<'a, JSObject>>,
) -> JsResult<JSValue> {
    let argument = |index: usize| arguments.get(index).copied().unwrap_or(JsLocal::UNDEFINED);
    let mut fields = [JsLocal::UNDEFINED; NAMES.len()];
    for (index, &slot) in OPERAND_SLOTS.iter().enumerate() {
        let value = argument(index);
        fields[slot] = if big && slot >= FIRST_TIME {
            JsLocal::number(value.to_big_int64(cx)? as f64 / 1_000_000.0)
        } else {
            value
        };
    }
    let mut count = SMALL_FIELDS;
    if big {
        for field in &mut fields[SMALL_FIELDS..] {
            *field = argument(FIRST_TIME + (count - SMALL_FIELDS));
            count += 1;
        }
    }

    let Some(prototype) = prototype else {
        return MarkedValues::scope(|values| {
            for &field in &fields[..count] {
                fs_class::push(values, field);
            }
            Ok(create_record(cx, big, values)?.to_js())
        });
    };
    let heap = &cx.heap;
    let object = heap.create_object_with_prototype(prototype);
    for slot in OPERAND_SLOTS.into_iter().chain(SMALL_FIELDS..count) {
        let name = EncodedSlice::latin1(NAMES[slot].as_bytes());
        object.upcast().put(heap, name, fields[slot])?;
    }
    Ok(object.as_seen().to_js())
}

fn construct<'a>(
    cx: &mut JsScope<'a>,
    big: bool,
    new_target: JsLocal<'a>,
    arguments: &'a [JsLocal<'a>],
) -> JsResult<JSValue> {
    let prototype = class(big).prototype_for(cx, new_target)?;
    from_arguments(cx, big, arguments, prototype)
}

pub(crate) fn stats_call<'a>(
    cx: &mut JsScope<'a>,
    arguments: &'a [JsLocal<'a>],
) -> JsResult<JSValue> {
    from_arguments(cx, false, arguments, None)
}

pub(crate) fn stats_construct<'a>(
    cx: &mut JsScope<'a>,
    new_target: JsLocal<'a>,
    arguments: &'a [JsLocal<'a>],
) -> JsResult<JSValue> {
    construct(cx, false, new_target, arguments)
}

pub(crate) fn big_int_stats_call<'a>(
    cx: &mut JsScope<'a>,
    arguments: &'a [JsLocal<'a>],
) -> JsResult<JSValue> {
    from_arguments(cx, true, arguments, None)
}

pub(crate) fn big_int_stats_construct<'a>(
    cx: &mut JsScope<'a>,
    new_target: JsLocal<'a>,
    arguments: &'a [JsLocal<'a>],
) -> JsResult<JSValue> {
    construct(cx, true, new_target, arguments)
}

const FILE_TYPE: u32 = 0o170000;
const BLOCK_DEVICE: u32 = 0o060000;
const CHARACTER_DEVICE: u32 = 0o020000;
const DIRECTORY: u32 = 0o040000;
const FIFO: u32 = 0o010000;
const REGULAR_FILE: u32 = 0o100000;
const SOCKET: u32 = 0o140000;
const SYMBOLIC_LINK: u32 = 0o120000;

/// ECMAScript's `ToUint32`.
fn to_uint32(number: f64) -> u32 {
    (number % 4_294_967_296.0) as i64 as u32
}

/// `mode` of whatever `this` is, or `undefined` if it is no object.
fn is_file_type<'a>(
    cx: &mut JsScope<'a>,
    this_value: JsLocal<'a>,
    big: bool,
    file_type: u32,
) -> JsResult<JSValue> {
    let Some(object) = this_value.downcast::<JSObject>() else {
        return Ok(JSValue::UNDEFINED);
    };
    let mode = object.get_named(cx, "mode")?;
    let mode = if big {
        mode.to_big_int64(cx)? as u32
    } else {
        to_uint32(mode.to_js().to_number(cx.global())?)
    };
    Ok(JSValue::js_boolean(mode & FILE_TYPE == file_type))
}

macro_rules! file_type_tests {
    ($($small:ident $big:ident $file_type:ident,)*) => {$(
        pub(crate) fn $small<'a>(
            cx: &mut JsScope<'a>,
            this_value: JsLocal<'a>,
        ) -> JsResult<JSValue> {
            is_file_type(cx, this_value, false, $file_type)
        }

        pub(crate) fn $big<'a>(
            cx: &mut JsScope<'a>,
            this_value: JsLocal<'a>,
        ) -> JsResult<JSValue> {
            is_file_type(cx, this_value, true, $file_type)
        }
    )*};
}

file_type_tests! {
    stats_is_block_device big_int_stats_is_block_device BLOCK_DEVICE,
    stats_is_character_device big_int_stats_is_character_device CHARACTER_DEVICE,
    stats_is_directory big_int_stats_is_directory DIRECTORY,
    stats_is_fifo big_int_stats_is_fifo FIFO,
    stats_is_file big_int_stats_is_file REGULAR_FILE,
    stats_is_socket big_int_stats_is_socket SOCKET,
    stats_is_symbolic_link big_int_stats_is_symbolic_link SYMBOLIC_LINK,
}

/// Makes a `Date` of `this[milliseconds]` and puts it on `this` as `name`, so that the getter is not asked again.
/// A prototype gets no such property: its instances would read it.
fn date_of<'a>(
    cx: &mut JsScope<'a>,
    this_value: JsLocal<'a>,
    big: bool,
    name: &'static str,
    milliseconds: &'static str,
) -> JsResult<JSValue> {
    let Some(object) = this_value.downcast::<JSObject>() else {
        return Ok(JSValue::UNDEFINED);
    };
    let value = object.get_named(cx, milliseconds)?;
    let time = if big {
        value.to_big_int64(cx)? as f64
    } else {
        value.to_js().to_number(cx.global())?
    };
    let date = cx.heap.create_date(time).to_js();
    if !object.may_be_prototype() {
        object.to_js().put(cx.global(), name, date);
    }
    Ok(date)
}

fn set_date<'a>(
    cx: &mut JsScope<'a>,
    this_value: JsLocal<'a>,
    name: &'static str,
    value: JsLocal<'a>,
) -> JsResult<JSValue> {
    if let Some(object) = this_value.downcast::<JSObject>() {
        object.assign_own_value(cx, name, value)?;
    }
    Ok(JSValue::UNDEFINED)
}

macro_rules! date_accessors {
    ($($small:ident $big:ident $set:ident $name:literal,)*) => {$(
        pub(crate) fn $small<'a>(
            cx: &mut JsScope<'a>,
            this_value: JsLocal<'a>,
        ) -> JsResult<JSValue> {
            date_of(cx, this_value, false, $name, concat!($name, "Ms"))
        }

        pub(crate) fn $big<'a>(
            cx: &mut JsScope<'a>,
            this_value: JsLocal<'a>,
        ) -> JsResult<JSValue> {
            date_of(cx, this_value, true, $name, concat!($name, "Ms"))
        }

        pub(crate) fn $set<'a>(
            cx: &mut JsScope<'a>,
            this_value: JsLocal<'a>,
            value: JsLocal<'a>,
        ) -> JsResult<JSValue> {
            set_date(cx, this_value, $name, value)
        }
    )*};
}

date_accessors! {
    stats_atime big_int_stats_atime stats_set_atime "atime",
    stats_mtime big_int_stats_mtime stats_set_mtime "mtime",
    stats_ctime big_int_stats_ctime stats_set_ctime "ctime",
    stats_birthtime big_int_stats_birthtime stats_set_birthtime "birthtime",
}

pub(crate) type StatsSmall = StatType<false>;
pub(crate) type StatsBig = StatType<true>;

/// Test-only: build a Stats/BigIntStats from a raw u64 ino via the real
/// statToJS path, so regression tests can exercise high-inode values without
/// a filesystem that hands them out.
pub(crate) fn create_stats_for_ino(cx: &mut JsScope<'_>, ino: Ino, big: bool) -> JsResult<JSValue> {
    // SAFETY: all-zero is a valid PosixStat (repr(C) POD with no NonNull/NonZero fields).
    let mut stat_: PosixStat = bun_core::ffi::zeroed();
    stat_.ino = match ino {
        Ino::Number(number) => JSValue::js_number(number).to_uint64_no_truncate(),
        Ino::Bigint(ino) => ino,
    };
    Stats::init(&stat_, StatsKind::from_bigint(big)).to_js_newly_created(cx.global())
}

/// Whether the fields of a `Stats` or a `StatFS` are numbers or BigInts.
#[derive(Clone, Copy)]
pub(crate) enum StatsKind {
    Big,
    Small,
}

impl StatsKind {
    fn from_bigint(bigint: bool) -> Self {
        if bigint { Self::Big } else { Self::Small }
    }

    /// Reads `options.bigint`.
    pub(crate) fn from_options(global: &JSGlobalObject, options: JSValue) -> JsResult<Self> {
        let bigint = options.get_boolean_strict(global, "bigint")?;
        Ok(Self::from_bigint(bigint.unwrap_or(false)))
    }
}

/// Union between `Stats` and `BigIntStats` where the type can be decided at runtime
pub(crate) enum Stats {
    Big(StatsBig),
    Small(StatsSmall),
}

impl Stats {
    #[inline]
    pub(crate) fn init(stat_: &PosixStat, kind: StatsKind) -> Stats {
        match kind {
            StatsKind::Big => Stats::Big(StatsBig::init(stat_)),
            StatsKind::Small => Stats::Small(StatsSmall::init(stat_)),
        }
    }

    pub(crate) fn to_js_newly_created(&self, global: &JSGlobalObject) -> JsResult<JSValue> {
        match self {
            Stats::Big(v) => v.to_js(global),
            Stats::Small(v) => v.to_js(global),
        }
    }

    // A `to_js` method is intentionally omitted to force callers toward
    // `to_js_newly_created` — misuse is a hard "no method named `to_js`"
    // compile error.
}
