#include "ModuleLoader.h"
#include "napi.h"

#include "BunProcess.h"
#include "GeneratedGlobalScope.h"
#include "BunCompiledModules.h"
#include "BunSignalActions.h"
#include "ObjectBindings.h"
#include "OutPtr.h"
#include "OwnedFd.h"
#include "DLHandleMap.h"
#include "WebCoreJSBuiltins.h"
#include "v8/node.h"

// Include the CMake-generated dependency versions header
#include "bun_dependency_versions.h"
#include <node_version.h>
#include <node/zlib.h>
#include <wtf/Scope.h>
#include <JavaScriptCore/AOTBuiltinModules.h>
#include <JavaScriptCore/ExceptionHelpers.h>
#include <JavaScriptCore/JSBoundFunction.h>
#include <JavaScriptCore/JSPromise.h>
#include <JavaScriptCore/ProxyObject.h>
#include <JavaScriptCore/InternalFieldTuple.h>
#include <JavaScriptCore/JSMicrotask.h>
#include <JavaScriptCore/ObjectConstructor.h>
#include <JavaScriptCore/NumberPrototype.h>
#include "JSCommonJSModule.h"
#include "ErrorCode+List.h"
#include "JavaScriptCore/ArgList.h"
#include "JavaScriptCore/CallData.h"
#include "JavaScriptCore/TopExceptionScope.h"
#include "JavaScriptCore/JSCJSValue.h"
#include "JavaScriptCore/JSCast.h"
#include "JavaScriptCore/JSMap.h"
#include "JavaScriptCore/JSMapInlines.h"
#include "JavaScriptCore/JSObjectInlines.h"
#include "JavaScriptCore/JSString.h"
#include "JavaScriptCore/JSType.h"
#include "JavaScriptCore/MathCommon.h"
#include "JavaScriptCore/Protect.h"
#include "JavaScriptCore/PutPropertySlot.h"
#include "GeneratedDomContext.h"
#include "headers-handwritten.h"
#include "ZigGlobalObject.h"
#include "ModuleGraph.h"
#include "FormatStackTraceForJS.h"
#include "headers.h"
#include "JSEnvironmentVariableMap.h"
#include "ImportMetaObject.h"
#include "JavaScriptCore/ScriptCallStackFactory.h"
#include "JavaScriptCore/ConsoleMessage.h"
#include "JavaScriptCore/InspectorConsoleAgent.h"
#include "JavaScriptCore/JSGlobalObjectDebuggable.h"
#include <JavaScriptCore/StackFrame.h>
#include <sys/stat.h>
#include "ConsoleObject.h"
#include <JavaScriptCore/GetterSetter.h>
#include <JavaScriptCore/LazyProperty.h>
#include <JavaScriptCore/LazyPropertyInlines.h>
#include <JavaScriptCore/VMTrapsInlines.h>
#include "wtf-bindings.h"
#include "EventLoopTask.h"
#include "JSEventListener.h"
#include <JavaScriptCore/StructureCache.h>

#include "ProcessBindingTTYWrap.h"
#include "wtf/Threading.h"
#include "wtf/text/ASCIILiteral.h"
#include "wtf/text/StringToIntegerConversion.h"
#include "wtf/text/OrdinalNumber.h"
#include "NodeValidator.h"
#include "NodeModuleModule.h"
#include "JSX509Certificate.h"

#include "AsyncContextFrame.h"
#include "ErrorCode.h"
#include "GeneratedIpcHost.h"
#include "GeneratedNodeProcess.h"
#include "GeneratedProcess.h"
#include "GeneratedBlob.h"

#include "napi_handle_scope.h"
#include "napi_external.h"

#ifndef WIN32
#include <errno.h>
#include <dlfcn.h>
#include <limits.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <netdb.h>
#include <unistd.h>
#include <sys/utsname.h>
#include <sys/types.h>
#include <pwd.h>
#include <grp.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/resource.h>
#include <poll.h>
#include <sys/select.h>
#else
#include <uv.h>
#include <io.h>
#include <fcntl.h>
#include "NodeExeImportsWindows.h"
#endif
#include "JSNextTickQueue.h"
#include "ProcessBindingUV.h"
#include "ProcessBindingNatives.h"

#if OS(LINUX)
#include <features.h>
#ifdef __GNU_LIBRARY__
#include <gnu/libc-version.h>
#endif
#endif

#if ASSERT_ENABLED
#include <JavaScriptCore/IntegrityInlines.h>
#endif

#if OS(DARWIN)
#include <unicode/uversion.h>
#endif

#pragma mark - Node.js Process

#if defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <pthread.h>
#include <spawn.h>
#endif

#if defined(__linux__) || defined(__FreeBSD__)
#include <sys/resource.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <fcntl.h>
#endif

#if defined(__FreeBSD__)
#include <sys/types.h>
#include <sys/sysctl.h>
#include <sys/user.h>
#endif

#if !defined(_MSC_VER)
#include <unistd.h> // setuid, getuid
#endif

#include <cstring>
#include "ErrorStackTrace.h"
extern "C" bool isBunTest;
extern "C" bool Bun__Node__ProcessNoDeprecation;
extern "C" bool Bun__Node__ProcessNoWarnings;
extern "C" bool Bun__Node__ProcessTraceWarnings;
extern "C" bool Bun__Node__ProcessTraceDeprecation;
extern "C" bool Bun__Node__ProcessPendingDeprecation;
extern "C" bool Bun__Node__appendToFile(const uint8_t* path, size_t pathLength, const uint8_t* bytes, size_t length);
extern "C" bool Bun__Node__ProcessThrowDeprecation;
extern "C" int32_t bun_stdio_tty[3];
BUN_DECLARE_FFI_DELETER(DlOpenAction, CrashHandler__endDlOpenAction);

namespace Bun {

// Out-of-line so the many cold object builders below (process.report,
// process.config, ...) don't each inline Identifier creation + putDirect.
NEVER_INLINE void putDirectNamed(JSC::VM& vm, JSC::JSObject* object, ASCIILiteral name, JSC::JSValue value)
{
    object->putDirect(vm, JSC::Identifier::fromString(vm, name), value, 0);
}

using namespace JSC;

#if !defined(BUN_WEBKIT_VERSION)
#define BUN_WEBKIT_VERSION "unknown"
#endif

using JSGlobalObject = JSC::JSGlobalObject;
using JSValue = JSC::JSValue;
using JSString = JSC::JSString;
using Identifier = JSC::Identifier;
using JSObject = JSC::JSObject;
namespace JSCastingHelpers = JSC::JSCastingHelpers;

extern "C" void Bun__closeChildIPC(JSGlobalObject*);

extern "C" bool Bun__GlobalObject__connectedIPC(JSGlobalObject*);
extern "C" bool Bun__GlobalObject__hasIPC(JSGlobalObject*);
extern "C" const char* Bun__githubURL;
extern "C" const char* Bun__sqlite3_version();
extern "C" const char* Bun__typescript_version();

extern "C" void Process__emitErrorEvent(JSC::JSGlobalObject* global, EncodedJSValue value);

static Process* getProcessObject(JSC::JSGlobalObject* lexicalGlobalObject, JSValue thisValue);

extern "C" void Bun__Process__didCreate(JSGlobalObject*, EncodedJSValue emitterPrototype);
extern "C" EncodedJSValue Bun__Process__createDefaultWarningListener(JSGlobalObject*);
extern "C" void Bun__Process__didChangeListeners(JSGlobalObject*, const BunString* event, bool isAdded);
extern "C" void Bun__Process__emitWarning(JSGlobalObject*, EncodedJSValue warning, EncodedJSValue type, EncodedJSValue code, EncodedJSValue ctor);
extern "C" EncodedJSValue Bun__Process__getExitCode(JSGlobalObject*);
extern "C" bool Bun__Process__setExitCode(JSGlobalObject*, EncodedJSValue code);
extern "C" bool Bun__Process__hasCaptureCallback(JSGlobalObject*);
extern "C" void Bun__Process__setNextTickFunction(JSGlobalObject*, EncodedJSValue function);
extern "C" void Bun__Process__clearCachedCwd(JSGlobalObject*);
extern "C" EncodedJSValue Process__getCachedCwd(JSGlobalObject*);
BUN_DECLARE_HOST_FUNCTION(Bun__Process__writeWarning);

static JSValue constructArch(VM& vm, JSObject* processObject)
{
#if CPU(X86_64)
    return JSC::jsString(vm, makeAtomString("x64"_s));
#elif CPU(ARM64)
    return JSC::jsString(vm, makeAtomString("arm64"_s));
#else
#error "Unknown architecture"
#endif
}

static JSValue constructPlatform(VM& vm, JSObject* processObject)
{
#if defined(__APPLE__)
    return JSC::jsString(vm, makeAtomString("darwin"_s));
#elif defined(__ANDROID__)
    return JSC::jsString(vm, makeAtomString("android"_s));
#elif defined(__linux__)
    return JSC::jsString(vm, makeAtomString("linux"_s));
#elif defined(__FreeBSD__)
    return JSC::jsString(vm, makeAtomString("freebsd"_s));
#elif OS(WINDOWS)
    return JSC::jsString(vm, makeAtomString("win32"_s));
#else
#error "Unknown platform"
#endif
}

// macOS links the system libicucore dynamically, so the compile-time U_ICU_VERSION can be newer than what actually runs.
static inline String icuVersionString()
{
#if OS(DARWIN)
    UVersionInfo version;
    char buf[U_MAX_VERSION_STRING_LENGTH];
    u_getVersion(version);
    u_versionToString(version, buf);
    return String::fromLatin1(buf);
#else
    return String(U_ICU_VERSION ""_s);
#endif
}

static inline String unicodeVersionString()
{
#if OS(DARWIN)
    UVersionInfo version;
    char buf[U_MAX_VERSION_STRING_LENGTH];
    u_getUnicodeVersion(version);
    u_versionToString(version, buf);
    return String::fromLatin1(buf);
#else
    return String(U_UNICODE_VERSION ""_s);
#endif
}

// `bun build --compile --aot` folds reads of process.versions.node, process.versions.bun and process.release.name, so a compiled program must not change the three.
// They are locked as the built-in objects are: a store, a definition and a deletion throw, in sloppy code too, and the message names the member.
static void lockFoldedMembers(VM& vm, JSGlobalObject* globalObject, JSObject* object, ASCIILiteral holder, std::initializer_list<ASCIILiteral> names)
{
    if (vm.hasCompiledCode())
        JSC::AOT::hostDidFillObjectWithFoldedMembers(globalObject, object, holder, std::span<const ASCIILiteral>(names.begin(), names.size()));
}

static JSValue constructVersions(VM& vm, JSObject* processObject)
{
    auto scope = DECLARE_TOP_EXCEPTION_SCOPE(vm);
    auto* globalObject = processObject->globalObject();
    JSC::JSObject* object = JSC::constructEmptyObject(globalObject, globalObject->objectPrototype(), 24);
    RETURN_IF_EXCEPTION(scope, {});

    object->putDirect(vm, JSC::Identifier::fromString(vm, "node"_s), JSC::jsOwnedString(vm, makeAtomString(ASCIILiteral::fromLiteralUnsafe(REPORTED_NODEJS_VERSION))), 0);
    object->putDirect(vm, JSC::Identifier::fromString(vm, "bun"_s), JSC::jsOwnedString(vm, String(ASCIILiteral::fromLiteralUnsafe(Bun__version)).substring(1)), 0);

    struct VersionEntry {
        const char* name;
        const char* version;
    };
    // Use CMake-generated versions
    static constexpr VersionEntry versions[] = {
        { "boringssl", BUN_VERSION_BORINGSSL },
        // https://github.com/oven-sh/bun/issues/7921
        // BoringSSL is a fork of OpenSSL 1.1.0, so we can report OpenSSL 1.1.0
        { "openssl", "1.1.0" },
        // Not linked: src/http1/message (HTTPParser) is modeled on this version. A node:http server that listens parses with src/http1/request.
        { "llhttp", "9.4.4" },
        // Not linked: src/malloc has its interface.
        { "mimalloc", "3.6.0" },
        { "uwebsockets", BUN_VERSION_UWS },
        { "webkit", BUN_VERSION_WEBKIT },
        { "zig", BUN_VERSION_ZIG },
        // Not linked: src/zlib stands in for the one that Node.js has.
        { "zlib", ZLIB_VERSION },
        { "tinycc", BUN_VERSION_TINYCC },
        { "lolhtml", BUN_VERSION_LOLHTML },
        // Not linked: src/dns/client is modeled on this version.
        { "ares", "1.34.9" },
        { "usockets", BUN_VERSION_USOCKETS },
        // Not linked: src/zstd writes what this version writes.
        { "zstd", "1.5.7" },
        { "v8", REPORTED_NODEJS_V8_VERSION },
        { "uv", reportedLibuvVersion },
    };
    auto putVersion = [&](const char* name, String&& version) {
        object->putDirect(vm, JSC::Identifier::fromString(vm, ASCIILiteral::fromLiteralUnsafe(name)), JSC::jsOwnedString(vm, version), 0);
    };
    for (auto& entry : versions)
        putVersion(entry.name, String(ASCIILiteral::fromLiteralUnsafe(entry.version)));
#define STRINGIFY_IMPL(x) #x
#define STRINGIFY(x) STRINGIFY_IMPL(x)
    putVersion("napi", STRINGIFY(NODE_API_SUPPORTED_VERSION_MAX) ""_s);
    putVersion("icu", icuVersionString());
    putVersion("unicode", unicodeVersionString());
    putVersion("sqlite", String::fromLatin1(Bun__sqlite3_version()));
    // What `bun check` is a port of.
    putVersion("typescript", String::fromLatin1(Bun__typescript_version()));
    putVersion("modules", STRINGIFY(REPORTED_NODEJS_ABI_VERSION) ""_s);
#undef STRINGIFY
#undef STRINGIFY_IMPL

    // A program that runs in place, as a test does, reads these two as plain Bun does.
    if (!Bun::runsCompiledModules())
        lockFoldedMembers(vm, globalObject, object, "process.versions"_s, { "node"_s, "bun"_s });
    return object;
}

static JSValue constructProcessReleaseObject(VM& vm, JSObject* processObject)
{
    auto* globalObject = processObject->globalObject();
    auto scope = DECLARE_TOP_EXCEPTION_SCOPE(vm);
    auto* release = JSC::constructEmptyObject(globalObject);

    release->putDirect(vm, vm.propertyNames->name, jsOwnedString(vm, String("node"_s)), 0); // maybe this should be 'bun' eventually
    putDirectNamed(vm, release, "sourceUrl"_s, jsOwnedString(vm, String::fromLatin1(Bun__githubURL)));
    putDirectNamed(vm, release, "headersUrl"_s, jsOwnedString(vm, String("https://nodejs.org/download/release/v" REPORTED_NODEJS_VERSION "/node-v" REPORTED_NODEJS_VERSION "-headers.tar.gz"_s)));

    RETURN_IF_EXCEPTION(scope, {});
    if (!Bun::runsCompiledModules())
        lockFoldedMembers(vm, globalObject, release, "process.release"_s, { "name"_s });
    return release;
}

extern "C" BunString Bun__resolveEmbeddedNodeFile(const BunString*);
#if OS(WINDOWS)
extern "C" HMODULE Bun__LoadLibraryBunString(BunString*);
#else
extern "C" BunString Bun__describeUnusableTmpdir(const BunString*, bool isWritten);
extern "C" bool Bun__loadLibrariesBesideAddon(const BunString* name, const BunString* writtenPath);
#endif

static std::unique_ptr<char[]> toFileURI(std::string_view path)
{
    auto needs_escape = [](char ch) {
        return !(('a' <= ch && ch <= 'z') || ('A' <= ch && ch <= 'Z') || ('0' <= ch && ch <= '9')
            || ch == '_' || ch == '-' || ch == '.' || ch == '!' || ch == '~' || ch == '*' || ch == '\'' || ch == '(' || ch == ')' || ch == '/' || ch == ':');
    };

    auto to_hex = [](uint8_t nybble) -> char {
        if (nybble < 0xa) {
            return '0' + nybble;
        }

        return 'a' + (nybble - 0xa);
    };

    size_t escape_count = 0;
    for (char ch : path) {
#if OS(WINDOWS)
        if (needs_escape(ch) && ch != '\\') {
#else
        if (needs_escape(ch)) {
#endif
            ++escape_count;
        }
    }

#if OS(WINDOWS)
#define FILE_URI_START "file:///"
#else
#define FILE_URI_START "file://"
#endif

    const size_t string_size = sizeof(FILE_URI_START) + path.size() + 2 * escape_count; // null byte is included in the sizeof expression
    auto characters = std::make_unique_for_overwrite<char[]>(string_size);
    strncpy(characters.get(), FILE_URI_START, sizeof(FILE_URI_START));
    size_t i = sizeof(FILE_URI_START) - 1;
    for (char ch : path) {
#if OS(WINDOWS)
        if (ch == '\\') {
            characters[i++] = '/';
            continue;
        }
#endif
        if (needs_escape(ch)) {
            characters[i++] = '%';
            characters[i++] = to_hex(static_cast<uint8_t>(ch) >> 4);
            characters[i++] = to_hex(ch & 0xf);
        } else {
            characters[i++] = ch;
        }
    }

    characters[i] = '\0';
    ASSERT(i + 1 == string_size);
    return characters;
}

static std::unique_ptr<char[]> toFileURI(std::span<const char> span)
{
    return toFileURI(std::string_view(span.data(), span.size()));
}

extern "C" size_t Bun__process_dlopen_count;

extern "C" DlOpenAction* CrashHandler__beginDlOpenAction(const char* path);
extern "C" bool Bun__VM__allowAddons(void* vm);
extern "C" int32_t Bun__addonNeedsGlibcOnMusl(const char* path, size_t len, char* soname_out, size_t soname_cap);

// Drops only this load's reference. A library that registered modules on an earlier load is still referenced by that load.
struct CloseLibrary {
    void operator()(Bun::DLHandleMap::DLHandle handle) const
    {
#if OS(WINDOWS)
        Bun::NodeExeImports::forget(handle);
        FreeLibrary(handle);
#else
        dlclose(handle);
#endif
    }
};
// Released, so never closed, once an init function of the library is going to run.
using Library = std::unique_ptr<std::remove_pointer_t<Bun::DLHandleMap::DLHandle>, CloseLibrary>;

JSC_DEFINE_HOST_FUNCTION_WITH_ATTRIBUTES(Process_functionDlopen, __attribute__((minsize)), (JSC::JSGlobalObject * globalObject_, JSC::CallFrame* callFrame))
{
    BUN_REMOVABLE_HOST_FUNCTION_DEFINITION(NativeAddons, Process_functionDlopen);
    Zig::GlobalObject* globalObject = static_cast<Zig::GlobalObject*>(globalObject_);
    auto scope = DECLARE_THROW_SCOPE(JSC::getVM(globalObject));
    auto& vm = JSC::getVM(globalObject);

    if (!Bun__VM__allowAddons(globalObject->bunVM())) {
        return ERR::DLOPEN_DISABLED(scope, globalObject, "Cannot load native addon because loading addons is disabled."_s);
    }

    auto argCount = callFrame->argumentCount();
    if (argCount < 2) {
        JSC::throwTypeError(globalObject, scope, "dlopen requires 2 arguments"_s);
        return {};
    }

    JSC::JSValue moduleValue = callFrame->uncheckedArgument(0);
    JSC::JSObject* moduleObject = dynamicDowncast<JSC::JSObject>(moduleValue);
    if (!moduleObject) [[unlikely]] {
        JSC::throwTypeError(globalObject, scope, "dlopen requires an object as first argument"_s);
        return {};
    }

    JSValue exports = moduleObject->getIfPropertyExists(globalObject, builtinNames(vm).exportsPublicName());
    RETURN_IF_EXCEPTION(scope, {});

    if (!exports) [[unlikely]] {
        JSC::throwTypeError(globalObject, scope, "dlopen requires an object with an exports property"_s);
        return {};
    }

    Strong<JSC::Unknown> strongExports;

    if (exports.isCell()) {
        strongExports = { vm, exports.asCell() };
    }

    Strong<JSC::JSObject> strongModule = { vm, moduleObject };

    WTF::String filename = callFrame->uncheckedArgument(1).toWTFString(globalObject);
    RETURN_IF_EXCEPTION(scope, {});

    if (filename.isEmpty()) {
        JSC::throwTypeError(globalObject, scope, "dlopen requires a non-empty string as the second argument"_s);
        return {};
    }

    if (filename.startsWith("file://"_s)) {
        WTF::URL fileURL = WTF::URL(filename);
        if (!fileURL.isValid() || !fileURL.protocolIsFile()) {
            JSC::throwTypeError(globalObject, scope, "invalid file: URL passed to dlopen"_s);
            return {};
        }

        filename = fileURL.fileSystemPath();
    }

    UTF8CString utf8;

    // Support embedded .node files
    // See src/standalone_graph/StandaloneModuleGraph.rs for what this "$bunfs" thing is
#if OS(WINDOWS)
#define StandaloneModuleGraph__base_path "B:/~BUN/"_s
#else
#define StandaloneModuleGraph__base_path "/$bunfs/"_s
#endif
    [[maybe_unused]] bool fromEmbedded = false;
    [[maybe_unused]] WTF::String embeddedName;
    if (filename.startsWith(StandaloneModuleGraph__base_path) || Bun::hasCompiledModules()) {
        BunString bunStr = Bun::toString(filename);
        auto resolved = Bun::OwnedString::adopt(Bun__resolveEmbeddedNodeFile(&bunStr));
        embeddedName = filename;
        if (!resolved.isDead()) {
            filename = resolved.transferToWTFString();
            // The extracted file is content-hashed and shared across dlopens
            // and restarts (#29587), so it is never deleted here.
            fromEmbedded = true;
        }
#if OS(WINDOWS)
        // The libraries beside an addon are found only if its path has backslashes, and a file of an executable may be named with forward slashes.
        if (Bun::hasCompiledModules())
            filename = makeStringByReplacingAll(filename, '/', '\\');
#endif
    }

    RETURN_IF_EXCEPTION(scope, {});

    // Handle known yet-to-be-working in Bun
    {
        static constexpr ASCIILiteral better_sqlite3_node = "better_sqlite3.node"_s;
        static constexpr ASCIILiteral better_sqlite3_message = "'better-sqlite3' is not yet supported in Bun.\nTrack the status in https://github.com/oven-sh/bun/issues/4290\nIn the meantime, you could try bun:sqlite which has a similar API."_s;
        if (filename.endsWith(better_sqlite3_node)) {
            return throwError(globalObject, scope, ErrorCode::ERR_DLOPEN_FAILED,
                better_sqlite3_message);
        }
    }

#if !OS(WINDOWS)
    // glibc's dlopen() alloca()s a copy of a name without a '/'. A path this long can't be opened anyway.
    if (filename.length() >= PATH_MAX) [[unlikely]] {
        return throwError(globalObject, scope, ErrorCode::ERR_DLOPEN_FAILED, "dlopen failed: File name too long"_s);
    }
#endif

    {
        auto utf8_filename = tryMakeUTF8CString(filename);
        if (!utf8_filename) [[unlikely]] {
            JSC::throwTypeError(globalObject, scope, "process.dlopen requires a valid UTF-8 string for the filename"_s);
            return {};
        }
        utf8 = *utf8_filename;
    }

    // An init function can call process.dlopen() recursively, so save the outer call's pending registrations and restore them on return.
    auto outerNapiModules = std::exchange(globalObject->m_pendingNapiModules, {});
    auto outerV8Modules = std::exchange(globalObject->m_pendingV8Modules, {});
    auto outerRegisterCallCount = std::exchange(globalObject->napiModuleRegisterCallCount, 0);
    auto restorePendingRegistrations = WTF::makeScopeExit([&] {
        globalObject->m_pendingNapiModules = WTF::move(outerNapiModules);
        globalObject->m_pendingV8Modules = WTF::move(outerV8Modules);
        globalObject->napiModuleRegisterCallCount = outerRegisterCallCount;
    });

    Bun__process_dlopen_count++;

#if OS(WINDOWS)
    BunString filename_str = Bun::toString(filename);
    Bun::NodeExeImports::Scope nodeExeImports;
    Library library { Bun__LoadLibraryBunString(&filename_str) };
#else
#if OS(LINUX)
    // A glibc-linked addon loaded into a musl process segfaults inside the
    // loader (gcompat provides the soname but not the ABI). Inspect the ELF
    // DT_NEEDED list first so the user sees a catchable error instead of a
    // crash report. Skipped for addons embedded via `bun build --compile`.
    // See https://github.com/oven-sh/bun/issues/15753.
    if (!fromEmbedded) {
        char soname[64] = { 0 };
        if (Bun__addonNeedsGlibcOnMusl(utf8.legacyCStringPointer(), utf8.length(), soname, sizeof(soname))) [[unlikely]] {
            WTF::StringBuilder msg;
            msg.append(filename);
            msg.append(" is linked against glibc (DT_NEEDED "_s);
            msg.append(WTF::StringView::fromLatin1(soname));
            msg.append("), but this Bun build uses musl. glibc-targeted native addons cannot be loaded on Alpine/musl even with gcompat. Use a glibc-based image (e.g. oven/bun:debian) or install a musl build of this addon."_s);
            return throwError(globalObject, scope, ErrorCode::ERR_DLOPEN_FAILED, msg.toString());
        }
    }
#endif
    // Keep the addon's name in crash reports until this call returns, because its init functions run after dlopen().
    std::unique_ptr<DlOpenAction> dlOpenAction { CrashHandler__beginDlOpenAction(utf8.legacyCStringPointer()) };
    Library library { dlopen(utf8.legacyCStringPointer(), RTLD_LAZY) };
    if (!library && fromEmbedded) {
        BunString name = Bun::toString(embeddedName);
        BunString writtenPath = Bun::toString(filename);
        if (Bun__loadLibrariesBesideAddon(&name, &writtenPath))
            library.reset(dlopen(utf8.legacyCStringPointer(), RTLD_LAZY));
    }
#endif

    if (!library) {
#if OS(WINDOWS)
        DWORD errorId = GetLastError();
        std::unique_ptr<WCHAR[], decltype([](LPWSTR buffer) { LocalFree(buffer); })> messageBuffer;
        DWORD charCount = FormatMessageW(
            FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS | FORMAT_MESSAGE_MAX_WIDTH_MASK, // Prevents automatic line breaks
            NULL, // No source needed when using FORMAT_MESSAGE_FROM_SYSTEM
            errorId,
            MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), // Default language
            reinterpret_cast<LPWSTR>(static_cast<LPWSTR*>(outPtr(messageBuffer))), // Buffer will be allocated by the function
            0, // Minimum size to allocate - 0 means "determine size automatically"
            NULL // No arguments since we're using FORMAT_MESSAGE_IGNORE_INSERTS
        );

        WTF::StringBuilder errorBuilder;
        errorBuilder.append("LoadLibrary failed: "_s);
        if (messageBuffer && charCount > 0) {
            // Trim trailing whitespace, carriage returns, and newlines that FormatMessageW often includes
            while (charCount > 0 && (messageBuffer[charCount - 1] == L'\r' || messageBuffer[charCount - 1] == L'\n' || messageBuffer[charCount - 1] == L' '))
                charCount--;

            errorBuilder.append(WTF::StringView(messageBuffer.get(), charCount, false));
        } else {
            errorBuilder.append("error code "_s);
            errorBuilder.append(WTF::String::number(errorId));
        }
        if (WTF::String unresolved = nodeExeImports.unresolvedImportError(nullptr); !unresolved.isNull())
            errorBuilder.append(" "_s, unresolved, "."_s);

        WTF::String msg = errorBuilder.toString();
#else
        WTF::String msg = WTF::String::fromUTF8(dlerror());
        if (!embeddedName.isNull()) {
            BunString name = Bun::toString(embeddedName);
            auto reason = Bun::OwnedString::adopt(Bun__describeUnusableTmpdir(&name, fromEmbedded));
            if (!reason.isDead())
                msg = makeString(msg, reason.transferToWTFString());
        }
#endif
        return throwError(globalObject, scope, ErrorCode::ERR_DLOPEN_FAILED, msg);
    }

#if OS(WINDOWS)
    if (WTF::String unresolved = nodeExeImports.unresolvedImportError(library.get()); !unresolved.isNull()) {
        return throwError(globalObject, scope, ErrorCode::ERR_DLOPEN_FAILED, makeString("Cannot load native addon "_s, filename, ": "_s, unresolved));
    }
#endif

    if (globalObject->napiModuleRegisterCallCount != 0) {
        // Module self-registered via static constructor(s).
        // Move pending registrations into locals before iterating: an
        // nm_register_func can itself call napi_module_register(), which
        // appends to m_pendingNapiModules. Appending to a WTF::Vector while
        // range-for iterating it reallocates the buffer and leaves the
        // iterator dangling.
        auto pendingNapiModules = std::exchange(globalObject->m_pendingNapiModules, {});
        auto pendingV8Modules = std::exchange(globalObject->m_pendingV8Modules, {});
        auto handle = library.release();

        // Save all NAPI module registrations
        for (auto& mod : pendingNapiModules) {
            auto* heapModule = new napi_module(mod);
            Bun::DLHandleMap::singleton().add(handle, heapModule);
        }

        // Save all V8 C++ module registrations
        for (auto* mod : pendingV8Modules) {
            Bun::DLHandleMap::singleton().add(handle, mod, vm);
        }

        // Run V8 init functions here instead of in node_module_register(). See https://github.com/oven-sh/bun/issues/20454
        for (auto* mod : pendingV8Modules) {
            node::executePendingV8Module(globalObject, mod, strongModule.get());
            RETURN_IF_EXCEPTION(scope, {});
        }

        // Execute all NAPI modules. If an nm_register_func registers more
        // modules re-entrantly, they accumulate back in m_pendingNapiModules;
        // drain those too once the current batch is done.
        for (;;) {
            for (auto& mod : pendingNapiModules) {
                Napi::executePendingNapiModule(globalObject, mod, handle, strongModule.get());
                RETURN_IF_EXCEPTION(scope, {});
            }
            if (globalObject->m_pendingNapiModules.isEmpty())
                break;
            pendingNapiModules = std::exchange(globalObject->m_pendingNapiModules, {});
        }

        return JSValue::encode(jsUndefined());
    }

    // Module didn't self-register on this load. Check if we have cached registrations.
    if (auto cachedModules = Bun::DLHandleMap::singleton().get(library.get())) {
        if (!Bun::DLHandleMap::singleton().claimForVM(library.get(), vm)) {
            return throwError(globalObject, scope, ErrorCode::ERR_DLOPEN_FAILED,
                makeString("Module did not self-register: '"_s, filename, "'."_s));
        }
        auto handle = library.release();

        // Replay all registrations from this handle. napi ones only queue into
        // m_pendingNapiModules; a V8 one runs its nm_register_func right here.
        for (auto& registration : *cachedModules) {
            if (auto* v8Module = std::get_if<Bun::V8ModuleRegistration>(&registration)) {
                node::executePendingV8Module(globalObject, v8Module->module, strongModule.get());
                RETURN_IF_EXCEPTION(scope, {});
            } else {
                napi_module_register(std::get<napi_module*>(registration));
            }
        }

        // Execute all NAPI modules that were just registered. Move to a
        // local first and drain so re-entrant napi_module_register() calls
        // from inside nm_register_func can't invalidate our iterator.
        while (!globalObject->m_pendingNapiModules.isEmpty()) {
            auto pendingNapiModules = std::exchange(globalObject->m_pendingNapiModules, {});
            for (auto& mod : pendingNapiModules) {
                Napi::executePendingNapiModule(globalObject, mod, handle, strongModule.get());
                RETURN_IF_EXCEPTION(scope, {});
            }
        }

        return JSValue::encode(jsUndefined());
    }

#if OS(WINDOWS)
#define dlsym GetProcAddress
#endif

    // TODO(@190n) look for node_register_module_vXYZ according to BuildOptions.reported_nodejs_version
    // and the table at https://github.com/nodejs/node/blob/main/doc/abi_version_registry.json
    auto napi_register_module_v1 = reinterpret_cast<napi_value (*)(napi_env, napi_value)>(dlsym(library.get(), "napi_register_module_v1"));

    auto node_api_module_get_api_version_v1 = reinterpret_cast<int32_t (*)()>(dlsym(library.get(), "node_api_module_get_api_version_v1"));

#if OS(WINDOWS)
#undef dlsym
#endif

    if (!napi_register_module_v1) {
        if (!scope.exception()) [[likely]] {
            JSC::throwTypeError(globalObject, scope, "symbol 'napi_register_module_v1' not found in native module. Is this a Node API (napi) module?"_s);
        }
        return {};
    }
    auto handle = library.release();

    // TODO(@heimskr): get the API version without node_api_module_get_api_version_v1 a different way
    int module_version = 8;
    if (node_api_module_get_api_version_v1) {
        module_version = node_api_module_get_api_version_v1();
    }

    NapiHandleScope handleScope(globalObject);

    EncodedJSValue exportsValue = JSC::JSValue::encode(exports);

    auto filename_cstr = toFileURI(byteCast<char>(utf8.span()));

    napi_module nmodule {
        .nm_version = module_version,
        .nm_flags = 0,
        .nm_filename = filename_cstr.get(),
        .nm_register_func = nullptr,
        .nm_modname = "[no modname]",
        .nm_priv = nullptr,
        .reserved = {},
    };

    static_assert(sizeof(napi_value) == sizeof(EncodedJSValue), "EncodedJSValue must be reinterpretable as a pointer");

    auto env = globalObject->makeNapiEnv(nmodule);
    env->filename = WTF::move(filename_cstr);

    auto encoded = reinterpret_cast<EncodedJSValue>(napi_register_module_v1(env.ptr(), reinterpret_cast<napi_value>(exportsValue)));
    env->throwPendingException();
    RETURN_IF_EXCEPTION(scope, {});
    JSC::JSValue resultValue = encoded == 0 ? exports : JSValue::decode(encoded);

    if (auto resultObject = resultValue.getObject()) {
#if OS(DARWIN) || OS(LINUX) || OS(FREEBSD)
        // If this is a native bundler plugin we want to store the handle from dlopen
        // as we are going to call `dlsym()` on it later to get the plugin implementation.
        const char** pointer_to_plugin_name = (const char**)dlsym(handle, "BUN_PLUGIN_NAME");
#elif OS(WINDOWS)
        const char** pointer_to_plugin_name = (const char**)GetProcAddress(handle, "BUN_PLUGIN_NAME");
#endif
        if (pointer_to_plugin_name) {
            Bun::NapiExternal* napi_external = Bun::NapiExternal::create(vm, globalObject->NapiExternalStructure(), handle, nullptr, nullptr, env.ptr());
            bool success = resultObject->putDirect(vm, WebCore::builtinNames(vm).napiDlopenHandlePrivateName(), napi_external, JSC::PropertyAttribute::DontDelete | JSC::PropertyAttribute::ReadOnly);
            ASSERT(success);
            RETURN_IF_EXCEPTION(scope, {});
        }
    }

    // https://github.com/nodejs/node/blob/2eff28fb7a93d3f672f80b582f664a7c701569fb/src/node_api.cc#L734-L742
    // https://github.com/oven-sh/bun/issues/1288
    if (!resultValue.isEmpty() && (!strongExports || resultValue != strongExports.get())) {
        PutPropertySlot slot(strongModule.get(), false);
        strongModule->put(strongModule.get(), globalObject, builtinNames(vm).exportsPublicName(), resultValue, slot);
        RETURN_IF_EXCEPTION(scope, {});
    }

    return JSValue::encode(resultValue);
}

static void onDidChangeListeners(EventEmitter& eventEmitter, const Identifier& eventName, bool isAdded)
{
    if (eventName.isSymbol())
        return;
    BunString event = Bun::toString(eventName.string());
    Bun__Process__didChangeListeners(defaultGlobalObject(eventEmitter.scriptExecutionContext()->globalObject()), &event, isAdded);
}

extern "C" bool Bun__AOT__isRecordingOrder();

extern "C" bool Bun__Process__isSignalOfEngine(JSGlobalObject* globalObject, int signalNumber)
{
#if OS(LINUX)
    if (signalNumber == g_wtfConfig.sigThreadSuspendResume)
        return true;
    return globalObject->vm().hasCompiledCode() && signalNumber == SIGTRAP && Bun__AOT__isRecordingOrder();
#else
    UNUSED_PARAM(globalObject);
    UNUSED_PARAM(signalNumber);
    return false;
#endif
}

extern "C" JSObject* Bun__Process__object(JSGlobalObject* globalObject)
{
    return defaultGlobalObject(globalObject)->processObject();
}

extern "C" JSObject* Bun__Process__objectIfCreated(JSGlobalObject* globalObject)
{
    auto* realm = defaultGlobalObject(globalObject);
    return realm->hasProcessObject() ? realm->processObject() : nullptr;
}

extern "C" EncodedJSValue Bun__Process__environment(JSGlobalObject* globalObject)
{
    return JSValue::encode(defaultGlobalObject(globalObject)->processEnvObject());
}

extern "C" bool Bun__Process__mustNotRunScript(JSGlobalObject* globalObject)
{
    auto& vm = JSC::getVM(globalObject);
    return vm.hasTerminationRequest() || vm.hasExceptionsAfterHandlingTraps();
}

extern "C" EncodedJSValue Bun__Process__readMember(JSGlobalObject* globalObject, EncodedJSValue target, const EncodedSlice* name, bool isRegisteredSymbol)
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    String characters = Zig::toStringCopy(*name);
    Identifier identifier = isRegisteredSymbol ? Identifier::fromUid(vm.symbolRegistry().symbolForKey(characters)) : Identifier::fromString(vm, characters);
    RELEASE_AND_RETURN(scope, JSValue::encode(JSValue::decode(target).get(globalObject, identifier)));
}

