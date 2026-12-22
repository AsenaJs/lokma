#pragma once

#include "root.h"

#include "BunBuiltinNames.h"
#include "BunClientData.h"
#include "JSEventEmitter.h"

#if OS(WINDOWS)
#include <uv/version.h>
#endif

namespace Zig {
class GlobalObject;
}

namespace Bun {
using namespace JSC;

// Bytes. phys_footprint (Activity Monitor's number) on macOS, the resident set size elsewhere.
extern "C" int getRSS(size_t* rss);
extern "C" int getPeakRSS(size_t* peak);

#if OS(WINDOWS)
inline constexpr char reportedLibuvVersion[] = STRINGIZE_VALUE_OF(UV_VERSION_MAJOR) "." STRINGIZE_VALUE_OF(UV_VERSION_MINOR) "." STRINGIZE_VALUE_OF(UV_VERSION_PATCH);
#else
inline constexpr char reportedLibuvVersion[] = "1.48.0";
#endif

class Process : public WebCore::JSEventEmitter {
    using Base = WebCore::JSEventEmitter;

    LazyProperty<Process, JSObject> m_bindingUV;
    LazyProperty<Process, JSObject> m_bindingNatives;

    void installDefaultWarningListener(JSC::VM&);

public:
    Process(JSC::Structure* structure, WebCore::JSDOMGlobalObject& globalObject, Ref<WebCore::EventEmitter>&& impl)
        : Base(structure, globalObject, WTF::move(impl))
    {
    }

    DECLARE_EXPORT_INFO;

    static void destroy(JSC::JSCell* cell)
    {
        static_cast<Process*>(cell)->Process::~Process();
    }

    ~Process();

    // Node's per-Environment EmitProcessEnvWarning one-shot for DEP0104.
    bool m_emitEnvNonstringWarning = true;
    // DEP0111/DEP0119 latches. Node's deprecate() closures live in each
    // Environment's own JS, so every worker warns once itself.
    bool m_warnedProcessBinding = false;
    bool m_warnedErrname = false;

    static constexpr unsigned StructureFlags = Base::StructureFlags | HasStaticPropertyTable;

    JSValue constructNextTickFn(JSC::VM& vm, Zig::GlobalObject* globalObject);

    static JSValue emitWarning(JSC::JSGlobalObject* lexicalGlobalObject, JSValue warning, JSValue type, JSValue code, JSValue ctor);

    static JSC::Structure* createStructure(JSC::VM& vm, JSC::JSGlobalObject* globalObject,
        JSC::JSValue prototype)
    {
        return Bun::createClassStructure(vm, globalObject, prototype, JSC::TypeInfo(JSC::ObjectType, StructureFlags), info());
    }

    static Process* create(WebCore::JSDOMGlobalObject& globalObject, JSC::Structure* structure)
    {
        auto emitter = WebCore::EventEmitter::create(*globalObject.scriptExecutionContext());
        Process* accessor = new (NotNull, JSC::allocateCell<Process>(globalObject.vm())) Process(structure, globalObject, WTF::move(emitter));
        accessor->finishCreation(globalObject.vm());
        return accessor;
    }

    DECLARE_VISIT_CHILDREN;

    template<typename, SubspaceAccess mode>
    static JSC::GCClient::IsoSubspace* subspaceFor(JSC::VM& vm)
    {
        if constexpr (mode == JSC::SubspaceAccess::Concurrently)
            return nullptr;
        return WebCore::subspaceForImpl<Process, WebCore::UseCustomHeapCellType::No>(vm, BUN_SUBSPACE_SLOTS(m_clientSubspaceForProcessObject, m_subspaceForProcessObject));
    }

    void finishCreation(JSC::VM& vm);

    inline JSObject* bindingUV() { return m_bindingUV.getInitializedOnMainThread(this); }
    inline JSObject* bindingNatives() { return m_bindingNatives.getInitializedOnMainThread(this); }
};

JSC_DECLARE_HOST_FUNCTION(Process_functionDlopen);

// Routes its argument onto the uncaught-exception path. Used, via $newCppFunction, by the
// node-style callback shims in src/js.
JSC_DECLARE_HOST_FUNCTION(jsFunctionReportUncaughtException);

JSC_DECLARE_HOST_FUNCTION(jsFunctionIsStandardOutputStream);

// node:events hands it EventEmitter.prototype, which goes above the native prototype of process.
JSC_DECLARE_HOST_FUNCTION(jsFunctionMakeProcessInheritFrom);

// process.cwd() as a JSString, cached on the process object until it changes.
JSC::JSValue getCachedCwd(JSC::JSGlobalObject*);
void clearCachedCwd(JSC::JSGlobalObject*);

} // namespace Bun
