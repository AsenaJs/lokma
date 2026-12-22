#include "root.h"
#include "ZigGlobalObject.h"
#include "wtf/SIMDUTF.h"
#include <JavaScriptCore/GetterSetter.h>
#include <JavaScriptCore/JSArray.h>
#include <JavaScriptCore/JSGenericTypedArrayViewInlines.h>
#include <JavaScriptCore/JSTypedArrays.h>
#include <JavaScriptCore/PropertyDescriptor.h>
#include <JavaScriptCore/StructureInlines.h>

namespace Bun {

using namespace JSC;

/// The characters of a resolved Latin-1 string that is ASCII, or the bytes of a Uint8Array. False for anything else, and if there are none.
extern "C" bool NodeHTTPServer__bytesOfChunk(EncodedJSValue encodedChunk, const uint8_t** bytes, size_t* length)
{
    JSValue chunk = JSValue::decode(encodedChunk);
    std::span<const uint8_t> found;
    if (chunk.isString()) {
        const WTF::StringImpl* impl = asString(chunk)->tryGetValueImpl();
        if (!impl || !impl->is8Bit())
            return false;
        found = byteCast<uint8_t>(impl->span8());
        bool isAllASCII = found.size() < 64 ? WTF::charactersAreAllASCII(impl->span8()) : simdutf::validate_ascii(reinterpret_cast<const char*>(found.data()), found.size());
        if (!isAllASCII)
            return false;
    } else if (auto* view = dynamicDowncast<JSC::JSUint8Array>(chunk))
        found = view->span();
    else
        return false;
    if (found.empty())
        return false;
    *bytes = found.data();
    *length = found.size();
    return true;
}

/// The length of `array`, whose texts are in `texts` if there is room for them. -1 if it is no array, or holds anything but resolved Latin-1 strings.
extern "C" int64_t NodeHTTPServer__latin1TextsOf(EncodedJSValue array, FfiSlice<Latin1Character>* texts, size_t capacity)
{
    auto* values = dynamicDowncast<JSC::JSArray>(JSValue::decode(array));
    if (!values)
        return -1;
    unsigned length = values->length();
    if (length > capacity)
        return length;
    for (unsigned i = 0; i < length; ++i) {
        JSValue value = values->tryGetIndexQuickly(i);
        if (!value || !value.isString())
            return -1;
        const WTF::StringImpl* impl = asString(value)->tryGetValueImpl();
        if (!impl || !impl->is8Bit())
            return -1;
        auto characters = impl->span8();
        texts[i].ptr = characters.data();
        texts[i].len = characters.size();
    }
    return length;
}

/// Defines the first three accessors of `from` on `to`.
extern "C" void NodeHTTPServer__copyAccessors(JSC::JSGlobalObject* globalObject, EncodedJSValue encodedTo, EncodedJSValue encodedFrom)
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    auto* to = JSValue::decode(encodedTo).getObject();
    auto* from = JSValue::decode(encodedFrom).getObject();
    if (!to || !from || from->structure()->isCompiledStructure()) [[unlikely]]
        return;
    struct Accessor {
        JSC::Identifier name;
        JSC::GetterSetter* getterSetter;
        unsigned attributes;
    };
    std::array<Accessor, 3> accessors;
    size_t count = 0;
    from->structure()->forEachProperty(vm, [&](const JSC::PropertyTableEntry& entry) {
        if (entry.attributes() & JSC::PropertyAttribute::Accessor)
            accessors[count++] = { JSC::Identifier::fromUid(vm, entry.key()), uncheckedDowncast<JSC::GetterSetter>(from->getDirect(entry.offset())), entry.attributes() };
        return count < accessors.size();
    });
    for (auto& [name, getterSetter, attributes] : std::span(accessors).first(count)) {
        auto* structure = to->structure();
        JSC::PropertyOffset offset;
        if (to->type() == JSC::FinalObjectType && !structure->isCompiledStructure() && !structure->isDictionary()
            && JSC::Structure::addPropertyTransitionToExistingStructure(structure, name, attributes, offset)) [[likely]] {
            to->putDirectNonIndexAccessor(vm, name, getterSetter, attributes);
            continue;
        }
        JSC::PropertyDescriptor descriptor;
        descriptor.setAccessorDescriptor(getterSetter, attributes);
        to->methodTable()->defineOwnProperty(to, globalObject, name, descriptor, true);
        RETURN_IF_EXCEPTION(scope, void());
    }
}

} // namespace Bun
