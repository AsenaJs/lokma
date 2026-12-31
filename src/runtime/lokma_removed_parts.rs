//! What C asks before it answers for a part that a build can leave out.

use super::throw_for_removed_feature;
use bun_jsc::{JSGlobalObject, JSValue, JsError, JsResult};
use bun_removable_features::Feature;
use core::ffi::{CStr, c_char};
use core::sync::atomic::{AtomicBool, Ordering};

fn throws_for(global: &JSGlobalObject, feature: Feature) -> bool {
    let is_gone = bun_removable_features::is_removed(feature);
    if is_gone {
        let _ = throw_for_removed_feature(global, feature);
    }
    is_gone
}

/// Whether `new Bun.ModuleGraph()` has to throw, and then the error is pending.
#[unsafe(no_mangle)]
extern "C" fn Lokma__throwIfModuleGraphIsRemoved(global: &JSGlobalObject) -> bool {
    throws_for(global, Feature::ModuleGraph)
}

/// The same for `CString(0)`, which asks nothing else of `bun:ffi`.
#[unsafe(no_mangle)]
extern "C" fn Lokma__throwIfFfiIsRemoved(global: &JSGlobalObject) -> bool {
    throws_for(global, Feature::Ffi)
}

/// The error for `part`, which every cut leaves out (`never` in `src/lokma/cut/conditions.txt`), before native code comes to it
/// and ends the program.
pub(crate) fn throw_if_cut(global: &JSGlobalObject, part: &str) -> JsResult<()> {
    if !bun_removable_features::is_cut() {
        return Ok(());
    }
    Err(global.throw_type_error(format_args!(
        "{part} was left out of this executable, as of every one that --sealed cuts. To keep it, build with --no-cut"
    )))
}

unsafe extern "C" {
    fn Lokma__throwForPart(global: &JSGlobalObject, part: *const c_char, keep: *const c_char)
    -> JSValue;
}

static HAS_TLS: AtomicBool = AtomicBool::new(false);
static HAS_PACKERS: AtomicBool = AtomicBool::new(false);
static HAS_SOURCE_MAPS: AtomicBool = AtomicBool::new(false);
static HAS_CHANNEL: AtomicBool = AtomicBool::new(false);
static HAS_PRELOADS: AtomicBool = AtomicBool::new(false);

/// Says that TLS is there. A cut leaves this function out together with it, and what stands in its place does nothing
/// (`scripts/build/lokma/cut-rules.ts`). It writes to a variable of its own, so that no other function has its code.
#[unsafe(no_mangle)]
#[inline(never)]
extern "C" fn lokma_tls_use() {
    HAS_TLS.store(true, Ordering::Relaxed);
}

/// The same for what `compress` of `fetch` packs a body with.
#[unsafe(no_mangle)]
#[inline(never)]
extern "C" fn lokma_packers_use() {
    HAS_PACKERS.store(true, Ordering::Relaxed);
}

/// The same for the reader of source maps.
#[unsafe(no_mangle)]
#[inline(never)]
extern "C" fn lokma_source_maps_use() {
    HAS_SOURCE_MAPS.store(true, Ordering::Relaxed);
}

/// The same for the channel to the parent process, all of it: a program that starts children has a half, and would end at a
/// message with a server or in the form of `structuredClone`.
#[unsafe(no_mangle)]
#[inline(never)]
extern "C" fn lokma_channel_use() {
    HAS_CHANNEL.store(true, Ordering::Relaxed);
}

/// The same for what runs the modules that a Worker loads before its own.
#[unsafe(no_mangle)]
#[inline(never)]
extern "C" fn lokma_preloads_use() {
    HAS_PRELOADS.store(true, Ordering::Relaxed);
}

static HAS_BUNDLER: AtomicBool = AtomicBool::new(false);

/// The same for all that `Bun.build` can come to. A program that names it is not cut, so only one that has all of `Bun` has it.
#[unsafe(no_mangle)]
#[inline(never)]
extern "C" fn lokma_bundler_use() {
    HAS_BUNDLER.store(true, Ordering::Relaxed);
}

/// Throws in place of `Bun.build` if a file from the disk, or a text, asks for it in a program that has the transpiler and not
/// the rest. Without this the thread of the bundler would end the program.
pub(crate) fn refuse_build_without_bundler(global: &JSGlobalObject) -> JsResult<()> {
    lokma_bundler_use();
    if HAS_BUNDLER.load(Ordering::Relaxed) {
        return Ok(());
    }
    Err(global.throw_type_error(format_args!(
        "Bun.build was left out of this executable. To keep it, build with --keep=Bun.build"
    )))
}

/// Whether a Worker can have a `preload`. Its options can come out of data, and then the build does not see the name.
#[unsafe(no_mangle)]
extern "C" fn Lokma__hasPreloads() -> bool {
    lokma_preloads_use();
    HAS_PRELOADS.load(Ordering::Relaxed)
}