extern "C" JSObject* Bun__Process__internalFunction(JSGlobalObject* globalObject, uint8_t which)
{
    auto& vm = JSC::getVM(globalObject);
    RELEASE_ASSERT(!which);
    return JSFunction::create(vm, globalObject, processObjectInternalsCreateOnWarningCodeGenerator(vm), globalObject);
}
Process::~Process()
{
}

// All of the bytes, to a descriptor that the process has had from its start. Zero, or the number of the error.
#if OS(WINDOWS)
extern "C" bool Bun__Process__writeAllToStdio(int descriptor, FfiSlice<char> bytes);

static int writeToStandardDescriptor(int descriptor, std::span<const char> bytes)
{
    return Bun__Process__writeAllToStdio(descriptor, { bytes.data(), bytes.size() }) ? 0 : EIO;
}
#else
static bool waitUntilWritable(int descriptor)
{
    struct pollfd polled = { descriptor, POLLOUT, 0 };
    int ready;
    do {
        ready = ::poll(&polled, 1, -1);
    } while (ready < 0 && errno == EINTR);
    bool mayBeUnpollableDevice = ready == 1 && polled.revents == POLLNVAL;
    if (!mayBeUnpollableDevice)
        return ready == 1;
    do {
        fd_set writable;
        FD_ZERO(&writable);
        FD_SET(descriptor, &writable);
        ready = ::select(descriptor + 1, nullptr, &writable, nullptr, nullptr);
    } while (ready < 0 && errno == EINTR);
    return ready == 1;
}

static int writeToStandardDescriptor(int descriptor, std::span<const char> bytes)
{
    while (!bytes.empty()) {
        ssize_t written = ::write(descriptor, bytes.data(), bytes.size());
        if (written > 0) {
            bytes = bytes.subspan(static_cast<size_t>(written));
            continue;
        }
        if (written < 0 && errno == EINTR)
            continue;
        if (written < 0 && errno == EAGAIN && waitUntilWritable(descriptor))
            continue;
        return written < 0 ? errno : EIO;
    }
    return 0;
}
#endif

static void writeToStandardError(std::span<const char> bytes)
{
    writeToStandardDescriptor(2, bytes);
}

static void readMembers(Zig::GlobalObject* globalObject, JSValue holder, std::span<const ASCIILiteral> names)
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    if (!holder.isObject())
        return;
    for (auto name : names) {
        holder.get(globalObject, Identifier::fromString(vm, name));
        RETURN_IF_EXCEPTION(scope, void());
    }
}

static void readMembersOfGlobal(Zig::GlobalObject* globalObject, ASCIILiteral global, std::span<const ASCIILiteral> names)
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    JSValue holder = globalObject->get(globalObject, Identifier::fromString(vm, global));
    RETURN_IF_EXCEPTION(scope, void());
    scope.release();
    readMembers(globalObject, holder, names);
}

// A built-in object lists a member from when it is first read. The modules that make process.stderr read these when they load, those of an object in this order,
// whatever the descriptor is. test/aot/parallel/process/keys-of-built-in-objects-behind-a-warning.mjs compares.
static void readMembersThatMakingStandardErrorReads(Zig::GlobalObject* globalObject)
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    static constexpr ASCIILiteral membersOfObject[] = { "freeze"_s, "create"_s, "defineProperty"_s, "keys"_s, "setPrototypeOf"_s, "getPrototypeOf"_s, "defineProperties"_s, "assign"_s, "getOwnPropertyDescriptor"_s, "is"_s };
    static constexpr ASCIILiteral membersOfReflect[] = { "getPrototypeOf"_s, "ownKeys"_s, "getOwnPropertyDescriptor"_s, "defineProperty"_s };
    static constexpr ASCIILiteral membersOfSymbol[] = { "for"_s };
    static constexpr ASCIILiteral membersOfNumber[] = { "isNaN"_s };
    static constexpr ASCIILiteral membersOfPromisePrototype[] = { "finally"_s };
    readMembersOfGlobal(globalObject, "Object"_s, membersOfObject);
    RETURN_IF_EXCEPTION(scope, void());
    readMembersOfGlobal(globalObject, "Reflect"_s, membersOfReflect);
    RETURN_IF_EXCEPTION(scope, void());
    readMembersOfGlobal(globalObject, "Symbol"_s, membersOfSymbol);
    RETURN_IF_EXCEPTION(scope, void());
    readMembersOfGlobal(globalObject, "Number"_s, membersOfNumber);
    RETURN_IF_EXCEPTION(scope, void());
    JSValue promise = globalObject->get(globalObject, Identifier::fromString(vm, "Promise"_s));
    RETURN_IF_EXCEPTION(scope, void());
    if (!promise.isObject())
        return;
    JSValue promisePrototype = promise.get(globalObject, vm.propertyNames->prototype);
    RETURN_IF_EXCEPTION(scope, void());
    scope.release();
    readMembers(globalObject, promisePrototype, membersOfPromisePrototype);
}

static JSValue constructStderr(VM&, JSObject* processObject);

JSC_DEFINE_CUSTOM_GETTER(lazyProcessStderr, (JSGlobalObject * globalObject, EncodedJSValue thisValue, PropertyName name))
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    JSObject* process = asObject(JSValue::decode(thisValue));
    JSValue stream = constructStderr(vm, process);
    RETURN_IF_EXCEPTION(scope, {});
    AllowLazyMaterializationOfImmutableProperties allowMaterialization(vm);
    process->putDirect(vm, name, stream, 0);
    return JSValue::encode(stream);
}

// Appends to the file that its second operand names. Where there is none, or that fails, it calls process.stderr.write.
// It answers true where it has written to the descriptor itself, in the place of the stream that `bun run` makes at this call.
BUN_DEFINE_HOST_FUNCTION(Bun__Process__writeWarning, (JSC::JSGlobalObject * lexicalGlobalObject, CallFrame* callFrame))
{
    auto* globalObject = defaultGlobalObject(lexicalGlobalObject);
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    auto* process = globalObject->processObject();
    if (JSValue file = callFrame->argument(1); file.isString() && asString(file)->length()) {
        auto path = makeUTF8CString(asString(file)->value(globalObject).data);
        RETURN_IF_EXCEPTION(scope, {});
        auto text = callFrame->argument(0).toWTFString(globalObject);
        RETURN_IF_EXCEPTION(scope, {});
        auto bytes = makeUTF8CString(text);
        if (Bun__Node__appendToFile(byteCast<uint8_t>(path.span()).data(), path.length(), byteCast<uint8_t>(bytes.span()).data(), bytes.length()))
            return JSValue::encode(jsUndefined());
    }
    Identifier stderrName = Identifier::fromString(vm, "stderr"_s);
    bool holdsEveryModule = !Bun::hasCompiledModules() && !JSC::Bun__removableFeatureState.isTrimmed;
    unsigned stderrAttributes = 0;
    JSValue stderrProperty = process->getDirect(vm, stderrName, stderrAttributes);
    bool isStderrPlaceholder = stderrProperty && stderrAttributes & PropertyAttribute::CustomValue;
    bool shouldWriteThroughStream = holdsEveryModule || Bindgen::Generated::JSGlobalScope::stdioPorts(globalObject).isObject() || process->staticPropertiesReified() || (stderrProperty && !isStderrPlaceholder);
    if (!shouldWriteThroughStream) {
        readMembersThatMakingStandardErrorReads(globalObject);
        RETURN_IF_EXCEPTION(scope, {});
        // Writing through the stream reads process.stderr, which lists the key from then on.
        if (!isStderrPlaceholder) {
            AllowLazyMaterializationOfImmutableProperties allowMaterialization(vm);
            process->putDirectCustomAccessor(vm, stderrName, CustomGetterSetter::create(vm, lazyProcessStderr, nullptr), static_cast<unsigned>(PropertyAttribute::CustomValue));
        }
        auto text = callFrame->argument(0).toWTFString(globalObject);
        RETURN_IF_EXCEPTION(scope, {});
        auto bytes = makeUTF8CString(text);
        writeToStandardError(byteCast<char>(bytes.span()));
        return JSValue::encode(jsBoolean(true));
    }
    JSValue stream = process->get(globalObject, stderrName);
    RETURN_IF_EXCEPTION(scope, {});
    JSValue write = stream.get(globalObject, builtinNames(vm).writePublicName());
    RETURN_IF_EXCEPTION(scope, {});
    JSC::MarkedArgumentBuffer args;
    args.append(callFrame->argument(0));
    JSC::call(globalObject, write, stream, args, "process.stderr.write is not a function"_s);
    RETURN_IF_EXCEPTION(scope, {});
    return JSValue::encode(jsUndefined());
}

