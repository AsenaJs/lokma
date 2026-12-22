#pragma once

#include "root.h"
#include <JavaScriptCore/LazyProperty.h>
#include <JavaScriptCore/Strong.h>

namespace WebCore {
}

namespace Zig {
class GlobalObject;
}

namespace Bun {

using namespace JSC;
using namespace WebCore;

// Automocks a module's exports. With `spy` the mocks call through, and nested objects are mutated in place unless `leaveOriginalAlone`.
JSC::JSValue mockObject(Zig::GlobalObject*, JSC::JSValue exports, bool spy, bool leaveOriginalAlone = false);

// For `vi.dynamicImportSettled()`. `import` is the module loader's own promise for an `import()`, not the one script gets.
// `key` is null unless there are module mocks.
void didStartDynamicImport(Zig::GlobalObject*, JSC::JSPromise* import, const String& key);

// Wrapper to scope a bunch of GlobalObject properties related to mocks
class JSMockModule final {
public:
#define FOR_EACH_JSMOCKMODULE_GC_MEMBER(V) \
    V(Structure, mockModuleStructure)

#define DECLARE_JSMOCKMODULE_GC_MEMBER(T, name) \
    LazyProperty<JSGlobalObject, T> name;
    FOR_EACH_JSMOCKMODULE_GC_MEMBER(DECLARE_JSMOCKMODULE_GC_MEMBER)
#undef DECLARE_JSMOCKMODULE_GC_MEMBER

    static JSMockModule create(JSC::JSGlobalObject*);

    JSC::WriteBarrier<JSC::Unknown> realm;
    JSC::WriteBarrier<JSC::Structure> mockFunctionStructure;
    JSC::WriteBarrier<JSC::Unknown> statePrototype;

    // Called by GlobalObject::visitChildren
    template<typename Visitor>
    void visit(Visitor& visitor);
};

}
