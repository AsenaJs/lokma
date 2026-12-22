#pragma once

#include "_NativeModule.h"

extern "C" JSC::EncodedJSValue Bun__NativeModule__abortController(JSC::JSGlobalObject*);

namespace Zig {

DEFINE_NATIVE_MODULE(AbortControllerModule)
{
    auto* globalObject = static_cast<Zig::GlobalObject*>(lexicalGlobalObject);
    appendNativeModuleObject(globalObject, Bun__NativeModule__abortController, nullptr, exportNames, exportValues);
}

} // namespace Zig