void Process::installDefaultWarningListener(JSC::VM& vm)
{
    auto* globalObject = defaultGlobalObject(this->globalObject());
    JSValue onWarning = JSValue::decode(Bun__Process__createDefaultWarningListener(globalObject));
    if (!onWarning)
        return;
    wrapped().addListener(builtinNames(vm).warningPublicName(), WebCore::JSEventListener::create(*asObject(onWarning), *this, globalObject->world()), false, false);
    // The listener map holds the function weakly and is only marked through this object.
    vm.writeBarrier(this, onWarning);
    wrapped().setThisObject(this);
}
static JSValue constructRawDebug(VM& vm, JSObject* processObject)
{
    auto* globalObject = defaultGlobalObject(processObject->globalObject());
    return JSC::JSFunction::create(vm, globalObject, processObjectInternalsRawDebugCodeGenerator(vm), globalObject);
}

static JSValue constructLoadEnvFile(VM& vm, JSObject* processObject)
{
    auto* globalObject = defaultGlobalObject(processObject->globalObject());
    return JSC::JSFunction::create(vm, globalObject, processObjectInternalsLoadEnvFileCodeGenerator(vm), globalObject);
}

// Lazy PropertyCallback builders that enter JS. reifyAllStaticProperties wraps these in
// DeferTerminationForAWhile; a non-termination throw is cleared+reported so the worker's
// reifyAllStaticProperties (node:worker_threads preload) doesn't leave a pending exception.
// A builder that was not compiled into the executable has not run: whoever reads the property gets the error.
static JSValue callLazyProcessBuilder(VM& vm, JSC::JSGlobalObject* globalObject, JSC::BuiltinCode (*generator)(VM&), const JSC::ArgList& args)
{
    auto scope = DECLARE_TOP_EXCEPTION_SCOPE(vm);
    auto* function = JSC::JSFunction::create(vm, globalObject, generator(vm), globalObject);
    auto result = JSC::profiledCall(globalObject, ProfilingReason::API, function, JSC::getCallData(function), globalObject->globalThis(), args);
    if (auto* exception = scope.exception()) [[unlikely]] {
        if (JSC::AOT::isFunctionDisallowed(function))
            return {};
        (void)scope.tryClearException();
        Zig::GlobalObject::reportUncaughtExceptionAtEventLoop(globalObject, exception);
        RETURN_IF_EXCEPTION(scope, jsUndefined());
        return jsUndefined();
    }
    return result;
}

static JSValue constructFinalization(VM& vm, JSObject* processObject)
{
    auto* globalObject = defaultGlobalObject(processObject->globalObject());
    JSC::MarkedArgumentBuffer args;
    args.append(processObject);
    return callLazyProcessBuilder(vm, globalObject, processObjectInternalsCreateProcessFinalizationCodeGenerator, JSC::ArgList(args));
}

static JSValue constructAllowedNodeEnvironmentFlags(VM& vm, JSObject* processObject)
{
    auto* globalObject = defaultGlobalObject(processObject->globalObject());
    return callLazyProcessBuilder(vm, globalObject, processObjectInternalsBuildAllowedNodeEnvironmentFlagsCodeGenerator, JSC::ArgList());
}

JSValue Process::emitWarning(JSC::JSGlobalObject* lexicalGlobalObject, JSValue warning, JSValue type, JSValue code, JSValue ctor)
{
    auto scope = DECLARE_THROW_SCOPE(JSC::getVM(lexicalGlobalObject));
    Bun__Process__emitWarning(lexicalGlobalObject, JSValue::encode(warning), JSValue::encode(type), JSValue::encode(code), JSValue::encode(ctor));
    RETURN_IF_EXCEPTION(scope, {});
    return jsUndefined();
}
JSC_DEFINE_CUSTOM_GETTER(processExitCode, (JSC::JSGlobalObject * lexicalGlobalObject, JSC::EncodedJSValue thisValue, JSC::PropertyName name))
{
    Process* process = dynamicDowncast<Process>(JSValue::decode(thisValue));
    if (!process) {
        return JSValue::encode(jsUndefined());
    }
    return Bun__Process__getExitCode(process->globalObject());
}

JSC_DEFINE_CUSTOM_SETTER(setProcessExitCode, (JSC::JSGlobalObject * lexicalGlobalObject, JSC::EncodedJSValue thisValue, JSC::EncodedJSValue value, JSC::PropertyName))
{
    Process* process = dynamicDowncast<Process>(JSValue::decode(thisValue));
    if (!process) {
        return false;
    }
    UNUSED_PARAM(lexicalGlobalObject);
    return Bun__Process__setExitCode(process->globalObject(), value);
}

JSC_DEFINE_CUSTOM_GETTER(processConnected, (JSC::JSGlobalObject * lexicalGlobalObject, JSC::EncodedJSValue thisValue, JSC::PropertyName name))
{
    Process* process = dynamicDowncast<Process>(JSValue::decode(thisValue));
    if (!process) {
        return JSValue::encode(jsUndefined());
    }

    return JSValue::encode(jsBoolean(JSC::callRemovable<Bun::Feature::Ipc, JSC::RemovedFeatureStub::ReturnDefault, Bun__GlobalObject__connectedIPC>(process->globalObject())));
}
JSC_DEFINE_CUSTOM_SETTER(setProcessConnected, (JSC::JSGlobalObject * lexicalGlobalObject, JSC::EncodedJSValue thisValue, JSC::EncodedJSValue value, JSC::PropertyName))
{
    return false;
}

// process.report.getReport(): cold and large, favour size.
__attribute__((minsize)) static JSValue constructReportObjectComplete(VM& vm, Zig::GlobalObject* globalObject, const String& fileName)
{
    auto scope = DECLARE_THROW_SCOPE(vm);
#if !OS(WINDOWS)
    auto constructUserLimits = [&]() -> JSValue {
        JSC::JSObject* userLimits = JSC::constructEmptyObject(globalObject, globalObject->objectPrototype(), 11);
        RETURN_IF_EXCEPTION(scope, {});

        static constexpr int resourceLimits[] = {
            RLIMIT_CORE,
            RLIMIT_DATA,
            RLIMIT_FSIZE,
            RLIMIT_MEMLOCK,
            RLIMIT_RSS,
            RLIMIT_NOFILE,
            RLIMIT_STACK,
            RLIMIT_CPU,
            RLIMIT_NPROC,
            RLIMIT_AS,
        };

        static constexpr ASCIILiteral labels[] = {
            "core_file_size_blocks"_s,
            "data_seg_size_kbytes"_s,
            "file_size_blocks"_s,
            "max_locked_memory_bytes"_s,
            "max_memory_size_kbytes"_s,
            "open_files"_s,
            "stack_size_bytes"_s,
            "cpu_time_seconds"_s,
            "max_user_processes"_s,
            "virtual_memory_kbytes"_s,
        };

        for (size_t i = 0; i < std::size(resourceLimits); i++) {
            // Node leaves out a limit it cannot read.
            struct rlimit limit;
            if (getrlimit(resourceLimits[i], &limit) != 0)
                continue;
            JSC::JSObject* limitObject = JSC::constructEmptyObject(globalObject, globalObject->objectPrototype(), 2);
            RETURN_IF_EXCEPTION(scope, {});

            JSValue soft = limit.rlim_cur == RLIM_INFINITY ? JSC::jsString(vm, String("unlimited"_s)) : JSC::jsNumber(limit.rlim_cur);

            JSValue hard = limit.rlim_max == RLIM_INFINITY ? JSC::jsString(vm, String("unlimited"_s)) : JSC::jsNumber(limit.rlim_max);

            putDirectNamed(vm, limitObject, "soft"_s, soft);
            putDirectNamed(vm, limitObject, "hard"_s, hard);

            userLimits->putDirect(vm, JSC::Identifier::fromString(vm, labels[i]), limitObject, 0);
        }

        return userLimits;
    };

    auto constructResourceUsage = [&]() -> JSC::JSValue {
        JSC::JSObject* resourceUsage = JSC::constructEmptyObject(globalObject, globalObject->objectPrototype(), 11);
        RETURN_IF_EXCEPTION(scope, {});

        rusage usage;

        getrusage(RUSAGE_SELF, &usage);

        // Bytes, like Node's report: rss is the current value, maxRss the peak.
        size_t rss = 0;
        size_t maxRss = 0;
        getRSS(&rss);
        getPeakRSS(&maxRss);

        putDirectNamed(vm, resourceUsage, "free_memory"_s, JSC::jsNumber(usage.ru_maxrss));
        putDirectNamed(vm, resourceUsage, "total_memory"_s, JSC::jsNumber(usage.ru_maxrss));
        putDirectNamed(vm, resourceUsage, "rss"_s, JSC::jsNumber(rss));
        putDirectNamed(vm, resourceUsage, "available_memory"_s, JSC::jsNumber(usage.ru_maxrss));
        putDirectNamed(vm, resourceUsage, "userCpuSeconds"_s, JSC::jsNumber(usage.ru_utime.tv_sec));
        putDirectNamed(vm, resourceUsage, "kernelCpuSeconds"_s, JSC::jsNumber(usage.ru_stime.tv_sec));
        putDirectNamed(vm, resourceUsage, "cpuConsumptionPercent"_s, JSC::jsNumber(usage.ru_utime.tv_sec));
        putDirectNamed(vm, resourceUsage, "userCpuConsumptionPercent"_s, JSC::jsNumber(usage.ru_utime.tv_sec));
        putDirectNamed(vm, resourceUsage, "kernelCpuConsumptionPercent"_s, JSC::jsNumber(usage.ru_utime.tv_sec));
        putDirectNamed(vm, resourceUsage, "maxRss"_s, JSC::jsNumber(maxRss));

        JSC::JSObject* pageFaults = JSC::constructEmptyObject(globalObject, globalObject->objectPrototype(), 2);
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, pageFaults, "IORequired"_s, JSC::jsNumber(usage.ru_majflt));
        putDirectNamed(vm, pageFaults, "IONotRequired"_s, JSC::jsNumber(usage.ru_minflt));

        putDirectNamed(vm, resourceUsage, "pageFaults"_s, pageFaults);

        JSC::JSObject* fsActivity = JSC::constructEmptyObject(globalObject, globalObject->objectPrototype(), 2);
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, fsActivity, "reads"_s, JSC::jsNumber(usage.ru_inblock));
        putDirectNamed(vm, fsActivity, "writes"_s, JSC::jsNumber(usage.ru_oublock));

        putDirectNamed(vm, resourceUsage, "fsActivity"_s, fsActivity);

        return resourceUsage;
    };

    auto constructHeader = [&]() -> JSC::JSValue {
        JSC::JSObject* header = JSC::constructEmptyObject(globalObject, globalObject->objectPrototype());
        RETURN_IF_EXCEPTION(scope, {});

        putDirectNamed(vm, header, "reportVersion"_s, JSC::jsNumber(3));
        putDirectNamed(vm, header, "event"_s, JSC::jsString(vm, String("JavaScript API"_s)));
        putDirectNamed(vm, header, "trigger"_s, JSC::jsString(vm, String("GetReport"_s)));
        if (fileName.isEmpty()) {
            putDirectNamed(vm, header, "filename"_s, JSC::jsNull());
        } else {
            putDirectNamed(vm, header, "filename"_s, JSC::jsString(vm, fileName));
        }

        double time = WTF::jsCurrentTime();
        char timeBuf[64] = { 0 };
        Bun::toISOString(vm, time, timeBuf);
        auto timeStamp = WTF::String::fromLatin1(timeBuf);

        putDirectNamed(vm, header, "dumpEventTime"_s, JSC::numberToString(vm, time, 10));
        putDirectNamed(vm, header, "dumpEventTimeStamp"_s, JSC::jsString(vm, timeStamp));
        putDirectNamed(vm, header, "processId"_s, JSC::jsNumber(getpid()));
        // TODO:
        putDirectNamed(vm, header, "threadId"_s, JSC::jsNumber(0));

        {
            char cwd[PATH_MAX] = { 0 };

            if (getcwd(cwd, PATH_MAX) == nullptr) {
                cwd[0] = '.';
                cwd[1] = '\0';
            }

            putDirectNamed(vm, header, "cwd"_s, JSC::jsString(vm, String::fromUTF8ReplacingInvalidSequences(std::span { reinterpret_cast<const Latin1Character*>(cwd), strlen(cwd) })));
            RETURN_IF_EXCEPTION(scope, {});
        }

        JSValue commandLine = JSValue::decode(Bun__Process__createExecArgv(globalObject));
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, header, "commandLine"_s, commandLine);
        putDirectNamed(vm, header, "nodejsVersion"_s, JSC::jsString(vm, String::fromLatin1(REPORTED_NODEJS_VERSION)));
        putDirectNamed(vm, header, "wordSize"_s, JSC::jsNumber(64));
        putDirectNamed(vm, header, "arch"_s, constructArch(vm, header));
        putDirectNamed(vm, header, "platform"_s, constructPlatform(vm, header));
        JSValue componentVersions = constructVersions(vm, header);
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, header, "componentVersions"_s, componentVersions);
        JSValue release = constructProcessReleaseObject(vm, header);
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, header, "release"_s, release);

        {
            // uname
            struct utsname buf;
            if (uname(&buf) != 0) {
                memset(&buf, 0, sizeof(buf));
            }

            putDirectNamed(vm, header, "osName"_s, JSC::jsString(vm, String::fromUTF8ReplacingInvalidSequences(std::span { reinterpret_cast<const Latin1Character*>(buf.sysname), strlen(buf.sysname) })));
            putDirectNamed(vm, header, "osRelease"_s, JSC::jsString(vm, String::fromUTF8ReplacingInvalidSequences(std::span { reinterpret_cast<const Latin1Character*>(buf.release), strlen(buf.release) })));
            putDirectNamed(vm, header, "osVersion"_s, JSC::jsString(vm, String::fromUTF8ReplacingInvalidSequences(std::span { reinterpret_cast<const Latin1Character*>(buf.version), strlen(buf.version) })));
            putDirectNamed(vm, header, "osMachine"_s, JSC::jsString(vm, String::fromUTF8ReplacingInvalidSequences(std::span { reinterpret_cast<const Latin1Character*>(buf.machine), strlen(buf.machine) })));
        }

        // host
        {
            // TODO: use HOSTNAME_MAX
            char host[1024] = { 0 };
            if (gethostname(host, 1024) != 0) {
                host[0] = '0';
            }

            putDirectNamed(vm, header, "host"_s, JSC::jsString(vm, String::fromUTF8ReplacingInvalidSequences(std::span { reinterpret_cast<const Latin1Character*>(host), strlen(host) })));
        }

#if OS(LINUX)
#ifdef __GNU_LIBRARY__
        putDirectNamed(vm, header, "glibcVersionCompiler"_s, JSC::jsString(vm, makeString(__GLIBC__, '.', __GLIBC_MINOR__)));
        putDirectNamed(vm, header, "glibcVersionRuntime"_s, JSC::jsString(vm, String::fromUTF8(gnu_get_libc_version())));
#else
#endif
#endif

        auto* cpusArray = JSC::constructEmptyArray(globalObject, nullptr);
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, header, "cpus"_s, cpusArray);
        auto* networkInterfacesArray = JSC::constructEmptyArray(globalObject, nullptr);
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, header, "networkInterfaces"_s, networkInterfacesArray);

        return header;
    };

    auto constructJavaScriptHeap = [&]() -> JSC::JSValue {
        JSC::JSObject* heap = JSC::constructEmptyObject(globalObject, globalObject->objectPrototype(), 16);
        RETURN_IF_EXCEPTION(scope, {});

        JSC::JSObject* heapSpaces = JSC::constructEmptyObject(globalObject, globalObject->objectPrototype(), 9);
        putDirectNamed(vm, heapSpaces, "read_only_space"_s, JSC::constructEmptyObject(globalObject));
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, heapSpaces, "new_space"_s, JSC::constructEmptyObject(globalObject));
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, heapSpaces, "old_space"_s, JSC::constructEmptyObject(globalObject));
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, heapSpaces, "code_space"_s, JSC::constructEmptyObject(globalObject));
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, heapSpaces, "shared_space"_s, JSC::constructEmptyObject(globalObject));
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, heapSpaces, "new_large_object_space"_s, JSC::constructEmptyObject(globalObject));
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, heapSpaces, "large_object_space"_s, JSC::constructEmptyObject(globalObject));
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, heapSpaces, "code_large_object_space"_s, JSC::constructEmptyObject(globalObject));
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, heapSpaces, "shared_large_object_space"_s, JSC::constructEmptyObject(globalObject));
        RETURN_IF_EXCEPTION(scope, {});

        putDirectNamed(vm, heap, "totalMemory"_s, JSC::jsNumber(WTF::ramSize()));
        putDirectNamed(vm, heap, "executableMemory"_s, jsNumber(0));
        putDirectNamed(vm, heap, "totalCommittedMemory"_s, jsNumber(0));
        putDirectNamed(vm, heap, "availableMemory"_s, jsNumber(0));
        putDirectNamed(vm, heap, "totalGlobalHandlesMemory"_s, jsNumber(0));
        putDirectNamed(vm, heap, "usedGlobalHandlesMemory"_s, jsNumber(0));
        putDirectNamed(vm, heap, "usedMemory"_s, jsNumber(0));
        putDirectNamed(vm, heap, "memoryLimit"_s, jsNumber(0));
        putDirectNamed(vm, heap, "mallocedMemory"_s, jsNumber(0));
        putDirectNamed(vm, heap, "externalMemory"_s, JSC::jsNumber(vm.heap.externalMemorySize()));
        putDirectNamed(vm, heap, "peakMallocedMemory"_s, jsNumber(0));
        putDirectNamed(vm, heap, "nativeContextCount"_s, JSC::jsNumber(1));
        putDirectNamed(vm, heap, "detachedContextCount"_s, JSC::jsNumber(0));
        putDirectNamed(vm, heap, "doesZapGarbage"_s, JSC::jsNumber(0));
        putDirectNamed(vm, heap, "heapSpaces"_s, heapSpaces);

        return heap;
    };

    auto constructUVThreadResourceUsage = [&]() -> JSC::JSValue {
        JSC::JSObject* uvthreadResourceUsage = JSC::constructEmptyObject(globalObject, globalObject->objectPrototype(), 6);
        RETURN_IF_EXCEPTION(scope, {});

        putDirectNamed(vm, uvthreadResourceUsage, "userCpuSeconds"_s, JSC::jsNumber(0));
        putDirectNamed(vm, uvthreadResourceUsage, "kernelCpuSeconds"_s, JSC::jsNumber(0));
        putDirectNamed(vm, uvthreadResourceUsage, "cpuConsumptionPercent"_s, JSC::jsNumber(0));
        putDirectNamed(vm, uvthreadResourceUsage, "userCpuConsumptionPercent"_s, JSC::jsNumber(0));
        putDirectNamed(vm, uvthreadResourceUsage, "kernelCpuConsumptionPercent"_s, JSC::jsNumber(0));

        JSC::JSObject* fsActivity = JSC::constructEmptyObject(globalObject, globalObject->objectPrototype(), 2);
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, fsActivity, "reads"_s, JSC::jsNumber(0));
        putDirectNamed(vm, fsActivity, "writes"_s, JSC::jsNumber(0));

        putDirectNamed(vm, uvthreadResourceUsage, "fsActivity"_s, fsActivity);

        return uvthreadResourceUsage;
    };

    auto constructJavaScriptStack = [&]() -> JSC::JSValue {
        JSC::JSObject* javascriptStack = JSC::constructEmptyObject(globalObject, globalObject->objectPrototype(), 3);
        RETURN_IF_EXCEPTION(scope, {});

        javascriptStack->putDirect(vm, vm.propertyNames->message, JSC::jsString(vm, String("Error [ERR_SYNTHETIC]: JavaScript Callstack"_s)), 0);

        // TODO: allow errors as an argument
        {
            WTF::Vector<JSC::StackFrame> stackFrames;
            vm.interpreter.getStackTrace(javascriptStack, stackFrames, 1);
            String name = "Error"_s;
            String message = "JavaScript Callstack"_s;
            OrdinalNumber line = OrdinalNumber::beforeFirst();
            OrdinalNumber column = OrdinalNumber::beforeFirst();
            WTF::String sourceURL;
            WTF::String stackProperty = Bun::formatStackTrace(
                vm, globalObject, globalObject, name, message,
                line, column,
                sourceURL, stackFrames, nullptr);
            RETURN_IF_EXCEPTION(scope, {});

            WTF::String stack;
            // first line after "Error:"
            size_t firstLine = stackProperty.find('\n');
            if (firstLine != WTF::notFound) {
                stack = stackProperty.substring(firstLine + 1);
            }

            JSC::JSArray* stackArray = JSC::constructEmptyArray(globalObject, nullptr);
            RETURN_IF_EXCEPTION(scope, {});

            stack.split('\n', [&](const WTF::StringView& line) {
                stackArray->push(globalObject, JSC::jsString(vm, line.toString().trim(isASCIIWhitespace)));
                RETURN_IF_EXCEPTION(scope, );
            });
            RETURN_IF_EXCEPTION(scope, {});

            javascriptStack->putDirect(vm, vm.propertyNames->stack, stackArray, 0);
        }

        JSC::JSObject* errorProperties = JSC::constructEmptyObject(globalObject, globalObject->objectPrototype(), 1);
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, errorProperties, "code"_s, JSC::jsString(vm, String("ERR_SYNTHETIC"_s)));
        putDirectNamed(vm, javascriptStack, "errorProperties"_s, errorProperties);
        return javascriptStack;
    };

    auto constructSharedObjects = [&]() -> JSC::JSValue {
        JSC::JSObject* sharedObjects = JSC::constructEmptyArray(globalObject, nullptr);
        RETURN_IF_EXCEPTION(scope, {});

        // TODO:

        return sharedObjects;
    };

    auto constructLibUV = [&]() -> JSC::JSValue {
        JSC::JSObject* libuv = JSC::constructEmptyArray(globalObject, nullptr);
        RETURN_IF_EXCEPTION(scope, {});

        // TODO:

        return libuv;
    };

    auto constructWorkers = [&]() -> JSC::JSValue {
        JSC::JSObject* workers = JSC::constructEmptyArray(globalObject, nullptr);
        RETURN_IF_EXCEPTION(scope, {});

        // TODO:

        return workers;
    };

    auto constructEnvironmentVariables = [&]() -> JSC::JSValue {
        return globalObject->processEnvObject();
    };

    auto constructCpus = [&]() -> JSC::JSValue {
        JSC::JSObject* cpus = JSC::constructEmptyArray(globalObject, nullptr);
        RETURN_IF_EXCEPTION(scope, {});

        // TODO:

        return cpus;
    };

    auto constructNetworkInterfaces = [&]() -> JSC::JSValue {
        JSC::JSObject* networkInterfaces = JSC::constructEmptyArray(globalObject, nullptr);
        RETURN_IF_EXCEPTION(scope, {});

        // TODO:

        return networkInterfaces;
    };

    auto constructNativeStack = [&]() -> JSC::JSValue {
        JSC::JSObject* nativeStack = JSC::constructEmptyArray(globalObject, nullptr);
        RETURN_IF_EXCEPTION(scope, {});

        // TODO:

        return nativeStack;
    };

    {
        JSC::JSObject* report = JSC::constructEmptyObject(globalObject, globalObject->objectPrototype(), 19);
        RETURN_IF_EXCEPTION(scope, {});

        JSValue header = constructHeader();
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, report, "header"_s, header);
        JSValue javascriptStack = constructJavaScriptStack();
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, report, "javascriptStack"_s, javascriptStack);
        JSValue javascriptHeap = constructJavaScriptHeap();
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, report, "javascriptHeap"_s, javascriptHeap);
        JSValue nativeStack = constructNativeStack();
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, report, "nativeStack"_s, nativeStack);
        JSValue resourceUsage = constructResourceUsage();
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, report, "resourceUsage"_s, resourceUsage);
        JSValue uvthreadResourceUsage = constructUVThreadResourceUsage();
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, report, "uvthreadResourceUsage"_s, uvthreadResourceUsage);
        JSValue libuv = constructLibUV();
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, report, "libuv"_s, libuv);
        JSValue workers = constructWorkers();
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, report, "workers"_s, workers);
        JSValue environmentVariables = constructEnvironmentVariables();
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, report, "environmentVariables"_s, environmentVariables);
        JSValue userLimits = constructUserLimits();
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, report, "userLimits"_s, userLimits);
        JSValue sharedObjects = constructSharedObjects();
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, report, "sharedObjects"_s, sharedObjects);
        JSValue cpus = constructCpus();
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, report, "cpus"_s, cpus);
        JSValue networkInterfaces = constructNetworkInterfaces();
        RETURN_IF_EXCEPTION(scope, {});
        putDirectNamed(vm, report, "networkInterfaces"_s, networkInterfaces);

        return report;
    }
