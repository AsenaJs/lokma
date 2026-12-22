//! `fs.Dirent` as JavaScript sees it. Its instances have `name`, `path` and `parentPath`, and a kind that the
//! tests of the prototype look for and that script cannot name.

use bun_core::EncodedSlice;
use bun_errno::uv::{
    UV_DIRENT_BLOCK, UV_DIRENT_CHAR, UV_DIRENT_DIR, UV_DIRENT_FIFO, UV_DIRENT_FILE, UV_DIRENT_LINK,
    UV_DIRENT_SOCKET, UV_DIRENT_UNKNOWN,
};
use bun_jsc::bindgen::{self, Fresh, JsHeap, JsLocal, JsScope};
use bun_jsc::webcore::{GlobalScope, NativeObject, NativeShape};
use bun_jsc::{
    ErrorCode, JSFinalObject, JSObject, JSString, JSValue, JsResult, MarkedValues, StringJsc as _,
};

use super::fs_class::{self, Class, Constructor};
use super::types::{Dirent, DirentKind};
use crate::generated_bindgen::node_dirent as generated;

/// The last parent path that has been made a string, for the entries that follow and share it.
pub(crate) type PreviousPath<'a> = Option<(bun_core::String, JsLocal<'a, JSString>)>;

static DIRENT: Class = Class {
    tag: "Dirent",
    prototype: NativeObject::DirentPrototype,
    constructor: Some(Constructor {
        slot: NativeObject::DirentConstructor,
        name: "Dirent",
        length: 3,
        call: generated::Bun__Dirent__call,
        construct: generated::Bun__Dirent__construct,
    }),
    methods: &[
        ("isBlockDevice", generated::Bun__Dirent__isBlockDevice),
        (
            "isCharacterDevice",
            generated::Bun__Dirent__isCharacterDevice,
        ),
        ("isDirectory", generated::Bun__Dirent__isDirectory),
        ("isFIFO", generated::Bun__Dirent__isFIFO),
        ("isFile", generated::Bun__Dirent__isFile),
        ("isSocket", generated::Bun__Dirent__isSocket),
        ("isSymbolicLink", generated::Bun__Dirent__isSymbolicLink),
    ],
    accessors: &[],
};

impl Dirent {
    pub(crate) fn get_constructor(cx: &mut JsScope<'_>) -> JSValue {
        DIRENT.constructor(cx).to_js()
    }

    pub(crate) fn into_js<'a>(
        self,
        cx: &mut JsScope<'a>,
        previous_path: &mut PreviousPath<'a>,
    ) -> JsResult<JSValue> {
        let kind = match self.kind {
            DirentKind::File => UV_DIRENT_FILE,
            DirentKind::BlockDevice => UV_DIRENT_BLOCK,
            DirentKind::CharacterDevice => UV_DIRENT_CHAR,
            DirentKind::Directory => UV_DIRENT_DIR,
            DirentKind::EventPort | DirentKind::NamedPipe => UV_DIRENT_FIFO,
            DirentKind::UnixDomainSocket => UV_DIRENT_SOCKET,
            DirentKind::SymLink => UV_DIRENT_LINK,
            DirentKind::Whiteout | DirentKind::Door | DirentKind::Unknown => UV_DIRENT_UNKNOWN,
        };
        let path = match previous_path {
            Some((previous, string)) if previous.eql(&self.path) => *string,
            _ => {
                let string = string_of(cx, &self.path)?;
                *previous_path = Some((self.path, string));
                string
            }
        };
        let name = string_of(cx, &self.name)?;
        let entry = create(
            cx,
            None,
            name.as_value(),
            JsLocal::int32(kind),
            path.as_value(),
        )?;
        Ok(entry.to_js())
    }
}

fn string_of<'a>(
    cx: &mut JsScope<'a>,
    string: &bun_core::String,
) -> JsResult<JsLocal<'a, JSString>> {
    let value = string.to_js(cx.global())?;
    Ok(JsLocal::new(&cx.heap, value).as_string().expect("a string"))
}