/// Whether the channel can be opened before the program has a listener, as for a worker of a cluster. A program that has none
/// runs without it, as after `--trim`.
#[unsafe(no_mangle)]
extern "C" fn Lokma__hasChannel() -> bool {
    PartOfOptions::Channel.is_there()
}

/// Whether the listener that was added has to throw, because the build did not see that the program listens to its parent.
/// Then the error is pending. Without it the first message would end the program, or the program would wait for ever where
/// only the feature was left out.
#[unsafe(no_mangle)]
extern "C" fn Lokma__throwIfChannelIsLeftOut(global: &JSGlobalObject) -> bool {
    PartOfOptions::Channel.throw_if_left_out(global).is_err()
        || refuse_left_out_channel(global).is_err()
}

/// The same for `process.disconnect()`, which needs less of the channel: only what a build without a cut can leave out.
#[unsafe(no_mangle)]
extern "C" fn Lokma__throwIfChannelIsRemoved(global: &JSGlobalObject) -> bool {
    refuse_left_out_channel(global).is_err()
}

/// Throws if the channel to the parent process is not in an executable that no runtime was written for. Code from text can ask
/// for it unseen: `[f][0].constructor("process.send('a')")()`. Nobody would hear it, and nothing would say so. An executable
/// built with `--trim-without=ipc` has no [`Feature::ProcessIpc`] either: it runs as if it had no parent, as it was asked to.
pub(crate) fn refuse_left_out_channel(global: &JSGlobalObject) -> JsResult<()> {
    let is_wanted = bun_removable_features::is_removed(Feature::ProcessIpc);
    if !is_wanted && throws_for(global, Feature::Ipc) {
        return Err(JsError::Thrown);
    }
    Ok(())
}

/// Throws if `Bun.spawn` gets an `ipc` whose name comes out of data, so that the build has not seen it. Without the
/// structured clone the first message of the child would end the program, and without the reader of handles the first server
/// or socket.
pub(crate) fn refuse_ipc_without_channel(global: &JSGlobalObject) -> JsResult<()> {
    if PartOfOptions::Channel.is_there() && bun_jsc::lokma_clone::has_clone() {
        return Ok(());
    }
    Err(global.throw_type_error(format_args!(
        "ipc of Bun.spawn was left out of this executable. To keep it, build with --keep=q:ipc"
    )))
}

/// Whether the `tls` of a server of `node:http` has a `secureContext`, as `SecureContext::ctx_from_options` asks, which is gone
/// with TLS. Throws if there is one and TLS is not.
pub(crate) fn has_secure_context(global: &JSGlobalObject, tls: JSValue) -> JsResult<bool> {
    if !tls.is_object() || tls.get_truthy(global, "secureContext")?.is_none() {
        return Ok(false);
    }
    PartOfOptions::Tls.throw_if_left_out(global)?;
    Ok(true)
}

/// A part that an option can ask for whose name or value comes out of data, so that the build does not see it.
#[derive(Clone, Copy)]
pub(crate) enum PartOfOptions {
    /// `protocol: "h2"` of `fetch`.
    FetchHttp2,
    /// `tls`, and the options in it.
    Tls,
    /// `compress` of `fetch`.
    Compress,
    /// `SourceMap` of `node:module`, by a name out of data.
    SourceMaps,
    /// A listener of `process` for `message` or `disconnect`, in a form that the reader of the bytecode does not follow.
    Channel,
}

impl PartOfOptions {
    fn is_there(self) -> bool {
        match self {
            Self::FetchHttp2 => bun_http::lokma_left_out::has_http2(),
            Self::Tls => {
                lokma_tls_use();
                HAS_TLS.load(Ordering::Relaxed)
            }
            Self::Compress => {
                lokma_packers_use();
                HAS_PACKERS.load(Ordering::Relaxed)
            }
            Self::SourceMaps => {
                lokma_source_maps_use();
                HAS_SOURCE_MAPS.load(Ordering::Relaxed)
            }
            Self::Channel => {
                lokma_channel_use();
                HAS_CHANNEL.load(Ordering::Relaxed)
            }
        }
    }

    /// What the error calls it, and the value of `--keep` that brings it back.
    fn names(self) -> (&'static CStr, &'static CStr) {
        match self {
            Self::FetchHttp2 => (c"HTTP/2 in fetch()", c"q:h2"),
            Self::Tls => (c"TLS", c"q:tls"),
            Self::Compress => (c"compress of fetch()", c"q:compress"),
            Self::SourceMaps => (c"SourceMap", c"w:SourceMap"),
            Self::Channel => (c"the channel to the parent process", c"process.channel"),
        }
    }

    /// Throws an error that the program can catch if this part was left out. To be called where an option turns the part on,
    /// before native code comes to it and ends the program.
    ///
    /// SAFETY: the two texts are static and end with a NUL.
    pub(crate) fn throw_if_left_out(self, global: &JSGlobalObject) -> JsResult<()> {
        if self.is_there() {
            return Ok(());
        }
        let (part, keep) = self.names();
        unsafe { Lokma__throwForPart(global, part.as_ptr(), keep.as_ptr()) };
        Err(JsError::Thrown)
    }
}