#else // OS(WINDOWS)
    // Forward declaration - implemented in BunProcessReportObjectWindows.cpp
    JSValue constructReportObjectWindows(VM & vm, Zig::GlobalObject * globalObject, Process * process);

    // Get the Process object - needed for accessing report settings
    Process* process = globalObject->processObject();

    RELEASE_AND_RETURN(scope, constructReportObjectWindows(vm, globalObject, process));
#endif
}

JSC_DEFINE_HOST_FUNCTION(Process_functionGetReport, (JSGlobalObject * globalObject, JSC::CallFrame* callFrame))
{
    BUN_REMOVABLE_HOST_FUNCTION_DEFINITION(ProcessReport, Process_functionGetReport);
    auto& vm = JSC::getVM(globalObject);
    // TODO: node:vm
    return JSValue::encode(constructReportObjectComplete(vm, uncheckedDowncast<Zig::GlobalObject>(globalObject), String()));
}

JSC_DEFINE_HOST_FUNCTION(Process_functionWriteReport, (JSGlobalObject * globalObject, JSC::CallFrame* callFrame))
{
    BUN_REMOVABLE_HOST_FUNCTION_DEFINITION(ProcessReport, Process_functionWriteReport);
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    // TODO:
    return JSValue::encode(callFrame->argument(0));
}

static JSValue constructProcessReportObject(VM& vm, JSObject* processObject)
{
    auto* globalObject = processObject->globalObject();
    auto process = uncheckedDowncast<Process>(processObject);

    auto scope = DECLARE_TOP_EXCEPTION_SCOPE(vm);
    auto* report = JSC::constructEmptyObject(globalObject, globalObject->objectPrototype(), 10);
    putDirectNamed(vm, report, "compact"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, report, "directory"_s, JSC::jsEmptyString(vm));
    putDirectNamed(vm, report, "filename"_s, JSC::jsEmptyString(vm));
    putDirectNamed(vm, report, "getReport"_s, JSC::JSFunction::create(vm, globalObject, 0, String("getReport"_s), Process_functionGetReport, ImplementationVisibility::Public));
    putDirectNamed(vm, report, "reportOnFatalError"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, report, "reportOnSignal"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, report, "reportOnUncaughtException"_s, JSC::jsBoolean(Bun__Process__hasCaptureCallback(process->globalObject())));
    putDirectNamed(vm, report, "excludeEnv"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, report, "excludeEnv"_s, JSC::jsString(vm, String("SIGUSR2"_s)));
    putDirectNamed(vm, report, "writeReport"_s, JSC::JSFunction::create(vm, globalObject, 1, String("writeReport"_s), Process_functionWriteReport, ImplementationVisibility::Public));
    RETURN_IF_EXCEPTION(scope, {});
    return report;
}

__attribute__((minsize)) static JSValue constructProcessConfigObject(VM& vm, JSObject* processObject)
{
    auto* globalObject = processObject->globalObject();
    //   target_defaults:
    //    { cflags: [],
    //      default_configuration: 'Release',
    //      defines: [],
    //      include_dirs: [],
    //      libraries: [] },
    //   variables:
    //    {
    //      host_arch: 'x64',
    //      napi_build_version: 5,
    //      node_install_npm: 'true',
    //      node_prefix: '',
    //      node_shared_cares: 'false',
    //      node_shared_http_parser: 'false',
    //      node_shared_libuv: 'false',
    //      node_shared_zlib: 'false',
    //      node_use_openssl: 'true',
    //      node_shared_openssl: 'false',
    //      strict_aliasing: 'true',
    //      target_arch: 'x64',
    //      v8_use_snapshot: 1
    //    }
    // }
    // Lazy property builder: exceptions must not propagate into
    // reifyStaticProperty, which performs no exception check.
    auto scope = DECLARE_TOP_EXCEPTION_SCOPE(vm);
    JSC::JSObject* config = JSC::constructEmptyObject(globalObject, globalObject->objectPrototype(), 2);
    JSC::JSObject* variables = JSC::constructEmptyObject(globalObject, globalObject->objectPrototype(), 2);
    JSC::JSArray* shareableBuiltins = JSC::constructEmptyArray(globalObject, nullptr);
    if (auto* exception = scope.exception()) [[unlikely]] {
        (void)scope.tryClearException();
        Zig::GlobalObject::reportUncaughtExceptionAtEventLoop(globalObject, exception);
        RETURN_IF_EXCEPTION(scope, JSC::jsUndefined());
        return JSC::jsUndefined();
    }
    putDirectNamed(vm, variables, "v8_enable_i18n_support"_s, JSC::jsNumber(1));
    putDirectNamed(vm, variables, "enable_lto"_s, JSC::jsBoolean(false));
    // Node 26's common.gypi evaluates enable_thin_lto/lto_jobs conditions; gyp
    // hard-fails on undefined variables, so node-gyp builds need them present.
    putDirectNamed(vm, variables, "enable_thin_lto"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "lto_jobs"_s, JSC::jsString(vm, String(""_s)));
    putDirectNamed(vm, variables, "node_module_version"_s, JSC::jsNumber(REPORTED_NODEJS_ABI_VERSION));
    putDirectNamed(vm, variables, "napi_build_version"_s, JSC::jsNumber(Napi::DEFAULT_NAPI_VERSION));
    putDirectNamed(vm, variables, "node_builtin_shareable_builtins"_s, shareableBuiltins);
    putDirectNamed(vm, variables, "node_byteorder"_s, JSC::jsString(vm, String("little"_s)));
    // Bun does not parse the NODE_OPTIONS environment variable, so report the
    // same value as a Node build compiled --without-node-options; upstream
    // tests gate NODE_OPTIONS-dependent cases on this key.
    putDirectNamed(vm, variables, "node_without_node_options"_s, JSC::jsBoolean(true));
    putDirectNamed(vm, variables, "clang"_s, JSC::jsNumber(0));

    putDirectNamed(vm, config, "target_defaults"_s, JSC::constructEmptyObject(globalObject));
    putDirectNamed(vm, config, "variables"_s, variables);

#if OS(WINDOWS)
    putDirectNamed(vm, variables, "control_flow_guard"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "coverage"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "dcheck_always_on"_s, JSC::jsNumber(0));
    putDirectNamed(vm, variables, "debug_nghttp2"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "debug_node"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "enable_lto"_s, JSC::jsBoolean(false));
    // Node 26's common.gypi evaluates enable_thin_lto/lto_jobs conditions; gyp
    // hard-fails on undefined variables, so node-gyp builds need them present.
    putDirectNamed(vm, variables, "enable_thin_lto"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "lto_jobs"_s, JSC::jsString(vm, String(""_s)));
    putDirectNamed(vm, variables, "enable_pgo_generate"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "enable_pgo_use"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "error_on_warn"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "force_dynamic_crt"_s, JSC::jsNumber(0));
    putDirectNamed(vm, variables, "napi_build_version"_s, JSC::jsNumber(Napi::DEFAULT_NAPI_VERSION));
    putDirectNamed(vm, variables, "nasm_version"_s, JSC::jsNumber(2));
#elif OS(MACOS)
    // Real Node on macOS reports clang=1; common.gypi only applies
    // CLANG_CXX_LANGUAGE_STANDARD (gnu++20) to addon builds when clang==1,
    // and Apple clang's default standard is far older.
    putDirectNamed(vm, variables, "clang"_s, JSC::jsNumber(1));
    putDirectNamed(vm, variables, "control_flow_guard"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "coverage"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "dcheck_always_on"_s, JSC::jsNumber(0));
    putDirectNamed(vm, variables, "debug_nghttp2"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "debug_node"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "enable_lto"_s, JSC::jsBoolean(false));
    // Node 26's common.gypi evaluates enable_thin_lto/lto_jobs conditions; gyp
    // hard-fails on undefined variables, so node-gyp builds need them present.
    putDirectNamed(vm, variables, "enable_thin_lto"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "lto_jobs"_s, JSC::jsString(vm, String(""_s)));
    putDirectNamed(vm, variables, "enable_pgo_generate"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "enable_pgo_use"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "error_on_warn"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "force_dynamic_crt"_s, JSC::jsNumber(0));
#if CPU(ARM64)
    putDirectNamed(vm, variables, "arm_fpu"_s, JSC::jsString(vm, String("neon"_s)));
#endif
#elif OS(LINUX) || OS(FREEBSD)
    putDirectNamed(vm, variables, "control_flow_guard"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "coverage"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "dcheck_always_on"_s, JSC::jsNumber(0));
    putDirectNamed(vm, variables, "debug_nghttp2"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "debug_node"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "enable_lto"_s, JSC::jsBoolean(false));
    // Node 26's common.gypi evaluates enable_thin_lto/lto_jobs conditions; gyp
    // hard-fails on undefined variables, so node-gyp builds need them present.
    putDirectNamed(vm, variables, "enable_thin_lto"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "lto_jobs"_s, JSC::jsString(vm, String(""_s)));
    putDirectNamed(vm, variables, "enable_pgo_generate"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "enable_pgo_use"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "error_on_warn"_s, JSC::jsBoolean(false));
    putDirectNamed(vm, variables, "force_dynamic_crt"_s, JSC::jsNumber(0));
    putDirectNamed(vm, variables, "napi_build"_s, JSC::jsString(vm, String("0.0"_s)));
#else
#error "Unsupported OS"
#endif

#if CPU(X86_64)
    putDirectNamed(vm, variables, "host_arch"_s, JSC::jsString(vm, String("x64"_s)));
    putDirectNamed(vm, variables, "target_arch"_s, JSC::jsString(vm, String("x64"_s)));
#elif CPU(ARM64)
    putDirectNamed(vm, variables, "host_arch"_s, JSC::jsString(vm, String("arm64"_s)));
    putDirectNamed(vm, variables, "target_arch"_s, JSC::jsString(vm, String("arm64"_s)));
#else
#error "Unsupported architecture"
#endif

#if ASAN_ENABLED
    // TODO: figure out why this causes v8.test.ts to fail.
    // variables->putDirect(vm, JSC::Identifier::fromString(vm, "asan"_s), JSC::jsNumber(1), 0);
    putDirectNamed(vm, variables, "asan"_s, JSC::jsNumber(0));
#else
    putDirectNamed(vm, variables, "asan"_s, JSC::jsNumber(0));
#endif

    config->freeze(vm);
    RETURN_IF_EXCEPTION(scope, {});
    return config;
}

static JSValue constructProcessHrtimeObject(VM& vm, JSObject* processObject)
{
    auto* globalObject = processObject->globalObject();
    JSC::JSFunction* hrtime = JSC::JSFunction::create(vm, globalObject, 0, String("hrtime"_s), Bindgen::Generated::NodeProcess::jsHrtime, ImplementationVisibility::Public);

    JSC::JSFunction* hrtimeBigInt = JSC::JSFunction::create(vm, globalObject, 0, String("bigint"_s), Bindgen::Generated::NodeProcess::jsHrtimeBigint, ImplementationVisibility::Public);

    putDirectNamed(vm, hrtime, "bigint"_s, hrtimeBigInt);

    return hrtime;
}
enum class BunProcessStdinFdType : int32_t {
    file = 0,
    pipe = 1,
    socket = 2,
};
extern "C" BunProcessStdinFdType Bun__Process__getStdinFdType(void*, int fd);

extern "C" void Bun__ForceFileSinkToBeSynchronousForProcessObjectStdio(JSC::JSGlobalObject*, JSC::EncodedJSValue);
// node:worker_threads worker: process.stdout/stderr forward to the parent Worker's
// worker.stdout/stderr over a MessagePort; process.stdin is port-fed for { stdin: true }
// and otherwise an already-ended Readable (never the process-wide fd 0). fd 0/1/2 selects the port.
static JSValue constructNodeWorkerStdioStream(JSC::JSGlobalObject* globalObject, JSC::JSObject* processObject, JSObject* ports, int fd)
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_TOP_EXCEPTION_SCOPE(vm);
    JSC::JSFunction* getStream = JSC::JSFunction::create(vm, globalObject, processObjectInternalsGetNodeWorkerStdioStreamCodeGenerator(vm), globalObject);
    JSC::MarkedArgumentBuffer args;
    args.append(processObject);
    args.append(JSC::jsNumber(fd));
    args.append(ports);
    auto result = JSC::profiledCall(globalObject, ProfilingReason::API, getStream, JSC::getCallData(getStream), globalObject->globalThis(), args);
    if (auto* exception = scope.exception()) {
        if (JSC::AOT::isFunctionDisallowed(getStream))
            return {};
        (void)scope.tryClearException();
        Zig::GlobalObject::reportUncaughtExceptionAtEventLoop(globalObject, exception);
        RETURN_IF_EXCEPTION(scope, jsUndefined());
        return jsUndefined();
    }
    return result;
}

// What the traps of getLightStdioWriteStreams() and getLightStdinStream() call. The function that makes the whole stream was left out of the executable, and a call of it says so.
static EncodedJSValue throwThatStreamWasLeftOut(JSGlobalObject* globalObject, JSC::JSFunction* makesWholeStream)
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    if (JSC::AOT::isFunctionDisallowed(makesWholeStream)) {
        JSC::MarkedArgumentBuffer args;
        JSC::profiledCall(globalObject, ProfilingReason::API, makesWholeStream, JSC::getCallData(makesWholeStream), globalObject->globalThis(), args);
        RETURN_IF_EXCEPTION(scope, {});
    }
    return throwVMTypeError(globalObject, scope, "This standard stream was made without its other members"_s);
}

JSC_DEFINE_HOST_FUNCTION(Process_functionNeedsWholeOutputStream, (JSC::JSGlobalObject * globalObject, CallFrame*))
{
    auto& vm = JSC::getVM(globalObject);
    return throwThatStreamWasLeftOut(globalObject, JSC::JSFunction::create(vm, globalObject, processObjectInternalsGetStdioWriteStreamCodeGenerator(vm), globalObject));
}

JSC_DEFINE_HOST_FUNCTION(Process_functionNeedsWholeInputStream, (JSC::JSGlobalObject * globalObject, CallFrame*))
{
    auto& vm = JSC::getVM(globalObject);
    return throwThatStreamWasLeftOut(globalObject, JSC::JSFunction::create(vm, globalObject, processObjectInternalsGetStdinStreamCodeGenerator(vm), globalObject));
}

// object[name](arguments). A program can change what a name holds, so what is found there is called only if it can be.
static JSValue callMethod(JSC::JSGlobalObject* globalObject, JSValue object, ASCIILiteral name, const JSC::ArgList& arguments)
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    JSValue method = object.get(globalObject, Identifier::fromString(vm, name));
    RETURN_IF_EXCEPTION(scope, {});
    JSC::CallData callData = JSC::getCallData(method);
    if (callData.type == JSC::CallData::Type::None) {
        throwTypeError(globalObject, scope, makeString(name, " is not a function"_s));
        return {};
    }
    RELEASE_AND_RETURN(scope, JSC::profiledCall(globalObject, ProfilingReason::API, method, callData, object, arguments));
}

// write(data) of the sink of the descriptor
JSC_DEFINE_HOST_FUNCTION(Process_functionWriteToStandardSink, (JSC::JSGlobalObject * globalObject, CallFrame* callFrame))
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    JSValue kept = defaultGlobalObject(globalObject)->processObject()->getDirect(vm, WebCore::builtinNames(vm).lightStandardStreamsPrivateName());
    JSValue sink = asObject(kept)->getDirectIndex(globalObject, callFrame->argument(0).asInt32());
    RETURN_IF_EXCEPTION(scope, {});
    JSC::MarkedArgumentBuffer args;
    args.append(callFrame->argument(1));
    RELEASE_AND_RETURN(scope, JSValue::encode(callMethod(globalObject, sink, "write"_s, args)));
}

// write(data) of a stream for which no sink could be opened. It takes what write() of a sink takes and answers as that does: a number, or a promise that is rejected.
static JSC::EncodedJSValue writeWithoutDescriptorOfItsOwn(JSC::JSGlobalObject* globalObject, CallFrame* callFrame, int fd)
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    JSValue data = callFrame->argument(0);
    size_t length = 0;
    int error = 0;
    auto write = [&](std::span<const uint8_t> bytes) {
        length = bytes.size();
        error = writeToStandardDescriptor(fd, byteCast<char>(bytes));
    };
    if (auto* view = dynamicDowncast<JSC::JSArrayBufferView>(data)) {
        if (!view->isDetached())
            write(view->span());
    } else if (auto* buffer = dynamicDowncast<JSC::JSArrayBuffer>(data))
        write(buffer->impl()->span());
    else if (data.isString()) {
        auto text = data.toWTFString(globalObject);
        RETURN_IF_EXCEPTION(scope, {});
        auto bytes = makeUTF8CString(text);
        write(byteCast<uint8_t>(bytes.span()));
    } else
        return Bun::throwError(globalObject, scope, data.isUndefinedOrNull() ? ErrorCode::ERR_STREAM_NULL_VALUES : ErrorCode::ERR_INVALID_ARG_TYPE, "write() expects a string, ArrayBufferView, or ArrayBuffer"_s);
    if (error)
        return JSValue::encode(JSC::JSPromise::rejectedPromise(globalObject, createSystemError(globalObject, "write"_s, error)));
    return JSValue::encode(jsNumber(length));
}

JSC_DEFINE_HOST_FUNCTION(Process_functionWriteToStandardOutputWithoutSink, (JSC::JSGlobalObject * globalObject, CallFrame* callFrame))
{
    return writeWithoutDescriptorOfItsOwn(globalObject, callFrame, 1);
}

JSC_DEFINE_HOST_FUNCTION(Process_functionWriteToStandardErrorWithoutSink, (JSC::JSGlobalObject * globalObject, CallFrame* callFrame))
{
    return writeWithoutDescriptorOfItsOwn(globalObject, callFrame, 2);
}

// Bun.file(fd).writer(), whatever the program has stored in Bun.file.
// The writer takes a descriptor of its own, and a process that has opened as many files as it may gets none. The constructor of fs.WriteStream catches that and writes to the descriptor
// that it was given. So here: what is answered then has write() alone, which is all that these streams ask of a sink. A read of process.stderr does not throw for want of a descriptor.
static JSValue openStandardSink(JSC::JSGlobalObject* globalObject, int fd)
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    JSFunction* file = JSFunction::create(vm, globalObject, 1, "file"_s, Bun::Bindgen::Generated::Blob::jsFile, JSC::ImplementationVisibility::Private);
    JSC::MarkedArgumentBuffer descriptor;
    descriptor.append(JSC::jsNumber(fd));
    JSValue blob = JSC::profiledCall(globalObject, ProfilingReason::API, file, JSC::getCallData(file), jsUndefined(), descriptor);
    RETURN_IF_EXCEPTION(scope, {});
    {
        auto catchScope = DECLARE_TOP_EXCEPTION_SCOPE(vm);
        JSC::MarkedArgumentBuffer none;
        JSValue sink = callMethod(globalObject, blob, "writer"_s, none);
        if (!catchScope.exception()) [[likely]]
            return sink;
        if (!catchScope.tryClearException())
            return {};
    }
    JSObject* withoutDescriptor = JSC::constructEmptyObject(vm, globalObject->nullPrototypeObjectStructure());
    withoutDescriptor->putDirect(vm, Identifier::fromString(vm, "write"_s), JSFunction::create(vm, globalObject, 1, "write"_s, fd == 1 ? Process_functionWriteToStandardOutputWithoutSink : Process_functionWriteToStandardErrorWithoutSink, JSC::ImplementationVisibility::Private));
    return withoutDescriptor;
}

static bool writesSynchronously(BunProcessStdinFdType fdType)
{
#if OS(WINDOWS)
    return fdType == BunProcessStdinFdType::file || fdType == BunProcessStdinFdType::pipe;
#else
    UNUSED_PARAM(fdType);
    return true;
#endif
}

// A list: what getLightStdioWriteStreams() answered and then, under its descriptor, the sink of each stream that was read.
static JSObject* lightStandardStreamsOf(JSC::JSGlobalObject* globalObject, JSC::JSObject* processObject)
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    const Identifier& name = WebCore::builtinNames(vm).lightStandardStreamsPrivateName();
    if (JSValue made = processObject->getDirect(vm, name))
        return asObject(made);
    JSC::JSFunction* makeStreams = JSC::JSFunction::create(vm, globalObject, stdioGetLightStdioWriteStreamsCodeGenerator(vm), globalObject);
    JSC::MarkedArgumentBuffer args;
    for (int fd : { 1, 2 }) {
        args.append(jsBoolean(bun_stdio_tty[fd]));
        args.append(jsBoolean(Bun__Process__getStdinFdType(Bun::vm(vm), fd) == BunProcessStdinFdType::file));
    }
    args.append(JSFunction::create(vm, globalObject, 0, ""_s, Process_functionNeedsWholeOutputStream, JSC::ImplementationVisibility::Private));
    args.append(JSFunction::create(vm, globalObject, 2, ""_s, Process_functionWriteToStandardSink, JSC::ImplementationVisibility::Private));
    args.append(JSFunction::create(vm, globalObject, 2, ""_s, Bun::Process_functionInternalGetWindowSize, JSC::ImplementationVisibility::Private));
    JSValue made = JSC::profiledCall(globalObject, ProfilingReason::API, makeStreams, JSC::getCallData(makeStreams), globalObject->globalThis(), args);
    RETURN_IF_EXCEPTION(scope, nullptr);
    JSC::JSArray* kept = JSC::constructEmptyArray(globalObject, nullptr, 3);
    RETURN_IF_EXCEPTION(scope, nullptr);
    kept->putDirectIndex(globalObject, 0, made);
    RETURN_IF_EXCEPTION(scope, nullptr);
    processObject->putDirect(vm, name, kept);
    return kept;
}