fn define_fields<'a>(
    heap: &JsHeap<'a>,
    object: JsLocal<'a, Fresh<'_, JSFinalObject>>,
    name: JsLocal<'a>,
    kind: JsLocal<'a>,
    path: JsLocal<'a>,
) -> JsResult<()> {
    object
        .upcast()
        .put(heap, EncodedSlice::latin1(b"name"), name)?;
    object
        .upcast()
        .put(heap, EncodedSlice::latin1(b"path"), path)?;
    object
        .as_seen()
        .upcast::<JSObject>()
        .put_dirent_kind(heap, kind);
    object
        .upcast()
        .put(heap, EncodedSlice::latin1(b"parentPath"), path)
}

/// A `prototype` is that of a subclass.
fn create<'a>(
    cx: &mut JsScope<'a>,
    prototype: Option<JsLocal<'a, JSObject>>,
    name: JsLocal<'a>,
    kind: JsLocal<'a>,
    path: JsLocal<'a>,
) -> JsResult<JsLocal<'a, JSObject>> {
    if let Some(prototype) = prototype {
        let object = cx.heap.create_object_with_prototype(prototype);
        define_fields(&cx.heap, object, name, kind, path)?;
        return Ok(object.as_seen().upcast());
    }
    let prototype = DIRENT.prototype(cx);
    let heap = &cx.default_realm().heap;
    if let Some(shape) = GlobalScope::native_shape(heap, NativeShape::Dirent) {
        return MarkedValues::scope(|values| {
            for value in [name, path, kind, path] {
                fs_class::push(values, value);
            }
            Ok(shape.create_object(heap, values, 0).as_seen().upcast())
        });
    }
    let object = heap.create_object_with_prototype(prototype);
    define_fields(heap, object, name, kind, path)?;
    if let Some(shape) = object.shape() {
        GlobalScope::set_native_shape(heap, NativeShape::Dirent, shape);
    }
    Ok(object.as_seen().upcast())
}

pub(crate) fn dirent_call<'a>(heap: &JsHeap<'a>) -> bindgen::Result<'a, ()> {
    Err(heap.error_with_code(
        ErrorCode::ILLEGAL_CONSTRUCTOR,
        format_args!("Dirent constructor cannot be called as a function"),
    ))
}

pub(crate) fn dirent_construct<'a>(
    cx: &mut JsScope<'a>,
    new_target: JsLocal<'a>,
    name: JsLocal<'a>,
    kind: JsLocal<'a>,
    path: JsLocal<'a>,
) -> JsResult<JSValue> {
    let prototype = DIRENT.prototype_for(cx, new_target)?;
    Ok(create(cx, prototype, name, kind, path)?.to_js())
}

/// The kind of `this`, or of what it inherits from.
fn is_kind<'a>(cx: &mut JsScope<'a>, this_value: JsLocal<'a>, kind: i32) -> JsResult<bool> {
    let Some(object) = this_value.downcast::<JSObject>() else {
        return Ok(false);
    };
    let found = object.dirent_kind(cx)?.to_js().get_number();
    Ok(found.is_some_and(|it| {
        it.fract() == 0.0 && it.abs() < (1_u64 << 51) as f64 && it as i64 as i32 == kind
    }))
}

macro_rules! kind_tests {
    ($($name:ident $kind:ident,)*) => {$(
        pub(crate) fn $name<'a>(cx: &mut JsScope<'a>, this_value: JsLocal<'a>) -> JsResult<bool> {
            is_kind(cx, this_value, $kind)
        }
    )*};
}

kind_tests! {
    dirent_is_block_device UV_DIRENT_BLOCK,
    dirent_is_character_device UV_DIRENT_CHAR,
    dirent_is_directory UV_DIRENT_DIR,
    dirent_is_fifo UV_DIRENT_FIFO,
    dirent_is_file UV_DIRENT_FILE,
    dirent_is_socket UV_DIRENT_SOCKET,
    dirent_is_symbolic_link UV_DIRENT_LINK,
}
