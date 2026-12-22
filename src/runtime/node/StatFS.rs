//! StatFS and BigIntStatFS classes from node:fs

use bun_jsc::bindgen::{JsLocal, JsScope};
use bun_jsc::webcore::{NativeObject, NativeShape};
use bun_jsc::{JSGlobalObject, JSValue, JsResult, MarkedValues};
use bun_sys::StatFS as RawStatFS;

use super::fs_class::{self, Class};
use super::stat::StatsKind;

macro_rules! define_statfs_type {
    ($name:ident, big = $big:expr) => {
        #[allow(non_snake_case)]
        pub(crate) struct $name {
            // Common fields between Linux and macOS
            pub _fstype: i64,
            pub _bsize: i64,
            pub _frsize: i64,
            pub _blocks: i64,
            pub _bfree: i64,
            pub _bavail: i64,
            pub _files: i64,
            pub _ffree: i64,
        }

        impl $name {
            pub(crate) fn to_js(&self, global: &JSGlobalObject) -> JsResult<JSValue> {
                create(
                    global,
                    $big,
                    [
                        self._fstype,
                        self._bsize,
                        self._frsize,
                        self._blocks,
                        self._bfree,
                        self._bavail,
                        self._files,
                        self._ffree,
                    ],
                )
            }

            pub(crate) fn init(statfs_: &RawStatFS) -> Self {
                #[cfg(any(
                    target_os = "linux",
                    target_os = "android",
                    target_os = "macos",
                    target_os = "freebsd",
                    windows
                ))]
                let (fstype_, bsize_, blocks_, bfree_, bavail_, files_, ffree_) = (
                    statfs_.f_type,
                    statfs_.f_bsize,
                    statfs_.f_blocks,
                    statfs_.f_bfree,
                    statfs_.f_bavail,
                    statfs_.f_files,
                    statfs_.f_ffree,
                );
                // libuv reports f_frsize only where the OS provides one (Linux);
                // everywhere else it mirrors f_bsize (deps/uv/src/unix/fs.c, win/fs.c).
                #[cfg(target_os = "linux")]
                let frsize_ = statfs_.f_frsize;
                #[cfg(not(target_os = "linux"))]
                let frsize_ = bsize_;
                #[cfg(target_arch = "wasm32")]
                compile_error!("Unsupported OS");

                // Platform field types vary (u32/i64/u64); `as i64` is lossless
                // for the in-range values statfs reports.
                Self {
                    _fstype: fstype_ as i64,
                    _bsize: bsize_ as i64,
                    _frsize: frsize_ as i64,
                    _blocks: blocks_ as i64,
                    _bfree: bfree_ as i64,
                    _bavail: bavail_ as i64,
                    _files: files_ as i64,
                    _ffree: ffree_ as i64,
                }
            }
        }
    };
}

const NAMES: [&str; 8] = [
    "type", "bsize", "frsize", "blocks", "bfree", "bavail", "files", "ffree",
];

static STAT_FS: Class = Class {
    tag: "StatFs",
    prototype: NativeObject::StatFsPrototype,
    constructor: None,
    methods: &[],
    date_accessors: None,
};

static BIG_INT_STAT_FS: Class = Class {
    tag: "BigIntStatFs",
    prototype: NativeObject::BigIntStatFsPrototype,
    constructor: None,
    methods: &[],
    date_accessors: None,
};

/// `fields` are in the order of [`NAMES`].
fn create(global: &JSGlobalObject, big: bool, fields: [i64; NAMES.len()]) -> JsResult<JSValue> {
    let (class, shape) = if big {
        (&BIG_INT_STAT_FS, NativeShape::BigIntStatFs)
    } else {
        (&STAT_FS, NativeShape::StatFs)
    };
    JsScope::of(global, |cx| {
        MarkedValues::scope(|values| {
            for field in fields {
                let value = if big {
                    let value = JSValue::from_int64_no_truncate(cx.global(), field)?;
                    JsLocal::new(&cx.heap, value)
                } else {
                    JsLocal::number(field as f64)
                };
                fs_class::push(values, value);
            }
            Ok(class.create_instance(cx, shape, &NAMES, values)?.to_js())
        })
    })
}

define_statfs_type!(StatFSSmall, big = false);
define_statfs_type!(StatFSBig, big = true);

/// Union between `Stats` and `BigIntStats` where the type can be decided at runtime
pub(crate) enum StatFS {
    Big(StatFSBig),
    Small(StatFSSmall),
}

impl StatFS {
    #[inline]
    pub(crate) fn init(stat_: &RawStatFS, kind: StatsKind) -> StatFS {
        match kind {
            StatsKind::Big => StatFS::Big(StatFSBig::init(stat_)),
            StatsKind::Small => StatFS::Small(StatFSSmall::init(stat_)),
        }
    }

    pub(crate) fn to_js_newly_created(&self, global: &JSGlobalObject) -> JsResult<JSValue> {
        match self {
            StatFS::Big(big) => big.to_js(global),
            StatFS::Small(small) => small.to_js(global),
        }
    }

    // A `to_js` method is intentionally omitted; callers must use
    // `to_js_newly_created` or call `to_js` on `StatFSBig`/`StatFSSmall` directly.
}