// Which object of a bare stream: one of the prototypes, or the stream itself.
enum class BareStreamLevel : uint8_t {
    EventEmitter,
    Stream,
    Writable,
    WriteStream,
    Readable,
    ReadStream,
    TerminalReadStream,
    Output,
    Input,
};

// A method of plain Bun's stream. Leaving code out of the executable takes implementations away and keeps names:
// the method is there with its name and length, and a call of it throws the error that names the function left out.
struct BareStreamMethod {
    enum class Kind : uint8_t {
        Method,
        SameAsPrevious,
        Constructor,
    };
    ASCIILiteral key;
    ASCIILiteral name;
    uint8_t length;
    bool isEnumerable { true };
    Kind kind { Kind::Method };
};

static constexpr BareStreamMethod methodsOfEventEmitter[] = {
    { "setMaxListeners"_s, "setMaxListeners"_s, 1 },
    { "constructor"_s, "EventEmitter"_s, 1, true, BareStreamMethod::Kind::Constructor },
    { "getMaxListeners"_s, "getMaxListeners"_s, 0 },
    { "emit"_s, "emit"_s, 1 },
    { "addListener"_s, "addListener"_s, 2 },
    { "on"_s, "addListener"_s, 2, true, BareStreamMethod::Kind::SameAsPrevious },
    { "prependListener"_s, "prependListener"_s, 2 },
    { "once"_s, "once"_s, 2 },
    { "prependOnceListener"_s, "prependOnceListener"_s, 2 },
    { "removeListener"_s, "removeListener"_s, 2 },
    { "off"_s, "removeListener"_s, 2, true, BareStreamMethod::Kind::SameAsPrevious },
    { "removeAllListeners"_s, "removeAllListeners"_s, 1 },
    { "listeners"_s, "listeners"_s, 1 },
    { "rawListeners"_s, "rawListeners"_s, 1 },
    { "listenerCount"_s, "listenerCount"_s, 2 },
    { "eventNames"_s, "eventNames"_s, 0 },
};
static constexpr BareStreamMethod methodsOfStream[] = {
    { "constructor"_s, "Stream"_s, 1, false, BareStreamMethod::Kind::Constructor },
    { "pipe"_s, ""_s, 2 },
    { "eventNames"_s, "eventNames"_s, 0 },
};
static constexpr BareStreamMethod methodsOfWritable[] = {
    { "constructor"_s, "Writable"_s, 1, false, BareStreamMethod::Kind::Constructor },
    { "pipe"_s, ""_s, 0 },
    { "write"_s, ""_s, 3 },
    { "cork"_s, ""_s, 0 },
    { "uncork"_s, ""_s, 0 },
    { "setDefaultEncoding"_s, "setDefaultEncoding"_s, 1 },
    { "_write"_s, ""_s, 3 },
    { "end"_s, ""_s, 3 },
    { "destroy"_s, ""_s, 2 },
    { "_undestroy"_s, "undestroy"_s, 0 },
    { "_destroy"_s, ""_s, 2 },
};
static constexpr BareStreamMethod methodsOfWriteStream[] = {
    { "constructor"_s, "WriteStream"_s, 2, false, BareStreamMethod::Kind::Constructor },
    { "open"_s, "open"_s, 0 },
    { "_construct"_s, "streamConstruct"_s, 1 },
    { "_write"_s, "_write"_s, 3 },
    { "_writev"_s, ""_s, 2 },
    { "_destroy"_s, ""_s, 2 },
    { "close"_s, ""_s, 1 },
    { "destroySoon"_s, ""_s, 3 },
};
// Plain Bun lays these on the same prototype once a stream for output is a terminal.
static constexpr BareStreamMethod methodsOfTerminalWriteStream[] = {
    { "_refreshSize"_s, ""_s, 0 },
    { "clearLine"_s, ""_s, 2 },
    { "clearScreenDown"_s, ""_s, 1 },
    { "cursorTo"_s, ""_s, 3 },
    { "getColorDepth"_s, ""_s, 0 },
    { "getWindowSize"_s, ""_s, 0 },
    { "hasColors"_s, ""_s, 2 },
    { "moveCursor"_s, ""_s, 3 },
};
static constexpr BareStreamMethod methodsOfReadable[] = {
    { "constructor"_s, "Readable"_s, 1, false, BareStreamMethod::Kind::Constructor },
    { "destroy"_s, "destroy"_s, 2 },
    { "_undestroy"_s, "undestroy"_s, 0 },
    { "_destroy"_s, ""_s, 2 },
    { "push"_s, ""_s, 2 },
    { "unshift"_s, ""_s, 2 },
    { "isPaused"_s, ""_s, 0 },
    { "setEncoding"_s, ""_s, 1 },
    { "read"_s, ""_s, 1 },
    { "_read"_s, ""_s, 1 },
    { "pipe"_s, ""_s, 2 },
    { "unpipe"_s, ""_s, 1 },
    { "on"_s, ""_s, 2 },
    { "addListener"_s, ""_s, 2, true, BareStreamMethod::Kind::SameAsPrevious },
    { "removeListener"_s, ""_s, 2 },
    { "off"_s, ""_s, 2, true, BareStreamMethod::Kind::SameAsPrevious },
    { "removeAllListeners"_s, ""_s, 1 },
    { "resume"_s, ""_s, 0 },
    { "pause"_s, ""_s, 0 },
    { "wrap"_s, ""_s, 1 },
    { "iterator"_s, ""_s, 1 },
    { "compose"_s, "compose"_s, 2 },
    { "drop"_s, "drop"_s, 1, false },
    { "filter"_s, "filter"_s, 2, false },
    { "flatMap"_s, "flatMap"_s, 2, false },
    { "map"_s, "map"_s, 2, false },
    { "take"_s, "take"_s, 1, false },
    { "every"_s, "every"_s, 1, false },
    { "forEach"_s, "forEach"_s, 2, false },
    { "reduce"_s, "reduce"_s, 3, false },
    { "toArray"_s, "toArray"_s, 1, false },
    { "some"_s, "some"_s, 1, false },
    { "find"_s, "find"_s, 2, false },
};
static constexpr BareStreamMethod methodsOfReadStream[] = {
    { "constructor"_s, "ReadStream"_s, 2, false, BareStreamMethod::Kind::Constructor },
    { "open"_s, "open"_s, 0 },
    { "_construct"_s, "streamConstruct"_s, 1 },
    { "_read"_s, ""_s, 1 },
    { "_destroy"_s, ""_s, 2 },
    { "close"_s, ""_s, 1 },
};
static constexpr BareStreamMethod methodsOfTerminalReadStream[] = {
    { "ref"_s, ""_s, 0 },
    { "unref"_s, ""_s, 0 },
    { "setRawMode"_s, ""_s, 1 },
};
static constexpr BareStreamMethod methodsOfOutputBeforeWrite[] = {
    { "_write"_s, "underscoreWriteFast"_s, 3 },
};
static constexpr BareStreamMethod methodsOfOutputAfterWrite[] = {
    { "_final"_s, "finalFast"_s, 1 },
    { "destroySoon"_s, ""_s, 2 },
    { "_destroy"_s, ""_s, 2 },
};
static constexpr BareStreamMethod methodsOfInputBeforeRef[] = {
    { "on"_s, ""_s, 2 },
    { "addListener"_s, ""_s, 2, true, BareStreamMethod::Kind::SameAsPrevious },
    { "_destroy"_s, ""_s, 2 },
};
// A file that is no terminal has none of them.
static constexpr BareStreamMethod methodsOfInputThatWaits[] = {
    { "ref"_s, ""_s, 0 },
    { "unref"_s, ""_s, 0 },
};
static constexpr BareStreamMethod methodsOfInputAfterRef[] = {
    { "pause"_s, ""_s, 0 },
    { "resume"_s, ""_s, 0 },
    { "read"_s, ""_s, 1 },
    { "_read"_s, "triggerRead"_s, 1 },
};

// What else plain Bun's stream has under a string: accessors and state. The name is there. Its value takes the whole stream.
static constexpr ASCIILiteral stateOfEventEmitter[] = { "_eventsCount"_s };
static constexpr ASCIILiteral stateOfWritable[] = { "_writev"_s, "closed"_s, "destroyed"_s, "writable"_s, "writableFinished"_s, "writableObjectMode"_s, "writableBuffer"_s, "writableEnded"_s, "writableNeedDrain"_s, "writableHighWaterMark"_s, "writableCorked"_s, "writableLength"_s, "errored"_s, "writableAborted"_s };
static constexpr ASCIILiteral stateOfFileStream[] = { "autoClose"_s, "pending"_s };
static constexpr ASCIILiteral stateOfReadable[] = { "readable"_s, "readableDidRead"_s, "readableAborted"_s, "readableHighWaterMark"_s, "readableBuffer"_s, "readableFlowing"_s, "readableLength"_s, "readableObjectMode"_s, "readableEncoding"_s, "errored"_s, "closed"_s, "destroyed"_s, "readableEnded"_s };
static constexpr ASCIILiteral stateOfOutput[] = { "_writev"_s, "flush"_s, "start"_s, "pos"_s, "bytesWritten"_s, "_construct"_s, "_events"_s, "_writableState"_s, "_maxListeners"_s, "readable"_s, "_type"_s, "_isStdio"_s };
static constexpr ASCIILiteral stateOfInput[] = { "start"_s, "end"_s, "pos"_s, "bytesRead"_s, "_events"_s, "_readableState"_s, "_maxListeners"_s, "_eventsCount"_s };
static constexpr ASCIILiteral stateOfTerminalInput[] = { "path"_s, "flags"_s, "mode"_s, "isRaw"_s };

static bool isStateOfBareStream(BareStreamLevel level, const Identifier& name)
{
    auto lists = [&](std::span<const ASCIILiteral> names) {
        return std::ranges::any_of(names, [&](ASCIILiteral listed) { return name.string() == listed; });
    };
    switch (level) {
    case BareStreamLevel::EventEmitter:
        return lists(stateOfEventEmitter);
    case BareStreamLevel::Stream:
    case BareStreamLevel::TerminalReadStream:
        return false;
    case BareStreamLevel::Writable:
        return lists(stateOfWritable);
    case BareStreamLevel::WriteStream:
    case BareStreamLevel::ReadStream:
        return lists(stateOfFileStream);
    case BareStreamLevel::Readable:
        return lists(stateOfReadable);
    case BareStreamLevel::Output:
        return lists(stateOfOutput);
    case BareStreamLevel::Input:
        return lists(stateOfInput) || (bun_stdio_tty[0] && lists(stateOfTerminalInput));
    }
    RELEASE_ASSERT_NOT_REACHED();
}

// The target of each object of a bare stream holds its descriptor and its level under a private name.
static int descriptorOfBareStream(JSC::VM& vm, JSObject* target)
{
    return target->getDirect(vm, WebCore::builtinNames(vm).lightStandardStreamsPrivateName()).asInt32() & 0xff;
}

static BareStreamLevel levelOfBareStream(JSC::VM& vm, JSObject* target)
{
    return static_cast<BareStreamLevel>(target->getDirect(vm, WebCore::builtinNames(vm).lightStandardStreamsPrivateName()).asInt32() >> 8);
}

static bool findsStateInBareStream(JSC::VM& vm, JSObject* target, const Identifier& name)
{
    const Identifier& privateName = WebCore::builtinNames(vm).lightStandardStreamsPrivateName();
    for (JSObject* object = target; object;) {
        if (auto* proxy = dynamicDowncast<JSC::ProxyObject>(object)) {
            object = proxy->target();
            continue;
        }
        if (!object->getDirect(vm, privateName))
            return false;
        if (isStateOfBareStream(levelOfBareStream(vm, object), name))
            return true;
        JSValue prototype = object->getPrototypeDirect();
        object = prototype.isObject() ? asObject(prototype) : nullptr;
    }
    return false;
}

// A method of a prototype that the streams for input and output share
JSC_DEFINE_HOST_FUNCTION(Process_functionMethodOfAnyBareStream, (JSC::JSGlobalObject * globalObject, CallFrame* callFrame))
{
    auto& vm = JSC::getVM(globalObject);
    auto* proxy = dynamicDowncast<JSC::ProxyObject>(callFrame->thisValue());
    JSValue kept = proxy && !proxy->isRevoked() ? proxy->target()->getDirect(vm, WebCore::builtinNames(vm).lightStandardStreamsPrivateName()) : JSValue();
    bool isInput = kept && !(kept.asInt32() & 0xff);
    return isInput ? Process_functionNeedsWholeInputStream(globalObject, callFrame) : Process_functionNeedsWholeOutputStream(globalObject, callFrame);
}

static void putMethodsOfBareStream(JSC::JSGlobalObject* globalObject, JSObject* target, std::span<const BareStreamMethod> methods, JSC::NativeFunction refuse, JSFunction* constructor = nullptr)
{
    auto& vm = JSC::getVM(globalObject);
    JSFunction* previous = nullptr;
    for (const BareStreamMethod& method : methods) {
        JSFunction* function = previous;
        if (method.kind == BareStreamMethod::Kind::Constructor)
            function = constructor;
        else if (method.kind == BareStreamMethod::Kind::Method)
            function = JSFunction::create(vm, globalObject, method.length, method.name, refuse, JSC::ImplementationVisibility::Public);
        target->putDirect(vm, Identifier::fromString(vm, method.key), function, method.isEnumerable ? 0 : static_cast<unsigned>(JSC::PropertyAttribute::DontEnum));
        previous = function;
    }
}

// Looks into the bare prototypes themselves. Streams share them, so their traps would refuse in the name of another stream.
static bool findInBareStream(JSC::JSGlobalObject* globalObject, JSObject* target, const Identifier& name, PropertySlot& slot)
{
    auto scope = DECLARE_THROW_SCOPE(JSC::getVM(globalObject));
    for (JSObject* object = target; object;) {
        if (auto* proxy = dynamicDowncast<JSC::ProxyObject>(object)) {
            object = proxy->target();
            continue;
        }
        bool isOwn = object->methodTable()->getOwnPropertySlot(object, globalObject, name, slot);
        RETURN_IF_EXCEPTION(scope, false);
        if (isOwn)
            return true;
        JSValue prototype = object->getPrototypeDirect();
        object = prototype.isObject() ? asObject(prototype) : nullptr;
    }
    return false;
}

// The `get` trap of a bare stream. Its target holds the members that never change, and the descriptor under a private name.
JSC_DEFINE_HOST_FUNCTION(Process_functionGetOfBareStream, (JSC::JSGlobalObject * globalObject, CallFrame* callFrame))
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    JSObject* target = asObject(callFrame->argument(0));
    int fd = descriptorOfBareStream(vm, target);
    Identifier name = callFrame->argument(1).toPropertyKey(globalObject);
    RETURN_IF_EXCEPTION(scope, {});
    PropertySlot slot(target, PropertySlot::InternalMethodType::Get);
    bool isFound = findInBareStream(globalObject, target, name, slot);
    RETURN_IF_EXCEPTION(scope, {});
    if (isFound)
        RELEASE_AND_RETURN(scope, JSValue::encode(slot.getValue(globalObject, name)));
    if (name.isSymbol() || name == Identifier::fromString(vm, "isTTY"_s))
        return JSValue::encode(jsUndefined());
    bool isColumns = name == Identifier::fromString(vm, "columns"_s);
    if (fd && (isColumns || name == Identifier::fromString(vm, "rows"_s))) {
        if (!bun_stdio_tty[fd])
            return JSValue::encode(jsUndefined());
        JSC::JSArray* size = JSC::constructEmptyArray(globalObject, nullptr, 2);
        RETURN_IF_EXCEPTION(scope, {});
        JSC::MarkedArgumentBuffer args;
        args.append(jsNumber(fd));
        args.append(size);
        JSFunction* getWindowSize = JSFunction::create(vm, globalObject, 2, ""_s, Bun::Process_functionInternalGetWindowSize, JSC::ImplementationVisibility::Private);
        JSValue isKnown = JSC::profiledCall(globalObject, ProfilingReason::API, getWindowSize, JSC::getCallData(getWindowSize), jsUndefined(), args);
        RETURN_IF_EXCEPTION(scope, {});
        if (!isKnown.isTrue())
            return JSValue::encode(jsUndefined());
        RELEASE_AND_RETURN(scope, JSValue::encode(size->getIndex(globalObject, isColumns ? 0 : 1)));
    }
    if (!findsStateInBareStream(vm, target, name))
        return JSValue::encode(jsUndefined());
    RELEASE_AND_RETURN(scope, fd ? Process_functionNeedsWholeOutputStream(globalObject, callFrame) : Process_functionNeedsWholeInputStream(globalObject, callFrame));
}

// Plain Bun has these names on a stream that is a terminal, and on no other.
static bool isNameOfTerminal(JSC::VM& vm, const Identifier& name, int fd)
{
    return name == Identifier::fromString(vm, "isTTY"_s) || (fd && (name == Identifier::fromString(vm, "columns"_s) || name == Identifier::fromString(vm, "rows"_s)));
}

// The `has` trap of a bare stream
JSC_DEFINE_HOST_FUNCTION(Process_functionHasOfBareStream, (JSC::JSGlobalObject * globalObject, CallFrame* callFrame))
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    JSObject* target = asObject(callFrame->argument(0));
    int fd = descriptorOfBareStream(vm, target);
    Identifier name = callFrame->argument(1).toPropertyKey(globalObject);
    RETURN_IF_EXCEPTION(scope, {});
    PropertySlot slot(target, PropertySlot::InternalMethodType::HasProperty);
    bool isFound = findInBareStream(globalObject, target, name, slot);
    RETURN_IF_EXCEPTION(scope, {});
    if (isFound || name.isSymbol())
        return JSValue::encode(jsBoolean(isFound));
    if (isNameOfTerminal(vm, name, fd))
        return JSValue::encode(jsBoolean(bun_stdio_tty[fd]));
    return JSValue::encode(jsBoolean(findsStateInBareStream(vm, target, name)));
}

// The `getOwnPropertyDescriptor` trap of a bare stream
JSC_DEFINE_HOST_FUNCTION(Process_functionGetOwnPropertyDescriptorOfBareStream, (JSC::JSGlobalObject * globalObject, CallFrame* callFrame))
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    JSObject* target = asObject(callFrame->argument(0));
    int fd = descriptorOfBareStream(vm, target);
    Identifier name = callFrame->argument(1).toPropertyKey(globalObject);
    RETURN_IF_EXCEPTION(scope, {});
    JSC::PropertyDescriptor descriptor;
    bool isOwn = target->getOwnPropertyDescriptor(globalObject, name, descriptor);
    RETURN_IF_EXCEPTION(scope, {});
    if (isOwn)
        RELEASE_AND_RETURN(scope, JSValue::encode(JSC::constructObjectFromPropertyDescriptor(globalObject, descriptor)));
    PropertySlot slot(target, PropertySlot::InternalMethodType::HasProperty);
    bool isInherited = findInBareStream(globalObject, target, name, slot);
    RETURN_IF_EXCEPTION(scope, {});
    if (isInherited || name.isSymbol() || isNameOfTerminal(vm, name, fd) || !isStateOfBareStream(levelOfBareStream(vm, target), name))
        return JSValue::encode(jsUndefined());
    RELEASE_AND_RETURN(scope, fd ? Process_functionNeedsWholeOutputStream(globalObject, callFrame) : Process_functionNeedsWholeInputStream(globalObject, callFrame));
}

// The target of the bare stream, or of the prototype of one, that the receiver is or inherits from
static JSObject* findBareStreamBehind(JSC::VM& vm, JSValue receiver)
{
    for (JSValue value = receiver; value.isObject(); value = asObject(value)->getPrototypeDirect()) {
        auto* proxy = dynamicDowncast<JSC::ProxyObject>(value);
        if (!proxy)
            continue;
        bool isBareStream = !proxy->isRevoked() && proxy->target()->getDirect(vm, WebCore::builtinNames(vm).lightStandardStreamsPrivateName());
        return isBareStream ? proxy->target() : nullptr;
    }
    return nullptr;
}

// write() on a receiver that has no sink: anything but a stream for output. Plain Bun looks at the receiver's `_writableState` and calls its `_write`.
static EncodedJSValue writeWithoutSink(JSC::JSGlobalObject* globalObject, CallFrame* callFrame, JSObject* bareStream)
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    BareStreamLevel level = bareStream ? levelOfBareStream(vm, bareStream) : BareStreamLevel::EventEmitter;
    if (level == BareStreamLevel::WriteStream)
        return throwVMTypeError(globalObject, scope, "undefined is not an object (evaluating 'size')"_s);
    if (level == BareStreamLevel::Writable)
        return Bun::throwError(globalObject, scope, ErrorCode::ERR_METHOD_NOT_IMPLEMENTED, "The _write() method is not implemented"_s);
    JSValue thisValue = callFrame->thisValue();
    JSValue state = thisValue.get(globalObject, Identifier::fromString(vm, "_writableState"_s));
    RETURN_IF_EXCEPTION(scope, {});
    if (state.isNull())
        return throwVMTypeError(globalObject, scope, "null is not an object (evaluating 'kWriteMonkeyPatchDefense')"_s);
    bool isOver = false;
    for (ASCIILiteral name : { "ending"_s, "destroyed"_s }) {
        if (state.isUndefined() || isOver)
            break;
        JSValue flag = state.get(globalObject, Identifier::fromString(vm, name));
        RETURN_IF_EXCEPTION(scope, {});
        isOver = flag.toBoolean(globalObject);
    }
    JSValue write = isOver ? JSValue() : thisValue.get(globalObject, Identifier::fromString(vm, "_write"_s));
    RETURN_IF_EXCEPTION(scope, {});
    if (write && !write.isCallable()) {
        String description = JSC::errorDescriptionForValue(globalObject, write);
        RETURN_IF_EXCEPTION(scope, {});
        return throwVMTypeError(globalObject, scope, makeString("this._write is not a function. (In 'this._write(data, encoding, cb)', 'this._write' is "_s, write.isObject() ? "an instance of "_s : ""_s, description, ')'));
    }
    // From here plain Bun needs Writable.prototype.write.
    RELEASE_AND_RETURN(scope, Process_functionNeedsWholeOutputStream(globalObject, callFrame));
}

