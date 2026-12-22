#include "root.h"
#include "headers.h"
#include "BunClientData.h"
#include "FFIPointerRoots.h"
#include "RemovableFeatures.h"

using namespace JSC;
using namespace WebCore;

/* -- BEGIN DOMCall DEFINITIONS -- */

JSC_DEFINE_HOST_FUNCTION(FFI__ptr__slowpathWrapper, (JSC::JSGlobalObject * globalObject, JSC::CallFrame* frame))
{
    BUN_REMOVABLE_HOST_FUNCTION_DEFINITION(Ffi, FFI__ptr__slowpathWrapper);
    auto& vm = JSC::getVM(globalObject);
    JSC::EncodedJSValue address = FFI__ptr__slowpath(globalObject, JSValue::encode(frame->thisValue()), reinterpret_cast<JSC::EncodedJSValue*>(frame->addressOfArgumentsStart()), frame->argumentCount());
    if (JSValue::decode(address).isNumber())
        WebCore::clientData(vm)->ffiPointerRoots(vm).add(frame->uncheckedArgument(0).asCell(), frame);
    return address;
}

extern "C" void FFI__ptr__put(JSC::JSGlobalObject* globalObject, JSC::JSObject* thisObject)
{
    JSFunction* function = JSFunction::create(
        globalObject->vm(),
        globalObject,
        1,
        String("ptr"_s),
        FFI__ptr__slowpathWrapper,
        ImplementationVisibility::Public,
        NoIntrinsic);
    thisObject->putDirect(
        globalObject->vm(),
        Identifier::fromString(globalObject->vm(), "ptr"_s),
        function);
}

/* -- END DOMCall DEFINITIONS-- */