// write(data, encoding, callback) of a bare stream
JSC_DEFINE_HOST_FUNCTION(Process_functionWriteOfBareStream, (JSC::JSGlobalObject * globalObject, CallFrame* callFrame))
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    JSValue thisValue = callFrame->thisValue();
    if (thisValue.isUndefinedOrNull())
        return throwVMTypeError(globalObject, scope, makeString(thisValue.isNull() ? "null"_s : "undefined"_s, " is not an object (evaluating 'kWriteMonkeyPatchDefense')"_s));
    // Index 0 of the kept list holds this function and stdin has descriptor 0: only a stream for output has a sink there.
    JSObject* bareStream = findBareStreamBehind(vm, thisValue);
    if (!bareStream || levelOfBareStream(vm, bareStream) != BareStreamLevel::Output)
        RELEASE_AND_RETURN(scope, writeWithoutSink(globalObject, callFrame, bareStream));
    int fd = descriptorOfBareStream(vm, bareStream);
    JSObject* kept = asObject(defaultGlobalObject(globalObject)->processObject()->getDirect(vm, WebCore::builtinNames(vm).lightStandardStreamsPrivateName()));
    JSValue sink = kept->getDirectIndex(globalObject, fd);
    RETURN_IF_EXCEPTION(scope, {});
    // The first write opens the sink. A read of the stream opens nothing, so it cannot throw where the executable was trimmed of what opens a sink.
    if (!sink) {
        sink = openStandardSink(globalObject, fd);
        RETURN_IF_EXCEPTION(scope, {});
        if (writesSynchronously(Bun__Process__getStdinFdType(Bun::vm(vm), fd)))
            Bun__ForceFileSinkToBeSynchronousForProcessObjectStdio(globalObject, JSValue::encode(sink));
        kept->putDirectIndex(globalObject, fd, sink);
        RETURN_IF_EXCEPTION(scope, {});
    }
    JSC::MarkedArgumentBuffer data;
    data.append(callFrame->argument(0));
    JSValue written = callMethod(globalObject, sink, "write"_s, data);
    RETURN_IF_EXCEPTION(scope, {});
    JSValue callback = callFrame->argument(1).isCallable() ? callFrame->argument(1) : callFrame->argument(2);
    JSC::MarkedArgumentBuffer null;
    null.append(jsNull());
    if (!written.inherits<JSC::JSPromise>()) {
        if (callback.isCallable()) {
            JSC::profiledCall(globalObject, ProfilingReason::API, callback, JSC::getCallData(callback), jsUndefined(), null);
            RETURN_IF_EXCEPTION(scope, {});
        }
        return JSValue::encode(jsBoolean(true));
    }
    if (callback.isCallable()) {
        JSC::MarkedArgumentBuffer reactions;
        reactions.append(JSC::JSBoundFunction::create(vm, globalObject, asObject(callback), jsUndefined(), null, 0, nullptr, JSC::SourceTaintedOrigin::Untainted));
        RETURN_IF_EXCEPTION(scope, {});
        reactions.append(callback);
        callMethod(globalObject, written, "then"_s, reactions);
        RETURN_IF_EXCEPTION(scope, {});
    }
    return JSValue::encode(jsBoolean(false));
}

// What code evaluated at run time gets for a standard stream in a program that names none: no function that makes streams is in the executable.
// The object answers `fd`, `isTTY`, `columns`, `rows` and `write`, and has every method of plain Bun's stream. A call of another method, a read of the stream's state
// and every change throw the error that names the function left out. A name that plain Bun's stream lacks is absent.
// Listing its keys, reading what they hold and asking for its prototype do not throw, so code that walks over every object it can reach goes on.
static JSObject* wrapBareStreamObject(JSC::JSGlobalObject* globalObject, int fd, BareStreamLevel level, JSObject* target)
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    target->putDirect(vm, WebCore::builtinNames(vm).lightStandardStreamsPrivateName(), jsNumber(fd | static_cast<int>(level) << 8));
    JSObject* handler = JSC::constructEmptyObject(globalObject);
    handler->putDirect(vm, Identifier::fromString(vm, "get"_s), JSFunction::create(vm, globalObject, 3, ""_s, Process_functionGetOfBareStream, JSC::ImplementationVisibility::Private));
    handler->putDirect(vm, Identifier::fromString(vm, "has"_s), JSFunction::create(vm, globalObject, 2, ""_s, Process_functionHasOfBareStream, JSC::ImplementationVisibility::Private));
    handler->putDirect(vm, Identifier::fromString(vm, "getOwnPropertyDescriptor"_s), JSFunction::create(vm, globalObject, 2, ""_s, Process_functionGetOwnPropertyDescriptorOfBareStream, JSC::ImplementationVisibility::Private));
    JSFunction* needsWholeStream = JSFunction::create(vm, globalObject, 0, ""_s, fd ? Process_functionNeedsWholeOutputStream : Process_functionNeedsWholeInputStream, JSC::ImplementationVisibility::Private);
    for (ASCIILiteral trap : { "set"_s, "deleteProperty"_s, "defineProperty"_s, "setPrototypeOf"_s, "preventExtensions"_s })
        handler->putDirect(vm, Identifier::fromString(vm, trap), needsWholeStream);
    RELEASE_AND_RETURN(scope, JSC::ProxyObject::create(globalObject, target, handler));
}

// A prototype of a bare stream says which class it is of and has the methods of that class, as in plain Bun.
static JSObject* constructBareStreamPrototype(JSC::JSGlobalObject* globalObject, int fd, BareStreamLevel level, std::span<const BareStreamMethod> methods, JSObject* parent)
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    JSObject* target = JSC::constructEmptyObject(vm, globalObject->nullPrototypeObjectStructure());
    target->setPrototypeDirect(vm, parent);
    JSC::NativeFunction refuse = fd ? Process_functionNeedsWholeOutputStream : Process_functionNeedsWholeInputStream;
    if (level == BareStreamLevel::EventEmitter || level == BareStreamLevel::Stream)
        refuse = Process_functionMethodOfAnyBareStream;
    JSFunction* constructor = nullptr;
    for (const BareStreamMethod& method : methods) {
        if (method.kind == BareStreamMethod::Kind::Constructor)
            constructor = JSFunction::create(vm, globalObject, method.length, method.name, refuse, JSC::ImplementationVisibility::Public, JSC::NoIntrinsic, refuse);
    }
    putMethodsOfBareStream(globalObject, target, methods, refuse, constructor);
    JSObject* prototype = wrapBareStreamObject(globalObject, fd, level, target);
    RETURN_IF_EXCEPTION(scope, nullptr);
    if (constructor)
        constructor->putDirect(vm, vm.propertyNames->prototype, prototype, JSC::PropertyAttribute::DontEnum | JSC::PropertyAttribute::DontDelete | JSC::PropertyAttribute::ReadOnly);
    return prototype;
}

// The streams for output have one prototype, and every stream comes to the same two classes in the end.
static JSObject* prototypeOfBareStream(JSC::JSGlobalObject* globalObject, JSC::JSObject* processObject, int fd)
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    const Identifier& name = WebCore::builtinNames(vm).bareStandardStreamPrototypesPrivateName();
    JSValue kept = processObject->getDirect(vm, name);
    if (!kept) {
        kept = JSC::constructEmptyArray(globalObject, nullptr, 3);
        RETURN_IF_EXCEPTION(scope, nullptr);
        processObject->putDirect(vm, name, kept);
    }
    auto find = [&](BareStreamLevel level, std::span<const BareStreamMethod> methods, JSObject* parent) -> JSObject* {
        unsigned index = static_cast<unsigned>(level);
        JSValue made = asObject(kept)->getDirectIndex(globalObject, index);
        RETURN_IF_EXCEPTION(scope, nullptr);
        if (made && made.isObject())
            return asObject(made);
        JSObject* prototype = constructBareStreamPrototype(globalObject, fd, level, methods, parent);
        RETURN_IF_EXCEPTION(scope, nullptr);
        asObject(kept)->putDirectIndex(globalObject, index, prototype);
        RETURN_IF_EXCEPTION(scope, nullptr);
        return prototype;
    };
    JSObject* emitter = find(BareStreamLevel::EventEmitter, methodsOfEventEmitter, globalObject->objectPrototype());
    RETURN_IF_EXCEPTION(scope, nullptr);
    JSObject* stream = find(BareStreamLevel::Stream, methodsOfStream, emitter);
    RETURN_IF_EXCEPTION(scope, nullptr);
    if (!fd) {
        JSObject* readable = find(BareStreamLevel::Readable, methodsOfReadable, stream);
        RETURN_IF_EXCEPTION(scope, nullptr);
        JSObject* prototype = find(BareStreamLevel::ReadStream, methodsOfReadStream, readable);
        RETURN_IF_EXCEPTION(scope, nullptr);
        if (bun_stdio_tty[fd])
            RELEASE_AND_RETURN(scope, find(BareStreamLevel::TerminalReadStream, methodsOfTerminalReadStream, prototype));
        return prototype;
    }
    JSObject* writable = find(BareStreamLevel::Writable, methodsOfWritable, stream);
    RETURN_IF_EXCEPTION(scope, nullptr);
    JSObject* prototype = find(BareStreamLevel::WriteStream, methodsOfWriteStream, writable);
    RETURN_IF_EXCEPTION(scope, nullptr);
    JSObject* target = uncheckedDowncast<JSC::ProxyObject>(prototype)->target();
    if (bun_stdio_tty[fd] && !target->getDirect(vm, Identifier::fromString(vm, methodsOfTerminalWriteStream[0].key)))
        putMethodsOfBareStream(globalObject, target, methodsOfTerminalWriteStream, Process_functionNeedsWholeOutputStream);
    return prototype;
}

static JSValue constructBareStream(JSC::JSGlobalObject* globalObject, JSC::JSObject* processObject, int fd, JSValue write)
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    JSObject* prototype = prototypeOfBareStream(globalObject, processObject, fd);
    RETURN_IF_EXCEPTION(scope, {});
    JSObject* target = JSC::constructEmptyObject(vm, globalObject->nullPrototypeObjectStructure());
    target->setPrototypeDirect(vm, prototype);
    target->putDirect(vm, Identifier::fromString(vm, "fd"_s), jsNumber(fd));
    if (bun_stdio_tty[fd])
        target->putDirect(vm, Identifier::fromString(vm, "isTTY"_s), jsBoolean(true));
    if (write) {
        putMethodsOfBareStream(globalObject, target, methodsOfOutputBeforeWrite, Process_functionNeedsWholeOutputStream);
        target->putDirect(vm, Identifier::fromString(vm, "write"_s), write);
        putMethodsOfBareStream(globalObject, target, methodsOfOutputAfterWrite, Process_functionNeedsWholeOutputStream);
        RELEASE_AND_RETURN(scope, wrapBareStreamObject(globalObject, fd, BareStreamLevel::Output, target));
    }
    putMethodsOfBareStream(globalObject, target, methodsOfInputBeforeRef, Process_functionNeedsWholeInputStream);
    if (bun_stdio_tty[fd] || Bun__Process__getStdinFdType(Bun::vm(vm), fd) != BunProcessStdinFdType::file)
        putMethodsOfBareStream(globalObject, target, methodsOfInputThatWaits, Process_functionNeedsWholeInputStream);
    putMethodsOfBareStream(globalObject, target, methodsOfInputAfterRef, Process_functionNeedsWholeInputStream);
    RELEASE_AND_RETURN(scope, wrapBareStreamObject(globalObject, fd, BareStreamLevel::Input, target));
}

static JSValue constructBareStdioWriteStream(JSC::JSGlobalObject* globalObject, JSC::JSObject* processObject, int fd)
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    const Identifier& name = WebCore::builtinNames(vm).lightStandardStreamsPrivateName();
    JSValue kept = processObject->getDirect(vm, name);
    if (!kept) {
        kept = JSC::constructEmptyArray(globalObject, nullptr, 3);
        RETURN_IF_EXCEPTION(scope, {});
        // Both streams have one function for `write`.
        asObject(kept)->putDirectIndex(globalObject, 0, JSFunction::create(vm, globalObject, 3, "writeFast"_s, Process_functionWriteOfBareStream, JSC::ImplementationVisibility::Public));
        RETURN_IF_EXCEPTION(scope, {});
        processObject->putDirect(vm, name, kept);
    }
    JSValue write = asObject(kept)->getDirectIndex(globalObject, 0);
    RETURN_IF_EXCEPTION(scope, {});
    RELEASE_AND_RETURN(scope, constructBareStream(globalObject, processObject, fd, write));
}

static JSValue constructLightStdioWriteStream(JSC::JSGlobalObject* globalObject, JSC::JSObject* processObject, int fd)
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    if (JSC::AOT::isUnreachableLibraryFunction(JSC::JSFunction::create(vm, globalObject, stdioGetLightStdioWriteStreamsCodeGenerator(vm), globalObject)))
        RELEASE_AND_RETURN(scope, constructBareStdioWriteStream(globalObject, processObject, fd));
    JSObject* kept = lightStandardStreamsOf(globalObject, processObject);
    RETURN_IF_EXCEPTION(scope, {});
    JSObject* streams = asObject(kept->getDirectIndex(globalObject, 0));
    JSValue sink = openStandardSink(globalObject, fd);
    RETURN_IF_EXCEPTION(scope, {});
    if (writesSynchronously(Bun__Process__getStdinFdType(Bun::vm(vm), fd)))
        Bun__ForceFileSinkToBeSynchronousForProcessObjectStdio(globalObject, JSValue::encode(sink));
    kept->putDirectIndex(globalObject, fd, sink);
    RETURN_IF_EXCEPTION(scope, {});
    if (bun_stdio_tty[fd]) {
        JSValue listen = streams->get(globalObject, Identifier::fromString(vm, "listenForSizeOfTerminal"_s));
        RETURN_IF_EXCEPTION(scope, {});
        JSC::MarkedArgumentBuffer args;
        args.append(jsNumber(fd));
        JSC::profiledCall(globalObject, ProfilingReason::API, listen, JSC::getCallData(listen), streams, args);
        RETURN_IF_EXCEPTION(scope, {});
    }
    RELEASE_AND_RETURN(scope, streams->get(globalObject, Identifier::fromString(vm, fd == 1 ? "stdout"_s : "stderr"_s)));
}

static JSValue constructStdioWriteStream(JSC::JSGlobalObject* globalObject, JSC::JSObject* processObject, int fd)
{
    auto& vm = JSC::getVM(globalObject);
    if (auto* ports = Bindgen::Generated::JSGlobalScope::stdioPorts(globalObject).getObject())
        return constructNodeWorkerStdioStream(globalObject, processObject, ports, fd);
    auto scope = DECLARE_TOP_EXCEPTION_SCOPE(vm);

    JSC::JSFunction* getStdioWriteStream = JSC::JSFunction::create(vm, globalObject, processObjectInternalsGetStdioWriteStreamCodeGenerator(vm), globalObject);
    if (vm.hasCompiledCode() && JSC::AOT::isUnreachableLibraryFunction(getStdioWriteStream)) {
        JSValue stream = constructLightStdioWriteStream(globalObject, processObject, fd);
        auto* exception = scope.exception();
        if (!exception)
            return stream;
        (void)scope.tryClearException();
        Zig::GlobalObject::reportUncaughtExceptionAtEventLoop(globalObject, exception);
        RETURN_IF_EXCEPTION(scope, jsUndefined());
        return jsUndefined();
    }
    JSC::MarkedArgumentBuffer args;
    args.append(processObject);
    args.append(JSC::jsNumber(fd));
    args.append(jsBoolean(bun_stdio_tty[fd]));
    BunProcessStdinFdType fdType = Bun__Process__getStdinFdType(Bun::vm(vm), fd);
    args.append(jsNumber(static_cast<int32_t>(fdType)));

    JSC::CallData callData = JSC::getCallData(getStdioWriteStream);

    auto result = JSC::profiledCall(globalObject, ProfilingReason::API, getStdioWriteStream, callData, globalObject->globalThis(), args);
    if (auto* exception = scope.exception()) {
        if (JSC::AOT::isFunctionDisallowed(getStdioWriteStream))
            return {};
        (void)scope.tryClearException();
        Zig::GlobalObject::reportUncaughtExceptionAtEventLoop(globalObject, exception);
        RETURN_IF_EXCEPTION(scope, jsUndefined());
        return jsUndefined();
    }

    ASSERT_WITH_MESSAGE(JSC::isJSArray(result), "Expected an array from getStdioWriteStream");
    JSC::JSArray* resultObject = uncheckedDowncast<JSC::JSArray>(result);

    // process.stdout and process.stderr differ from other Node.js streams in important ways:
    // 1. They are used internally by console.log() and console.error(), respectively.
    // 2. Writes may be synchronous depending on what the stream is connected to and whether the system is Windows or POSIX:
    // Files: synchronous on Windows and POSIX
    // TTYs (Terminals): asynchronous on Windows, synchronous on POSIX
    // Pipes (and sockets): synchronous on Windows, asynchronous on POSIX
    bool forceSync = false;
#if OS(WINDOWS)
    forceSync = fdType == BunProcessStdinFdType::file || fdType == BunProcessStdinFdType::pipe;
#else
    // Note: files are always sync anyway.
    // forceSync = fdType == BunProcessStdinFdType::file || bun_stdio_tty[fd];

    // TODO: once console.* is wired up to write/read through the same buffering mechanism as FileSink for process.stdout, process.stderr, we can make this non-blocking for sockets on POSIX.
    // Until then, we have to force it to be sync EVEN for sockets or else console.log() may flush at a different time than process.stdout.write.
    forceSync = true;
#endif
    if (forceSync) {
        JSValue sink = resultObject->getIndex(globalObject, 1);
        RETURN_IF_EXCEPTION(scope, jsUndefined());
        Bun__ForceFileSinkToBeSynchronousForProcessObjectStdio(globalObject, JSValue::encode(sink));
    }

    JSValue stream = resultObject->getIndex(globalObject, 0);
    RETURN_IF_EXCEPTION(scope, jsUndefined());
    return stream;
}

static JSValue constructStdout(VM& vm, JSObject* processObject)
{
    return constructStdioWriteStream(processObject->globalObject(), processObject, 1);
}

static JSValue constructStderr(VM& vm, JSObject* processObject)
{
    return constructStdioWriteStream(processObject->globalObject(), processObject, 2);
}

JSC_DEFINE_HOST_FUNCTION(jsFunctionIsStandardOutputStream, (JSGlobalObject * lexicalGlobalObject, CallFrame* callFrame))
{
    auto& vm = JSC::getVM(lexicalGlobalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    JSValue value = callFrame->argument(0);

    auto& keptNames = WebCore::clientData(vm)->standardOutputStreamNames;
    if (keptNames[0].isNull()) [[unlikely]]
        keptNames = { Identifier::fromString(vm, "process"_s), Identifier::fromString(vm, "stdout"_s), Identifier::fromString(vm, "stderr"_s) };
    PropertyName processName(keptNames[0]);
    auto isPlainValue = [](JSValue own) {
        return own && !own.isGetterSetter() && !own.isCustomGetterSetter();
    };

    JSValue holder;
    bool isStreamLeftUnmade = false;
    for (unsigned index : { 1u, 2u }) {
        // Nothing of the program has run since the first read of `process`, unless the first stream was read the long way: the second read finds the same.
        if (!holder) {
            // What lies on the global object as a plain property is what a read finds.
            JSValue own = lexicalGlobalObject->getDirect(vm, processName);
            auto* hostGlobalObject = own ? nullptr : dynamicDowncast<Zig::GlobalObject>(lexicalGlobalObject);
            if (isPlainValue(own)) [[likely]]
                holder = own;
            else if (hostGlobalObject && !hostGlobalObject->staticPropertiesReified())
                holder = hostGlobalObject->processObject();
            else {
                PropertySlot slot(lexicalGlobalObject, PropertySlot::InternalMethodType::Get);
                bool isDeclared = lexicalGlobalObject->getPropertySlot(lexicalGlobalObject, processName, slot);
                RETURN_IF_EXCEPTION(scope, {});
                if (!isDeclared)
                    return throwVMError(lexicalGlobalObject, scope, createUndefinedVariableError(lexicalGlobalObject, keptNames[0]));
                holder = slot.getValue(lexicalGlobalObject, processName);
                RETURN_IF_EXCEPTION(scope, {});
            }
        }

        PropertyName name(keptNames[index]);
        JSValue held;
        if (auto* process = dynamicDowncast<Process>(holder)) {
            JSValue own = process->getDirect(vm, name);
            bool isStillToBeMade = !own && !process->staticPropertiesReified();
            if (isStillToBeMade) {
                isStreamLeftUnmade = true;
                continue;
            }
            // The stream that a read has made lies on the object as a plain property.
            if (isPlainValue(own))
                held = own;
        }
        if (!held) {
            held = holder.get(lexicalGlobalObject, name);
            RETURN_IF_EXCEPTION(scope, {});
            holder = {};
        }
        bool isSame = JSValue::strictEqual(lexicalGlobalObject, held, value);
        RETURN_IF_EXCEPTION(scope, {});
        if (isSame)
            return JSValue::encode(jsBoolean(true));
    }
    return JSValue::encode(isStreamLeftUnmade ? jsUndefined() : jsBoolean(false));
}

#if OS(WINDOWS)
#define STDIN_FILENO 0
#endif

static JSValue constructStdin(VM& vm, JSObject* processObject)
{
    auto* globalObject = processObject->globalObject();
    if (auto* ports = Bindgen::Generated::JSGlobalScope::stdioPorts(globalObject).getObject())
        return constructNodeWorkerStdioStream(globalObject, processObject, ports, 0);
    auto scope = DECLARE_TOP_EXCEPTION_SCOPE(vm);
    JSC::JSFunction* getStdinStream = JSC::JSFunction::create(vm, globalObject, processObjectInternalsGetStdinStreamCodeGenerator(vm), globalObject);
    JSC::MarkedArgumentBuffer args;
    if (vm.hasCompiledCode() && JSC::AOT::isUnreachableLibraryFunction(getStdinStream)) {
        getStdinStream = JSC::JSFunction::create(vm, globalObject, stdioGetLightStdinStreamCodeGenerator(vm), globalObject);
        if (JSC::AOT::isUnreachableLibraryFunction(getStdinStream)) {
            JSValue stream = constructBareStream(globalObject, processObject, STDIN_FILENO, {});
            return scope.exception() ? JSValue() : stream;
        }
        args.append(jsBoolean(bun_stdio_tty[STDIN_FILENO]));
        args.append(JSFunction::create(vm, globalObject, 0, ""_s, Process_functionNeedsWholeInputStream, JSC::ImplementationVisibility::Private));
    } else {
        args.append(processObject);
        args.append(JSC::jsNumber(STDIN_FILENO));
        args.append(jsBoolean(bun_stdio_tty[STDIN_FILENO]));
        BunProcessStdinFdType fdType = Bun__Process__getStdinFdType(Bun::vm(vm), STDIN_FILENO);
        args.append(jsNumber(static_cast<int32_t>(fdType)));
    }
    JSC::CallData callData = JSC::getCallData(getStdinStream);

    auto result = JSC::profiledCall(globalObject, ProfilingReason::API, getStdinStream, callData, globalObject, args);
    if (auto* exception = scope.exception()) {
        if (JSC::AOT::isFunctionDisallowed(getStdinStream))
            return {};
        (void)scope.tryClearException();
        Zig::GlobalObject::reportUncaughtExceptionAtEventLoop(globalObject, exception);
        RETURN_IF_EXCEPTION(scope, jsUndefined());
        return jsUndefined();
    }
    return result;
}

static JSValue constructProcessSend(VM& vm, JSObject* processObject)
{
    auto* globalObject = processObject->globalObject();
    if (Bun__GlobalObject__hasIPC(globalObject)) {
        return JSC::JSFunction::create(vm, globalObject, 1, String("send"_s), JSC::removableFunction<Bun::Feature::ProcessIpc, JSC::RemovedFeatureStub::Throw, Bun::Bindgen::Generated::IpcHost::jsSend>(), ImplementationVisibility::Public);
    } else {
        return jsUndefined();
    }
}

JSC_DEFINE_HOST_FUNCTION(Bun__Process__disconnect, (JSGlobalObject * globalObject, JSC::CallFrame* callFrame))
{
    if (!JSC::callRemovable<Bun::Feature::Ipc, JSC::RemovedFeatureStub::ReturnDefault, Bun__GlobalObject__connectedIPC>(globalObject)) {
        Process__emitErrorEvent(globalObject, JSValue::encode(createError(globalObject, ErrorCode::ERR_IPC_DISCONNECTED, "IPC channel is already disconnected"_s)));
        return JSC::JSValue::encode(jsUndefined());
    }

    Bun__closeChildIPC(globalObject);
    return JSC::JSValue::encode(jsUndefined());
}

static JSValue constructProcessDisconnect(VM& vm, JSObject* processObject)
{
    auto* globalObject = processObject->globalObject();
    if (Bun__GlobalObject__hasIPC(globalObject)) {
        return JSC::JSFunction::create(vm, globalObject, 1, String("disconnect"_s), JSC::removableFunction<Bun::Feature::ProcessIpc, JSC::RemovedFeatureStub::Throw, Bun__Process__disconnect>(), ImplementationVisibility::Public);
    } else {
        return jsUndefined();
    }
}

static JSValue constructProcessChannel(VM& vm, JSObject* processObject)
{
    auto* globalObject = processObject->globalObject();
    if (Bun__GlobalObject__hasIPC(globalObject)) {
        return callLazyProcessBuilder(vm, globalObject, processObjectInternalsGetChannelCodeGenerator, JSC::ArgList());
    }
    return jsUndefined();
}

#if OS(WINDOWS)
#define getpid _getpid
#define getppid Bun__Process__getParentId
extern "C" int32_t Bun__Process__getParentId();
#endif

static JSValue constructPid(VM& vm, JSObject* processObject)
{
    return jsNumber(getpid());
}

JSC_DEFINE_CUSTOM_GETTER(processPpid, (JSC::JSGlobalObject * globalObject, JSC::EncodedJSValue thisValue, JSC::PropertyName))
{
    // Always call the syscall so the value reflects reparenting
    // (e.g. after the original parent dies and the child is
    // reparented to init). Matches Node.js behavior.
    return JSValue::encode(jsNumber(getppid()));
}

JSC_DEFINE_CUSTOM_SETTER(setProcessPpid, (JSC::JSGlobalObject * globalObject, JSC::EncodedJSValue thisValue, JSC::EncodedJSValue encodedValue, JSC::PropertyName propertyName))
{
    // Match Node.js: writing to process.ppid replaces the live
    // accessor with the written value on this object, so
    // subsequent reads return what was written.
    JSC::JSObject* thisObject = dynamicDowncast<JSC::JSObject>(JSValue::decode(thisValue));
    if (!thisObject) {
        return false;
    }
    auto scope = DECLARE_THROW_SCOPE(JSC::getVM(globalObject));
    RELEASE_AND_RETURN(scope, Bun::defineOwnDataProperty(globalObject, thisObject, propertyName, JSValue::decode(encodedValue), 0));
}

static JSValue constructArgv0(VM& vm, JSObject* processObject)
{
    auto* globalObject = processObject->globalObject();
    return JSValue::decode(Bun__Process__createArgv0(globalObject));
}

static JSValue constructExecPath(VM& vm, JSObject* processObject)
{
    auto* globalObject = processObject->globalObject();
    return JSValue::decode(Bun__Process__getExecPath(globalObject));
}

static JSValue constructArgv(VM& vm, JSObject* processObject)
{
    return JSValue::decode(Bun__Process__createArgv(processObject->globalObject()));
}

static JSValue constructExecArgv(VM& vm, JSObject* processObject)
{
    return JSValue::decode(Bun__Process__createExecArgv(processObject->globalObject()));
}

// argv[1] is the main module, and `bun test --isolate=modules` runs many with one `process`.
extern "C" void Bun__Process__resetArgv(Zig::GlobalObject* globalObject)
{
    auto& vm = globalObject->vm();
    auto* process = globalObject->processObject();
    auto name = Identifier::fromString(vm, "argv"_s);
    // Until it's first read, it's a lazy property that constructArgv() makes.
    if (!process->getDirect(vm, name))
        return;
    JSValue argv = JSValue::decode(Bun__Process__createArgv(globalObject));
    if (!argv) [[unlikely]]
        return;
    process->putDirect(vm, name, argv, 0);
    // Bun.argv is process.argv as of its first read.
    if (auto* bun = globalObject->bunObject(); bun->getDirect(vm, name))
        bun->putDirect(vm, name, argv, PropertyAttribute::DontDelete | 0);
}

JSC_DEFINE_CUSTOM_GETTER(processGetEval, (JSGlobalObject * globalObject, EncodedJSValue thisValue, PropertyName))
{
    Process* process = getProcessObject(globalObject, JSValue::decode(thisValue));
    if (!process) {
        return JSValue::encode(jsUndefined());
    }

    return Bun__Process__getEval(globalObject);
}

JSC_DEFINE_CUSTOM_SETTER(setProcessGetEval, (JSGlobalObject * globalObject, EncodedJSValue thisValue, EncodedJSValue encodedValue, PropertyName))
{
    // dont allow setting eval from js
    return true;
}

static JSValue constructBrowser(VM& vm, JSObject* processObject)
{
    return jsBoolean(false);
}

static JSValue constructVersion(VM& vm, JSObject* processObject)
{
    return JSC::jsString(vm, makeString("v"_s, ASCIILiteral::fromLiteralUnsafe(REPORTED_NODEJS_VERSION)));
}

static JSValue constructIsBun(VM& vm, JSObject* processObject)
{
    return jsBoolean(true);
}

static JSValue constructRevision(VM& vm, JSObject* processObject)
{
    return JSC::jsString(vm, makeAtomString(ASCIILiteral::fromLiteralUnsafe(Bun__version_sha)));
}

static JSValue constructEnv(VM& vm, JSObject* processObject)
{
    auto* globalObject = uncheckedDowncast<Zig::GlobalObject>(processObject->globalObject());
    // Returning empty with an exception pending skips reification, so this read throws and the next read retries.
    auto scope = DECLARE_TOP_EXCEPTION_SCOPE(vm);
    JSObject* env = globalObject->processEnvObject();
    RETURN_IF_EXCEPTION(scope, {});
    return env;
}

#define PROCESS_BINDING_NOT_IMPLEMENTED_ISSUE(str, issue)                                                                                                                                                                                \
    {                                                                                                                                                                                                                                    \
        throwScope.throwException(globalObject, createError(globalObject, String("process.binding(\"" str "\") is not implemented in Bun. Track the status & thumbs up the issue: https://github.com/oven-sh/bun/issues/" issue ""_s))); \
        return JSValue::encode(JSValue {});                                                                                                                                                                                              \
    }

#define PROCESS_BINDING_NOT_IMPLEMENTED(str)                                                                                                                                                                                            \
    {                                                                                                                                                                                                                                   \
        throwScope.throwException(globalObject, createError(globalObject, String("process.binding(\"" str "\") is not implemented in Bun. If that breaks something, please file an issue and include a reproducible code sample."_s))); \
        return JSValue::encode(JSValue {});                                                                                                                                                                                             \
    }

inline JSValue processBindingUtil(Zig::GlobalObject* globalObject, JSC::VM& vm)
{
    return BUN_REQUIRE_INTERNAL_MODULE(globalObject, NodeUtilTypes, "process.binding");
}

inline JSValue processBindingConfig(Zig::GlobalObject* globalObject, JSC::VM& vm)
{
    auto config = JSC::constructEmptyObject(globalObject, globalObject->objectPrototype(), 9);
#ifdef BUN_DEBUG
    putDirectNamed(vm, config, "isDebugBuild"_s, jsBoolean(true));
#else
    putDirectNamed(vm, config, "isDebugBuild"_s, jsBoolean(false));
#endif
    putDirectNamed(vm, config, "hasOpenSSL"_s, jsBoolean(true));
    putDirectNamed(vm, config, "fipsMode"_s, jsBoolean(true));
    putDirectNamed(vm, config, "hasIntl"_s, jsBoolean(true));
    putDirectNamed(vm, config, "hasTracing"_s, jsBoolean(true));
    putDirectNamed(vm, config, "hasNodeOptions"_s, jsBoolean(true));
    putDirectNamed(vm, config, "hasInspector"_s, jsBoolean(true));
    putDirectNamed(vm, config, "noBrowserGlobals"_s, jsBoolean(false));
    putDirectNamed(vm, config, "bits"_s, jsNumber(64));
    return config;
}

JSValue createCryptoX509Object(JSGlobalObject* globalObject)
{
    auto& vm = JSC::getVM(globalObject);
    auto cryptoX509 = JSC::constructEmptyObject(globalObject, globalObject->objectPrototype(), 1);
    putDirectNamed(vm, cryptoX509, "isX509Certificate"_s, JSC::JSFunction::create(vm, globalObject, 1, String("isX509Certificate"_s), jsIsX509Certificate, ImplementationVisibility::Public));
    return cryptoX509;
}

JSC_DEFINE_HOST_FUNCTION(Process_functionBinding, (JSGlobalObject * jsGlobalObject, CallFrame* callFrame))
{
    auto& vm = JSC::getVM(jsGlobalObject);
    auto throwScope = DECLARE_THROW_SCOPE(vm);
    auto globalObject = uncheckedDowncast<Zig::GlobalObject>(jsGlobalObject);
    auto process = globalObject->processObject();

    if (Bun__Node__ProcessPendingDeprecation && !process->m_warnedProcessBinding) {
        // Node latches DEP0111 once per Environment via deprecate(). Bun's own builtins call
        // process.binding() too (node uses internalBinding), so internal callers don't warn/latch.
        String callerURL;
        JSC::StackVisitor::visit(callFrame, vm, [&](JSC::StackVisitor& visitor) -> WTF::IterationStatus {
            if (Zig::isImplementationVisibilityPrivate(visitor))
                return WTF::IterationStatus::Continue;
            if (visitor->hasLineAndColumnInfo()) {
                callerURL = Zig::sourceURL(visitor);
                return WTF::IterationStatus::Done;
            }
            return WTF::IterationStatus::Continue;
        });
        bool isInternalCaller = callerURL.startsWith("node:"_s) || callerURL.startsWith("bun:"_s) || callerURL.startsWith("internal"_s);
        if (!isInternalCaller) {
            process->m_warnedProcessBinding = true;
            Process::emitWarning(globalObject,
                jsString(vm, String("process.binding() is deprecated. Please use public APIs instead."_s)),
                jsString(vm, String("DeprecationWarning"_s)),
                jsString(vm, String("DEP0111"_s)),
                jsUndefined());
            RETURN_IF_EXCEPTION(throwScope, {});
        }
    }

    auto moduleName = callFrame->argument(0).toWTFString(globalObject);
    RETURN_IF_EXCEPTION(throwScope, {});

    if (moduleName == "async_wrap"_s) PROCESS_BINDING_NOT_IMPLEMENTED("async_wrap");
    if (moduleName == "buffer"_s) return JSValue::encode(globalObject->processBindingBuffer());
    if (moduleName == "cares_wrap"_s) PROCESS_BINDING_NOT_IMPLEMENTED("cares_wrap");
    if (moduleName == "config"_s) return JSValue::encode(processBindingConfig(globalObject, vm));
    if (moduleName == "constants"_s) return JSValue::encode(globalObject->processBindingConstants());
    if (moduleName == "contextify"_s) PROCESS_BINDING_NOT_IMPLEMENTED("contextify");
    if (moduleName == "crypto"_s) PROCESS_BINDING_NOT_IMPLEMENTED("crypto");
    if (moduleName == "crypto/x509"_s) return JSValue::encode(createCryptoX509Object(globalObject));
    if (moduleName == "fs"_s) RELEASE_AND_RETURN(throwScope, JSValue::encode(globalObject->processBindingFs()));
    if (moduleName == "fs_event_wrap"_s) PROCESS_BINDING_NOT_IMPLEMENTED("fs_event_wrap");
    if (moduleName == "http_parser"_s) return JSValue::encode(globalObject->processBindingHTTPParser());
    if (moduleName == "icu"_s) PROCESS_BINDING_NOT_IMPLEMENTED("icu");
    if (moduleName == "inspector"_s) PROCESS_BINDING_NOT_IMPLEMENTED("inspector");
    if (moduleName == "js_stream"_s) PROCESS_BINDING_NOT_IMPLEMENTED("js_stream");
    if (moduleName == "natives"_s) return JSValue::encode(process->bindingNatives());
    if (moduleName == "os"_s) PROCESS_BINDING_NOT_IMPLEMENTED("os");
    if (moduleName == "pipe_wrap"_s) PROCESS_BINDING_NOT_IMPLEMENTED("pipe_wrap");
    if (moduleName == "process_wrap"_s) PROCESS_BINDING_NOT_IMPLEMENTED("process_wrap");
    if (moduleName == "signal_wrap"_s) PROCESS_BINDING_NOT_IMPLEMENTED("signal_wrap");
    if (moduleName == "spawn_sync"_s) PROCESS_BINDING_NOT_IMPLEMENTED("spawn_sync");
    if (moduleName == "stream_wrap"_s) PROCESS_BINDING_NOT_IMPLEMENTED_ISSUE("stream_wrap", "4957");
    if (moduleName == "tcp_wrap"_s) PROCESS_BINDING_NOT_IMPLEMENTED("tcp_wrap");
    if (moduleName == "tls_wrap"_s) PROCESS_BINDING_NOT_IMPLEMENTED("tls_wrap");
    if (moduleName == "tty_wrap"_s) return JSValue::encode(Bun::createNodeTTYWrapObject(globalObject));
    if (moduleName == "udp_wrap"_s) PROCESS_BINDING_NOT_IMPLEMENTED("udp_wrap");
    if (moduleName == "url"_s) PROCESS_BINDING_NOT_IMPLEMENTED("url");
    if (moduleName == "util"_s) RELEASE_AND_RETURN(throwScope, JSValue::encode(processBindingUtil(globalObject, vm)));
    if (moduleName == "uv"_s) return JSValue::encode(process->bindingUV());
    if (moduleName == "v8"_s) PROCESS_BINDING_NOT_IMPLEMENTED("v8");
    if (moduleName == "zlib"_s) PROCESS_BINDING_NOT_IMPLEMENTED("zlib");

    throwScope.throwException(globalObject, createError(globalObject, makeString("No such module: "_s, moduleName)));
    return {};
}

template<typename Visitor>
void Process::visitChildrenImpl(JSCell* cell, Visitor& visitor)
{
    Process* thisObject = uncheckedDowncast<Process>(cell);
    ASSERT_GC_OBJECT_INHERITS(thisObject, info());
    Base::visitChildren(thisObject, visitor);

    thisObject->m_bindingUV.visit(visitor);
    thisObject->m_bindingNatives.visit(visitor);
}

DEFINE_VISIT_CHILDREN(Process);

static Process* getProcessObject(JSC::JSGlobalObject* lexicalGlobalObject, JSValue thisValue)
{
    Process* process = dynamicDowncast<Process>(thisValue);

    // Handle "var memoryUsage = process.memoryUsage; memoryUsage()"
    if (!process) [[unlikely]] {
        // Handle calling this function from inside a node:vm
        Zig::GlobalObject* zigGlobalObject = defaultGlobalObject(lexicalGlobalObject);

        return zigGlobalObject->processObject();
    }

    return process;
}

#if defined(__APPLE__)
static bool readTaskVMInfo(task_vm_info_data_t& info)
{
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    return task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS;
}
#endif

#if !OS(WINDOWS)
extern "C" int getRSS(size_t* rss)
{
#if defined(__APPLE__)
    // Same as libuv since https://github.com/libuv/libuv/pull/5217 (Node on libuv <= 1.52.1 reports resident_size).
    task_vm_info_data_t info = {};
    if (!readTaskVMInfo(info))
        return -1;
    *rss = static_cast<size_t>(info.phys_footprint);
    return 0;
#elif defined(__linux__)
    // Taken from libuv.
    char buf[1024];
    const char* s;
    ssize_t n;
    long val;
    int opened;
    int i;

    do
        opened = open("/proc/self/stat", O_RDONLY);
    while (opened == -1 && errno == EINTR);

    OwnedFd fd { opened };
    if (!fd)
        return errno;

    do
        n = read(fd.get(), buf, sizeof(buf) - 1);
    while (n == -1 && errno == EINTR);

    if (n == -1)
        return errno;
    buf[n] = '\0';

    s = strchr(buf, ' ');
    if (s == NULL)
        goto err;

    s += 1;
    if (*s != '(')
        goto err;

    s = strchr(s, ')');
    if (s == NULL)
        goto err;

    for (i = 1; i <= 22; i++) {
        s = strchr(s + 1, ' ');
        if (s == NULL)
            goto err;
    }

    errno = 0;
    val = strtol(s, NULL, 10);
    if (errno != 0)
        goto err;
    if (val < 0)
        goto err;

    *rss = val * getpagesize();
    return 0;

err:
    return EINVAL;
#elif defined(__FreeBSD__)
    // ru_maxrss is the high-water mark, not current RSS. Match Node/libuv:
    // sysctl({KERN_PROC_PID, getpid()}) → kinfo_proc.ki_rssize.
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid() };
    struct kinfo_proc kinfo;
    size_t len = sizeof(kinfo);
    if (sysctl(mib, 4, &kinfo, &len, nullptr, 0) != 0)
        return errno;
    *rss = static_cast<size_t>(kinfo.ki_rssize) * static_cast<size_t>(getpagesize());
    return 0;
#else
#error "Unknown platform"
#endif
}

// High-water mark of the number getRSS() reports, in bytes.
extern "C" int getPeakRSS(size_t* peak)
{
#if defined(__APPLE__)
    // Not Node's ru_maxrss (peak resident_size): with compressed memory that can be lower than getRSS().
    task_vm_info_data_t info = {};
    if (!readTaskVMInfo(info))
        return -1;
    *peak = static_cast<size_t>(info.ledger_phys_footprint_peak);
    return 0;
#else
    struct rusage rusage;
    if (getrusage(RUSAGE_SELF, &rusage) != 0)
        return errno;
    // ru_maxrss is kilobytes on Linux and FreeBSD.
    *peak = static_cast<size_t>(rusage.ru_maxrss) * 1024;
    return 0;
#endif
}
#endif // !OS(WINDOWS)

struct HeapUsage {
    size_t total;
    size_t used;
    size_t external;
    size_t arrayBuffers;
};

extern "C" void Bun__Process__heapUsage(JSGlobalObject* globalObject, HeapUsage* usage)
{
    auto& vm = JSC::getVM(globalObject);
    usage->total = vm.heap.blockBytesAllocated();
    size_t used = WebCore::clientData(vm)->heapSizeAfterLastCollection();
    usage->used = used ? used : usage->total;
    usage->external = vm.heap.extraMemorySize() + vm.heap.externalMemorySize();
    usage->arrayBuffers = vm.heap.arrayBufferSize();
}
JSC_DEFINE_HOST_FUNCTION(Process_stubEmptyFunction, (JSGlobalObject * globalObject, CallFrame* callFrame))
{
    return JSValue::encode(jsUndefined());
}

JSC_DEFINE_HOST_FUNCTION(Process_stubFunctionReturningArray, (JSGlobalObject * globalObject, CallFrame* callFrame))
{
    return JSValue::encode(JSC::constructEmptyArray(globalObject, nullptr));
}

static JSValue Process_stubEmptyArray(VM& vm, JSObject* processObject)
{
    // Lazy property builder: exceptions must not propagate into
    // reifyStaticProperty, which performs no exception check.
    auto scope = DECLARE_TOP_EXCEPTION_SCOPE(vm);
    JSC::JSArray* array = JSC::constructEmptyArray(processObject->globalObject(), nullptr);
    if (auto* exception = scope.exception()) [[unlikely]] {
        (void)scope.tryClearException();
        Zig::GlobalObject::reportUncaughtExceptionAtEventLoop(processObject->globalObject(), exception);
        RETURN_IF_EXCEPTION(scope, {});
        return JSC::jsUndefined();
    }
    return array;
}

static JSValue constructMemoryUsage(VM& vm, JSObject* processObject)
{
    auto* globalObject = processObject->globalObject();
    JSC::JSFunction* memoryUsage = JSC::JSFunction::create(vm, globalObject, 0, String("memoryUsage"_s), Bindgen::Generated::NodeProcess::jsMemoryUsage, ImplementationVisibility::Public);

    JSC::JSFunction* rss = JSC::JSFunction::create(vm, globalObject, 0, String("rss"_s), Bindgen::Generated::NodeProcess::jsMemoryUsageRss, ImplementationVisibility::Public);

    putDirectNamed(vm, memoryUsage, "rss"_s, rss);
    return memoryUsage;
}

JSC_DEFINE_HOST_FUNCTION(jsFunctionReportUncaughtException, (JSC::JSGlobalObject * globalObject, JSC::CallFrame* callFrame))
{
    JSValue arg0 = callFrame->argument(0);
    Bun__reportUnhandledError(globalObject, JSValue::encode(arg0));
    return JSValue::encode(jsUndefined());
}

JSC_DEFINE_HOST_FUNCTION(jsFunctionMakeProcessInheritFrom, (JSC::JSGlobalObject * globalObject, JSC::CallFrame* callFrame))
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_TOP_EXCEPTION_SCOPE(vm);
    JSValue prototype = callFrame->argument(0);

    [&] {
        JSValue processPrototype = defaultGlobalObject(globalObject)->processObject()->getPrototype(globalObject);
        RETURN_IF_EXCEPTION(scope, void());
        if (!processPrototype.isObject() || processPrototype == globalObject->objectPrototype())
            return;
        bool inheritsAlready = JSObject::defaultHasInstance(globalObject, processPrototype, prototype);
        RETURN_IF_EXCEPTION(scope, void());
        if (!inheritsAlready)
            asObject(processPrototype)->setPrototype(vm, globalObject, prototype, true);
    }();

    // Where the prototype cannot be relinked, process keeps its native chain.
    if (scope.exception()) [[unlikely]]
        (void)scope.tryClearException();
    return JSValue::encode(jsUndefined());
}

JSC_DEFINE_HOST_FUNCTION(jsFunctionDrainMicrotaskQueue, (JSC::JSGlobalObject * globalObject, JSC::CallFrame* callFrame))
{
    JSC::getVM(globalObject).drainMicrotasks();
    return JSValue::encode(jsUndefined());
}

// This does the equivalent of
// return require.cache.get(Bun.main)
static JSValue constructMainModuleProperty(VM& vm, JSObject* processObject)
{
    // Lazy property builder: exceptions must not propagate into
    // reifyStaticProperty, which performs no exception check.
    auto scope = DECLARE_TOP_EXCEPTION_SCOPE(vm);
    auto* globalObject = defaultGlobalObject(processObject->globalObject());
    // No file of an ahead-of-time executable is in the require map.
    if (Bun::hasCompiledModules()) {
        JSValue mainModule = Bun::mainModuleOfExecutable(globalObject);
        if (auto* exception = scope.exception()) [[unlikely]] {
            (void)scope.tryClearException();
            Zig::GlobalObject::reportUncaughtExceptionAtEventLoop(globalObject, exception);
            RETURN_IF_EXCEPTION(scope, {});
            return JSC::jsUndefined();
        }
        return mainModule;
    }
    auto* bun = globalObject->bunObject();
    auto& builtinNames = Bun::builtinNames(vm);
    JSValue mainValue = bun->get(globalObject, builtinNames.mainPublicName());
    if (auto* exception = scope.exception()) [[unlikely]] {
        (void)scope.tryClearException();
        Zig::GlobalObject::reportUncaughtExceptionAtEventLoop(globalObject, exception);
        RETURN_IF_EXCEPTION(scope, {});
        return JSC::jsUndefined();
    }
    auto* requireMap = globalObject->requireMap();
    JSValue mainModule = requireMap->get(globalObject, mainValue);
    if (auto* exception = scope.exception()) [[unlikely]] {
        (void)scope.tryClearException();
        Zig::GlobalObject::reportUncaughtExceptionAtEventLoop(globalObject, exception);
        RETURN_IF_EXCEPTION(scope, {});
        return JSC::jsUndefined();
    }
    return mainModule;
}

// `bun test` runs many main modules in one process, so it doesn't cache what the function above returns.
JSC_DEFINE_CUSTOM_GETTER(processMainModuleOfTestFile, (JSGlobalObject * lexicalGlobalObject, EncodedJSValue, PropertyName))
{
    auto& vm = JSC::getVM(lexicalGlobalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    auto* globalObject = defaultGlobalObject(lexicalGlobalObject);
    if (Bun::hasCompiledModules())
        RELEASE_AND_RETURN(scope, JSValue::encode(Bun::mainModuleOfExecutable(globalObject)));
    JSValue main = globalObject->bunObject()->get(globalObject, Bun::builtinNames(vm).mainPublicName());
    RETURN_IF_EXCEPTION(scope, {});
    RELEASE_AND_RETURN(scope, JSValue::encode(Bun::testFileRequireMap(globalObject)->get(globalObject, main)));
}

JSC_DEFINE_CUSTOM_SETTER(setProcessMainModuleOfTestFile, (JSGlobalObject * globalObject, EncodedJSValue thisValue, EncodedJSValue value, PropertyName propertyName))
{
    auto* thisObject = dynamicDowncast<JSObject>(JSValue::decode(thisValue));
    if (!thisObject)
        return false;
    auto scope = DECLARE_THROW_SCOPE(JSC::getVM(globalObject));
    RELEASE_AND_RETURN(scope, Bun::defineOwnDataProperty(globalObject, thisObject, propertyName, JSValue::decode(value), 0));
}

extern "C" void Bun__didCreateNextTickQueue(JSC::VM*);

JSValue Process::constructNextTickFn(JSC::VM& vm, Zig::GlobalObject* globalObject)
{
    // Only the thread's default realm drains a tick queue (GlobalObject::drainMicrotasks), so other realms queue their ticks there.
    if (!globalObject->isThreadLocalDefaultGlobalObject) {
        auto* nextTickFunction = JSC::JSFunction::create(vm, globalObject, 1, "nextTick"_s, Bun__Process__nextTickInDefaultRealm, ImplementationVisibility::Public);
        Bun__Process__setNextTickFunction(globalObject, JSValue::encode(nextTickFunction));
        return nextTickFunction;
    }

    JSNextTickQueue* nextTickQueueObject;
    if (!globalObject->m_nextTickQueue) {
        nextTickQueueObject = JSNextTickQueue::create(globalObject);
        globalObject->m_nextTickQueue.set(vm, globalObject, nextTickQueueObject);
        Bun__didCreateNextTickQueue(&vm);
    } else {
        nextTickQueueObject = globalObject->m_nextTickQueue.get();
    }

    JSC::JSFunction* initializer = JSC::JSFunction::create(vm, globalObject, processObjectInternalsInitializeNextTickQueueCodeGenerator(vm), globalObject);

    JSC::MarkedArgumentBuffer args;
    args.append(this);
    args.append(nextTickQueueObject);
    args.append(JSC::JSFunction::create(vm, globalObject, 1, String(), jsFunctionDrainMicrotaskQueue, ImplementationVisibility::Private));

    // Lazy property builder: exceptions must not propagate into
    // reifyStaticProperty, which performs no exception check.
    auto scope = DECLARE_TOP_EXCEPTION_SCOPE(vm);
    JSValue nextTickFunction = JSC::profiledCall(globalObject, ProfilingReason::API, initializer, JSC::getCallData(initializer), globalObject->globalThis(), args);
    if (auto* exception = scope.exception()) [[unlikely]] {
        if (JSC::AOT::isFunctionDisallowed(initializer))
            return {};
        (void)scope.tryClearException();
        Zig::GlobalObject::reportUncaughtExceptionAtEventLoop(globalObject, exception);
        RETURN_IF_EXCEPTION(scope, {});
        return JSC::jsUndefined();
    }
    if (nextTickFunction && nextTickFunction.isObject()) {
        Bun__Process__setNextTickFunction(globalObject, JSValue::encode(nextTickFunction));
    }

    return nextTickFunction;
}

static JSValue constructProcessNextTickFn(VM& vm, JSObject* processObject)
{
    JSGlobalObject* lexicalGlobalObject = processObject->globalObject();
    Zig::GlobalObject* globalObject = uncheckedDowncast<Zig::GlobalObject>(lexicalGlobalObject);
    return uncheckedDowncast<Process>(processObject)->constructNextTickFn(JSC::getVM(globalObject), globalObject);
}

static JSValue constructFeatures(VM& vm, JSObject* processObject)
{
    // {
    //     inspector: true,
    //     debug: false,
    //     uv: true,
    //     ipv6: true,
    //     tls_alpn: true,
    //     tls_sni: true,
    //     tls_ocsp: true,
    //     tls: true,
    //     cached_builtins: [Getter]
    // }
    auto* globalObject = processObject->globalObject();
    auto scope = DECLARE_TOP_EXCEPTION_SCOPE(vm);
    auto* object = constructEmptyObject(globalObject);

    // node:inspector serves a CDP endpoint, precise coverage and breakpoint
    // pausing; the long tail of CDP domains (Network, NodeWorker, Target,
    // tracing, DOMStorage, permissions) are not implemented yet.
    putDirectNamed(vm, object, "inspector"_s, jsBoolean(true));
#ifdef BUN_DEBUG
    putDirectNamed(vm, object, "debug"_s, jsBoolean(true));
#else
    putDirectNamed(vm, object, "debug"_s, jsBoolean(false));
#endif
    // lying
    putDirectNamed(vm, object, "uv"_s, jsBoolean(true));

    putDirectNamed(vm, object, "ipv6"_s, jsBoolean(true));
    putDirectNamed(vm, object, "tls_alpn"_s, jsBoolean(true));
    putDirectNamed(vm, object, "tls_sni"_s, jsBoolean(true));
    putDirectNamed(vm, object, "tls_ocsp"_s, jsBoolean(true));
    putDirectNamed(vm, object, "tls"_s, jsBoolean(true));
    putDirectNamed(vm, object, "cached_builtins"_s, jsBoolean(true));
    putDirectNamed(vm, object, "openssl_is_boringssl"_s, jsBoolean(true));
    putDirectNamed(vm, object, "quic"_s, jsBoolean(true));
    putDirectNamed(vm, object, "require_module"_s, jsBoolean(true));
    putDirectNamed(vm, object, "typescript"_s, jsString(vm, String("transform"_s)));

    RETURN_IF_EXCEPTION(scope, {});
    return object;
}

static uint16_t debugPort = 9229;

JSC_DEFINE_CUSTOM_GETTER(processDebugPort, (JSC::JSGlobalObject * globalObject, JSC::EncodedJSValue thisValue, JSC::PropertyName))
{
    return JSC::JSValue::encode(jsNumber(debugPort));
}

JSC_DEFINE_CUSTOM_SETTER(setProcessDebugPort, (JSC::JSGlobalObject * globalObject, JSC::EncodedJSValue thisValue, JSC::EncodedJSValue encodedValue, JSC::PropertyName))
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    JSValue value = JSValue::decode(encodedValue);

    double port = value.toNumber(globalObject);
    RETURN_IF_EXCEPTION(scope, {});

    if (std::isnan(port) || std::isinf(port)) {
        port = 0;
    }

    if ((port != 0 && port < 1024) || port > 65535) {
        throwNodeRangeError(globalObject, scope, "process.debugPort must be 0 or in range 1024 to 65535"_s);
        return false;
    }

    debugPort = floor(port);
    return true;
}

JSC_DEFINE_CUSTOM_GETTER(processTitle, (JSC::JSGlobalObject * globalObject, JSC::EncodedJSValue thisValue, JSC::PropertyName))
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    auto* result = jsString(globalObject->vm(), Bun__Process__getTitle(globalObject).transferToWTFString());
    RETURN_IF_EXCEPTION(scope, {});
    RELEASE_AND_RETURN(scope, JSValue::encode(result));
}

JSC_DEFINE_CUSTOM_SETTER(setProcessTitle, (JSC::JSGlobalObject * globalObject, JSC::EncodedJSValue thisValue, JSC::EncodedJSValue value, JSC::PropertyName))
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    JSC::JSObject* thisObject = dynamicDowncast<JSC::JSObject>(JSValue::decode(thisValue));
    JSC::JSString* jsString = dynamicDowncast<JSC::JSString>(JSValue::decode(value));
    if (!thisObject || !jsString) {
        return false;
    }
    WTF::String wtfStr = jsString->value(globalObject);
    RETURN_IF_EXCEPTION(scope, false);
    BunString str = Bun::toString(wtfStr);
    Bun__Process__setTitle(globalObject, &str);
    return true;
}

JSValue getCachedCwd(JSC::JSGlobalObject* globalObject)
{
    return JSValue::decode(Process__getCachedCwd(globalObject));
}

void clearCachedCwd(JSC::JSGlobalObject* globalObject)
{
    Bun__Process__clearCachedCwd(globalObject);
}
JSC_DEFINE_HOST_FUNCTION(Process_functionLoadBuiltinModule, (JSGlobalObject * globalObject, CallFrame* callFrame))
{
    auto* zigGlobalObject = uncheckedDowncast<Zig::GlobalObject>(globalObject);
    VM& vm = zigGlobalObject->vm();
    auto scope = DECLARE_THROW_SCOPE(vm);

    JSValue id = callFrame->argument(0);
    if (!id.isString()) {
        return Bun::ERR::INVALID_ARG_TYPE(scope, globalObject, "moduleName"_s, "string"_s, id);
    }

    Bun::willRequire(globalObject, id);
    RETURN_IF_EXCEPTION(scope, {});

    String idWtfStr = id.toWTFString(zigGlobalObject);
    RETURN_IF_EXCEPTION(scope, {});
    BunString idStr = Bun::toString(idWtfStr);

    JSValue fetchResult = Bun::resolveAndFetchBuiltinModule(zigGlobalObject, &idStr);
    RETURN_IF_EXCEPTION(scope, {});
    if (fetchResult) {
        return JSC::JSValue::encode(fetchResult);
    }

    return JSValue::encode(jsUndefined());
}

JSC_DEFINE_HOST_FUNCTION(Process_functionReallyKill, (JSGlobalObject * globalObject, CallFrame* callFrame))
{
    return Bindgen::Generated::NodeProcess::jsReallyKill(globalObject, callFrame);
}

JSC_DEFINE_HOST_FUNCTION(Process_functionReallyExit, (JSGlobalObject * globalObject, CallFrame* callFrame))
{
    return Bindgen::Generated::Process::jsReallyExit(globalObject, callFrame);
}

/* Source for Process.lut.h
@begin processObjectTable
  _eval                            processGetEval                                      CustomAccessor
  _getActiveHandles                Process_stubFunctionReturningArray                  Function 0
  _getActiveRequests               Process_stubFunctionReturningArray                  Function 0
  _kill                            Process_functionReallyKill                          Function 2
  _linkedBinding                   Process_stubEmptyFunction                           Function 0
  _preload_modules                 Process_stubEmptyArray                              PropertyCallback
  _rawDebug                        constructRawDebug                                   PropertyCallback
  _tickCallback                    Process_stubEmptyFunction                           Function 0
  abort                            Bun::Bindgen::Generated::NodeProcess::jsAbort       Function 1
  allowedNodeEnvironmentFlags      constructAllowedNodeEnvironmentFlags                PropertyCallback
  loadEnvFile                      constructLoadEnvFile                                PropertyCallback
  finalization                     constructFinalization                               PropertyCallback
  arch                             constructArch                                       PropertyCallback
  argv                             constructArgv                                       PropertyCallback
  argv0                            constructArgv0                                      PropertyCallback
  assert                           Bun::Bindgen::Generated::NodeProcess::jsAssert      Function 1
  availableMemory                  Bun::Bindgen::Generated::NodeProcess::jsAvailableMemory Function 0
  binding                          Process_functionBinding                             Function 1
  browser                          constructBrowser                                    PropertyCallback
  channel                          constructProcessChannel                             PropertyCallback
  chdir                            Bun::Bindgen::Generated::NodeProcess::jsChdir       Function 1
  config                           constructProcessConfigObject                        PropertyCallback
  connected                        processConnected                                    CustomAccessor
  constrainedMemory                Bun::Bindgen::Generated::NodeProcess::jsConstrainedMemory Function 0
  cpuUsage                         Bun::Bindgen::Generated::NodeProcess::jsCpuUsage    Function 1
  threadCpuUsage                   Bun::Bindgen::Generated::NodeProcess::jsThreadCpuUsage Function 1
  cwd                              Bun::Bindgen::Generated::NodeProcess::jsCwd         Function 1
  debugPort                        processDebugPort                                    CustomAccessor
  disconnect                       constructProcessDisconnect                          PropertyCallback
  dlopen                           Process_functionDlopen                              Function 1
  emitWarning                      Bun::Bindgen::Generated::Process::jsEmitWarning     Function 1
  env                              constructEnv                                        PropertyCallback
  execArgv                         constructExecArgv                                   PropertyCallback
  execPath                         constructExecPath                                   PropertyCallback
  execve                           Bun::Bindgen::Generated::NodeProcess::jsExecve      Function 3
  exit                             Bun::Bindgen::Generated::Process::jsExit            Function 1
  exitCode                         processExitCode                                     CustomAccessor|DontDelete
  _fatalException                  Bun::Bindgen::Generated::Process::jsFatalException  Function 1
  features                         constructFeatures                                   PropertyCallback
  getActiveResourcesInfo           Process_stubFunctionReturningArray                  Function 0
  getBuiltinModule                 Process_functionLoadBuiltinModule                   Function 1
  hasUncaughtExceptionCaptureCallback Bun::Bindgen::Generated::Process::jsHasUncaughtExceptionCaptureCallback Function 0
  hrtime                           constructProcessHrtimeObject                        PropertyCallback
  isBun                            constructIsBun                                      PropertyCallback
  kill                             Bun::Bindgen::Generated::NodeProcess::jsKill        Function 2
  mainModule                       constructMainModuleProperty                         PropertyCallback
  memoryUsage                      constructMemoryUsage                                PropertyCallback
  moduleLoadList                   Process_stubEmptyArray                              PropertyCallback
  nextTick                         constructProcessNextTickFn                          PropertyCallback
  openStdin                        Bun::Bindgen::Generated::Process::jsOpenStdin       Function 0
  pid                              constructPid                                        PropertyCallback
  platform                         constructPlatform                                   PropertyCallback
  ppid                             processPpid                                         CustomAccessor
  reallyExit                       Process_functionReallyExit                          Function 1
  ref                              Bun::Bindgen::Generated::Process::jsRef             Function 1
  release                          constructProcessReleaseObject                       PropertyCallback
  report                           constructProcessReportObject                        PropertyCallback
  resourceUsage                    Bun::Bindgen::Generated::NodeProcess::jsResourceUsage Function 0
  revision                         constructRevision                                   PropertyCallback
  send                             constructProcessSend                                PropertyCallback
  setSourceMapsEnabled             Bun::Bindgen::Generated::NodeProcess::jsSetSourceMapsEnabled Function 1
  setUncaughtExceptionCaptureCallback Bun::Bindgen::Generated::Process::jsSetUncaughtExceptionCaptureCallback Function 1
  stderr                           constructStderr                                     PropertyCallback
  stdin                            constructStdin                                      PropertyCallback
  stdout                           constructStdout                                     PropertyCallback
  title                            processTitle                                        CustomAccessor
  umask                            Bun::Bindgen::Generated::NodeProcess::jsUmask       Function 1
  unref                            Bun::Bindgen::Generated::Process::jsUnref           Function 1
  uptime                           Bun::Bindgen::Generated::NodeProcess::jsUptime      Function 1
  version                          constructVersion                                    PropertyCallback
  versions                         constructVersions                                   PropertyCallback

#if !OS(WINDOWS)
  getegid                          Bun::Bindgen::Generated::NodeProcess::jsGetegid     Function 0
  geteuid                          Bun::Bindgen::Generated::NodeProcess::jsGeteuid     Function 0
  getgid                           Bun::Bindgen::Generated::NodeProcess::jsGetgid      Function 0
  getgroups                        Bun::Bindgen::Generated::NodeProcess::jsGetgroups   Function 0
  getuid                           Bun::Bindgen::Generated::NodeProcess::jsGetuid      Function 0

  setegid                          Bun::Bindgen::Generated::NodeProcess::jsSetegid     Function 1
  seteuid                          Bun::Bindgen::Generated::NodeProcess::jsSeteuid     Function 1
  setgid                           Bun::Bindgen::Generated::NodeProcess::jsSetgid      Function 1
  setgroups                        Bun::Bindgen::Generated::NodeProcess::jsSetgroups   Function 1
  initgroups                       Bun::Bindgen::Generated::NodeProcess::jsInitgroups  Function 2
  setuid                           Bun::Bindgen::Generated::NodeProcess::jsSetuid      Function 1
#endif
@end
*/
#include "BunProcess.lut.h"

const JSC::ClassInfo Process::s_info
    = { "Process"_s, &Base::s_info, &processObjectTable, nullptr,
          CREATE_METHOD_TABLE(Process) };

void Process::finishCreation(JSC::VM& vm)
{
    Base::finishCreation(vm);

    Bun__Process__didCreate(globalObject(), JSValue::encode(WebCore::JSEventEmitter::prototype(vm, *defaultGlobalObject(globalObject()))));
    installDefaultWarningListener(vm);
    wrapped().onDidChangeListener = &onDidChangeListeners;

    m_bindingUV.initLater([](const JSC::LazyProperty<Process, JSC::JSObject>::Initializer& init) {
        init.set(Bun::ProcessBindingUV::create(init.vm, init.owner->globalObject()));
    });
    m_bindingNatives.initLater([](const JSC::LazyProperty<Process, JSC::JSObject>::Initializer& init) {
        init.set(Bun::ProcessBindingNatives::create(init.vm, ProcessBindingNatives::createStructure(init.vm, init.owner->globalObject())));
    });

    putDirect(vm, vm.propertyNames->toStringTagSymbol, jsString(vm, String("process"_s)), 0);
    putDirect(vm, Identifier::fromString(vm, "_exiting"_s), jsBoolean(false), 0);
    if (isBunTest)
        putDirectCustomAccessor(vm, Identifier::fromString(vm, "mainModule"_s), CustomGetterSetter::create(vm, processMainModuleOfTestFile, setProcessMainModuleOfTestFile), PropertyAttribute::CustomAccessor | 0);

    // No-op stubs Node only has on the main thread; a worker_threads Worker's process lacks them.
    if (!WebCore::clientData(vm)->isNodeWorkerVM()) {
        putDirectNativeFunction(vm, globalObject(), Identifier::fromString(vm, "_debugEnd"_s), 0, Process_stubEmptyFunction, ImplementationVisibility::Public, NoIntrinsic, 0);
        putDirectNativeFunction(vm, globalObject(), Identifier::fromString(vm, "_debugProcess"_s), 0, Process_stubEmptyFunction, ImplementationVisibility::Public, NoIntrinsic, 0);
        putDirectNativeFunction(vm, globalObject(), Identifier::fromString(vm, "_startProfilerIdleNotifier"_s), 0, Process_stubEmptyFunction, ImplementationVisibility::Public, NoIntrinsic, 0);
        putDirectNativeFunction(vm, globalObject(), Identifier::fromString(vm, "_stopProfilerIdleNotifier"_s), 0, Process_stubEmptyFunction, ImplementationVisibility::Public, NoIntrinsic, 0);
    }

    // Node's addReadOnlyProcessAlias: read-only so `process.noDeprecation = false`
    // is ignored, but a per-Process property — a Worker must not flip the main
    // thread. Unflagged it stays an ordinary undefined slot user code can set.
    constexpr unsigned readOnlyAlias = JSC::PropertyAttribute::ReadOnly | 0;
    if (Bun__Node__ProcessTraceWarnings)
        putDirect(vm, Identifier::fromString(vm, "traceProcessWarnings"_s), jsBoolean(true), readOnlyAlias);
    if (Bun__Node__ProcessTraceDeprecation)
        putDirect(vm, Identifier::fromString(vm, "traceDeprecation"_s), jsBoolean(true), readOnlyAlias);
    if (Bun__Node__ProcessThrowDeprecation)
        putDirect(vm, Identifier::fromString(vm, "throwDeprecation"_s), jsBoolean(true), readOnlyAlias);
    if (Bun__Node__ProcessNoDeprecation)
        putDirect(vm, Identifier::fromString(vm, "noDeprecation"_s), jsBoolean(true), readOnlyAlias);
    if (Bun__Node__ProcessPendingDeprecation)
        putDirect(vm, Identifier::fromString(vm, "pendingDeprecation"_s), jsBoolean(true), readOnlyAlias);
    if (Bun__Node__ProcessNoWarnings)
        putDirect(vm, Identifier::fromString(vm, "noProcessWarnings"_s), jsBoolean(true), readOnlyAlias);
}

} // namespace Bun
