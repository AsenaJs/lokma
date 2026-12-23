

#include "root.h"

#include "ZigGlobalObject.h"
#include "WebCoreJSBuiltins.h"
#include "JavaScriptCore/ExceptionHelpers.h"
#include "JavaScriptCore/JSString.h"
#include "JavaScriptCore/Error.h"
#include "JavaScriptCore/JSArrayBufferView.h"
#include "JavaScriptCore/JSCell.h"
#include "JavaScriptCore/JSGlobalObject.h"
#include "BufferEncodingType.h"
#include "JavaScriptCore/JSCJSValue.h"

#include "JSBuffer.h"

#include "JavaScriptCore/ArgList.h"
#include "JavaScriptCore/ExceptionScope.h"

#include "ExtendedDOMClientIsoSubspaces.h"
#include "ExtendedDOMIsoSubspaces.h"
#include "IDLTypes.h"
// #include "JSBlob.h"
#include "JSDOMBinding.h"
#include "JSDOMConvertBase.h"
#include "JSDOMConvertInterface.h"
#include "JSDOMConvertStrings.h"
#include "JSDOMExceptionHandling.h"
#include "JSDOMGlobalObject.h"
#include "JSDOMGlobalObjectInlines.h"
#include "JSDOMOperation.h"
#include "JSDOMWrapperCache.h"
#include "GeneratedDomContext.h"
#include "WebCoreJSClientData.h"
#include <JavaScriptCore/FunctionPrototype.h>
#include <JavaScriptCore/HeapAnalyzer.h>

#include <JavaScriptCore/JSFunction.h>
#include <JavaScriptCore/InternalFunction.h>
#include <JavaScriptCore/LazyClassStructure.h>
#include <JavaScriptCore/LazyClassStructureInlines.h>
#include <JavaScriptCore/FunctionPrototype.h>

#include <JavaScriptCore/JSDestructibleObjectHeapCellType.h>
#include <JavaScriptCore/SlotVisitorMacros.h>
#include <JavaScriptCore/SubspaceInlines.h>
#include <wtf/MathExtras.h>
#include <wtf/GetPtr.h>
#include <wtf/PointerPreparations.h>
#include <wtf/URL.h>
#include <wtf/text/Base64.h>
#include <wtf/text/WTFString.h>
#include <JavaScriptCore/BuiltinNames.h>

#include "JSBufferEncodingType.h"
#include "ErrorCode.h"
#include "NodeValidator.h"
#include "wtf/Assertions.h"
#include "wtf/Forward.h"
#include <JavaScriptCore/JSBase.h>
#if ENABLE(MEDIA_SOURCE)
#include "BufferMediaSource.h"
#include "JSMediaSource.h"
#endif

#if OS(WINDOWS)
#include <windows.h>
#endif

#include <JavaScriptCore/DOMJITAbstractHeap.h>
#include <JavaScriptCore/DFGAbstractHeap.h>

// #include <JavaScriptCore/JSTypedArrayViewPrototype.h>
#include <JavaScriptCore/BufferAccessorRegistry.h>
#include <JavaScriptCore/JSArrayBufferViewInlines.h>
#include <JavaScriptCore/MathCommon.h>
#include <wtf/FlipBytes.h>
#include <wtf/UnalignedAccess.h>
#include <JavaScriptCore/JSArray.h>
#include <JavaScriptCore/JSGenericTypedArrayViewInlines.h>
#include <JavaScriptCore/JSObjectInlines.h>
#include <JavaScriptCore/JSGlobalObjectInlines.h>
#include <JavaScriptCore/IdentifierInlines.h>
#include "GeneratedNodeBuffer.h"

using namespace JSC;
using namespace WebCore;

extern "C" EncodedJSValue WebCore_BufferEncodingType_toJS(JSC::JSGlobalObject* lexicalGlobalObject, WebCore::BufferEncodingType encoding)
{
    return JSC::JSValue::encode(WebCore::convertEnumerationToJS(*lexicalGlobalObject, encoding));
}

bool Bun::rejectBytesNoCopyAboveArrayBufferLimit(JSC::JSGlobalObject* globalObject, JSC::ThrowScope& scope, const void* bytes, size_t length, JSTypedArrayBytesDeallocator deallocator, void* deallocatorContext)
{
    if (length <= MAX_ARRAY_BUFFER_SIZE) [[likely]]
        return false;

    if (deallocator)
        deallocator(const_cast<void*>(bytes), deallocatorContext);
    JSC::throwOutOfMemoryError(globalObject, scope);
    return true;
}

JSC::ArrayBufferDestructorFunction Bun::destructorForBytesNoCopy(JSTypedArrayBytesDeallocator deallocator, void* deallocatorContext)
{
    if (!deallocator)
        return nullptr;
    return createSharedTask<void(void*)>([=](void* bytes) {
        deallocator(bytes, deallocatorContext);
    });
}

WTF::MallocSpan<uint8_t, WTF::StringImplMalloc> Bun::copySharedBytes(JSC::JSGlobalObject* globalObject, JSC::ThrowScope& scope, std::span<const uint8_t> bytes)
{
    if (bytes.empty())
        return {};
    auto copy = WTF::MallocSpan<uint8_t, WTF::StringImplMalloc>::tryMalloc(bytes.size());
    if (!copy) [[unlikely]] {
        JSC::throwOutOfMemoryError(globalObject, scope);
        return {};
    }
    memcpySpan(copy.mutableSpan(), bytes);
    return copy;
}

static JSC::EncodedJSValue bufferFromPointer(JSC::JSGlobalObject* lexicalGlobalObject, char* ptr, size_t length, void* ctx, JSTypedArrayBytesDeallocator bytesDeallocator, decltype(&ArrayBuffer::createFromBytes) createFromBytes)
{
    JSC::JSUint8Array* uint8Array = nullptr;

    auto* globalObject = defaultGlobalObject(lexicalGlobalObject);
    auto* subclassStructure = globalObject->JSBufferSubclassStructure();
    auto scope = DECLARE_THROW_SCOPE(lexicalGlobalObject->vm());

    if (length > 0) [[likely]] {
        if (Bun::rejectBytesNoCopyAboveArrayBufferLimit(lexicalGlobalObject, scope, ptr, length, bytesDeallocator, ctx)) [[unlikely]]
            return {};

        auto buffer = createFromBytes({ reinterpret_cast<const uint8_t*>(ptr), length }, Bun::destructorForBytesNoCopy(bytesDeallocator, ctx));

        uint8Array = JSC::JSUint8Array::create(lexicalGlobalObject, subclassStructure, WTF::move(buffer), 0, length);
    } else {
        // Ownership of ptr was transferred to us. Even though the resulting Buffer is empty,
        // the caller may have handed over a live allocation (e.g. FFI toBuffer with a
        // finalizer, or sqlite3_serialize returning a non-null pointer with length 0), so
        // honor the deallocator instead of silently leaking it.
        if (bytesDeallocator) {
            bytesDeallocator(ptr, ctx);
        }
        uint8Array = JSC::JSUint8Array::create(lexicalGlobalObject, subclassStructure, 0);
    }

    // JSUint8Array::create throws only on OOM — or with a termination request
    // pending on this VM (a worker being stopped), which any exception check
    // materialises. Either way there is no buffer.
    RETURN_IF_EXCEPTION(scope, {});
    ASSERT(uint8Array);

    return JSC::JSValue::encode(uint8Array);
}

JSC::EncodedJSValue JSBuffer__bufferFromPointerAndLengthAndDeinit(JSC::JSGlobalObject* globalObject, char* ptr, size_t length, void* ctx, JSTypedArrayBytesDeallocator bytesDeallocator)
{
    ASSERT(!length || bytesDeallocator);
    return bufferFromPointer(globalObject, ptr, length, ctx, bytesDeallocator, &ArrayBuffer::createFromBytes);
}

// For bun:ffi, whose libraries go on using the bytes.
extern "C" JSC::EncodedJSValue JSBuffer__bufferFromPointerInPlace(JSC::JSGlobalObject* globalObject, char* ptr, size_t length, void* ctx, JSTypedArrayBytesDeallocator bytesDeallocator)
{
    return bufferFromPointer(globalObject, ptr, length, ctx, bytesDeallocator, &ArrayBuffer::createFromBytesInPlace);
}

namespace WebCore {
using namespace JSC;

JSC::JSUint8Array* createBuffer(JSC::JSGlobalObject* lexicalGlobalObject, Ref<JSC::ArrayBuffer>&& backingStore)
{
    size_t length = backingStore->byteLength();
    return JSC::JSUint8Array::create(lexicalGlobalObject, defaultGlobalObject(lexicalGlobalObject)->JSBufferSubclassStructure(), WTF::move(backingStore), 0, length);
}

static JSC::JSUint8Array* createBuffer(JSC::JSGlobalObject* lexicalGlobalObject, const uint8_t* ptr, size_t length)
{
    auto* buffer = createUninitializedBuffer(lexicalGlobalObject, length);

    if (ptr && length > 0 && buffer) [[likely]]
        memcpy(buffer->typedVector(), ptr, length);

    return buffer;
}

JSC::JSUint8Array* createBuffer(JSC::JSGlobalObject* lexicalGlobalObject, const std::span<const uint8_t> data)
{
    return createBuffer(lexicalGlobalObject, data.data(), data.size());
}

extern "C" EncodedJSValue JSBuffer__createWithArrayBuffer(JSGlobalObject* globalObject, ArrayBuffer& backingStore)
{
    return JSValue::encode(createBuffer(globalObject, Ref { backingStore }));
}

JSC::JSUint8Array* createEmptyBuffer(JSC::JSGlobalObject* lexicalGlobalObject)
{
    return createUninitializedBuffer(lexicalGlobalObject, 0);
}

JSC::JSUint8Array* createUninitializedBuffer(JSC::JSGlobalObject* lexicalGlobalObject, size_t length)
{
    auto* globalObject = defaultGlobalObject(lexicalGlobalObject);
    auto* subclassStructure = globalObject->JSBufferSubclassStructure();

    return JSC::JSUint8Array::createUninitialized(lexicalGlobalObject, subclassStructure, length);
}

static JSC::JSUint8Array* JSBuffer__bufferFromLengthAsArray(JSC::JSGlobalObject* lexicalGlobalObject, int64_t length)
{
    auto throwScope = DECLARE_THROW_SCOPE(lexicalGlobalObject->vm());

    if (length < 0) [[unlikely]] {
        throwNodeRangeError(lexicalGlobalObject, throwScope, "Invalid array length"_s);
        return nullptr;
    }
    if (length > MAX_ARRAY_BUFFER_SIZE) {
        Bun::ERR::OUT_OF_RANGE(throwScope, lexicalGlobalObject, "size"_s, 0, MAX_ARRAY_BUFFER_SIZE, jsNumber(length));
        return nullptr;
    }

    auto* globalObject = defaultGlobalObject(lexicalGlobalObject);
    auto* subclassStructure = globalObject->JSBufferSubclassStructure();
    JSC::JSUint8Array* uint8Array = JSC::JSUint8Array::create(lexicalGlobalObject, subclassStructure, static_cast<size_t>(length));
    RELEASE_AND_RETURN(throwScope, uint8Array);
}

extern "C" JSC::EncodedJSValue JSBuffer__bufferFromLength(JSC::JSGlobalObject* lexicalGlobalObject, int64_t length)
{
    return JSC::JSValue::encode(JSBuffer__bufferFromLengthAsArray(lexicalGlobalObject, length));
}

JSC::EncodedJSValue constructFromEncoding(JSGlobalObject* lexicalGlobalObject, WTF::StringView view, WebCore::BufferEncodingType encoding)
{
    auto& vm = JSC::getVM(lexicalGlobalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);

    JSC::EncodedJSValue result;

    if (view.is8Bit()) {
        const auto span = view.span8();

        switch (encoding) {
        case WebCore::BufferEncodingType::utf8:
            if (WTF::charactersAreAllASCII(span)) {
                result = JSValue::encode(createBuffer(lexicalGlobalObject, byteCast<uint8_t>(span.data()), span.size()));
                break;
            }
            [[fallthrough]];
        case WebCore::BufferEncodingType::ucs2:
        case WebCore::BufferEncodingType::utf16le:
        case WebCore::BufferEncodingType::base64:
        case WebCore::BufferEncodingType::base64url:
        case WebCore::BufferEncodingType::hex: {

            result = Bun__encoding__constructFromLatin1(lexicalGlobalObject, span.data(), span.size(), static_cast<uint8_t>(encoding));
            break;
        }
        case WebCore::BufferEncodingType::ascii: // ascii is a noop for latin1
        case WebCore::BufferEncodingType::latin1: { // The native encoding is latin1, so we don't need to do any conversion.
            result = JSValue::encode(createBuffer(lexicalGlobalObject, byteCast<uint8_t>(span.data()), span.size()));
            break;
        }
        default: {
            result = 0;
            break;
        }
        }
    } else {
        const auto span = view.span16();
        switch (encoding) {
        case WebCore::BufferEncodingType::utf8:
        case WebCore::BufferEncodingType::base64:
        case WebCore::BufferEncodingType::base64url:
        case WebCore::BufferEncodingType::hex:
        case WebCore::BufferEncodingType::ascii:
        case WebCore::BufferEncodingType::latin1: {
            result = Bun__encoding__constructFromUTF16(lexicalGlobalObject, span.data(), span.size(), static_cast<uint8_t>(encoding));
            break;
        }
        case WebCore::BufferEncodingType::ucs2:
        case WebCore::BufferEncodingType::utf16le: {
            // The native encoding is UTF-16
            // so we don't need to do any conversion.
            result = JSValue::encode(createBuffer(lexicalGlobalObject, reinterpret_cast<const unsigned char*>(span.data()), span.size() * 2));
            break;
        }
        default: {
            result = 0;
            break;
        }
        }
    }
    RETURN_IF_EXCEPTION(scope, {});

    JSC::JSValue decoded = JSC::JSValue::decode(result);
    if (!result) [[unlikely]] {
        throwTypeError(lexicalGlobalObject, scope, "An error occurred while decoding the string"_s);
        return {};
    }

    if (decoded.isCell() && decoded.getObject()->isErrorInstance()) {
        scope.throwException(lexicalGlobalObject, decoded);
        return {};
    }
    return result;
}

class JSBufferPrototype : public JSC::JSNonFinalObject {
public:
    using Base = JSC::JSNonFinalObject;
    static JSBufferPrototype* create(JSC::VM& vm, JSGlobalObject* globalObject, JSC::Structure* structure)
    {
        JSBufferPrototype* ptr = new (NotNull, Bun::allocatePlainObjectCell(vm, sizeof(JSBufferPrototype))) JSBufferPrototype(vm, globalObject, structure);
        ptr->finishCreation(vm, globalObject);
        return ptr;
    }

    DECLARE_INFO;
    template<typename CellType, JSC::SubspaceAccess>
    static JSC::GCClient::IsoSubspace* subspaceFor(JSC::VM& vm)
    {
        STATIC_ASSERT_ISO_SUBSPACE_SHARABLE(JSBufferPrototype, Base);
        return &vm.plainObjectSpace();
    }
    static JSC::Structure* createStructure(JSC::VM& vm, JSC::JSGlobalObject* globalObject, JSC::JSValue prototype)
    {
        return Bun::createClassStructure(vm, globalObject, prototype, JSC::TypeInfo(JSC::ObjectType, StructureFlags), info());
    }

private:
    JSBufferPrototype(JSC::VM& vm, JSC::JSGlobalObject* globalObject, JSC::Structure* structure)
        : Base(vm, structure)
    {
    }

    void finishCreation(JSC::VM&, JSC::JSGlobalObject*);
};
STATIC_ASSERT_ISO_SUBSPACE_SHARABLE(JSBufferPrototype, JSBufferPrototype::Base);

JSC::EncodedJSValue jsBufferToStringFromBytes(JSGlobalObject* lexicalGlobalObject, ThrowScope& scope, std::span<const uint8_t> bytes, BufferEncodingType encoding)
{
    auto& vm = lexicalGlobalObject->vm();

    if (bytes.size() == 0) [[unlikely]] {
        RELEASE_AND_RETURN(scope, JSValue::encode(jsEmptyString(vm)));
    }

    if (bytes.size() > WTF::String::MaxLength) {
        return Bun::ERR::STRING_TOO_LONG(scope, lexicalGlobalObject);
    }

    // Check encoding-specific output size limits
    // For hex, output is 2x input size
    if (encoding == BufferEncodingType::hex && bytes.size() > WTF::String::MaxLength / 2) {
        return Bun::ERR::STRING_TOO_LONG(scope, lexicalGlobalObject);
    }
    // For base64, output is ceil(input * 4 / 3)
    if ((encoding == BufferEncodingType::base64 || encoding == BufferEncodingType::base64url) && bytes.size() > (WTF::String::MaxLength / 4) * 3) {
        return Bun::ERR::STRING_TOO_LONG(scope, lexicalGlobalObject);
    }

    switch (encoding) {
    case WebCore::BufferEncodingType::buffer: {
        auto* buffer = createUninitializedBuffer(lexicalGlobalObject, bytes.size());
        RETURN_IF_EXCEPTION(scope, {});
        if (!buffer) [[unlikely]] {
            throwOutOfMemoryError(lexicalGlobalObject, scope);
            return {};
        }
        memcpy(buffer->vector(), bytes.data(), bytes.size());
        return JSC::JSValue::encode(buffer);
    }
    case BufferEncodingType::latin1: {
        std::span<Latin1Character> data;
        auto str = String::tryCreateUninitialized(bytes.size(), data);
        if (str.isNull()) [[unlikely]] {
            return Bun::ERR::MEMORY_ALLOCATION_FAILED(scope, lexicalGlobalObject);
        }

        memcpy(data.data(), bytes.data(), bytes.size());
        return JSValue::encode(jsString(vm, WTF::move(str)));
    }
    case BufferEncodingType::ucs2:
    case BufferEncodingType::utf16le: {
        std::span<char16_t> data;
        size_t u16length = bytes.size() / 2;
        if (u16length == 0) {
            return JSValue::encode(jsEmptyString(vm));
        }
        auto str = String::tryCreateUninitialized(u16length, data);
        if (str.isNull()) [[unlikely]] {
            return Bun::ERR::MEMORY_ALLOCATION_FAILED(scope, lexicalGlobalObject);
        }
        memcpy(reinterpret_cast<void*>(data.data()), bytes.data(), u16length * 2);
        return JSValue::encode(jsString(vm, WTF::move(str)));
    }
    case BufferEncodingType::ascii: {
        std::span<Latin1Character> data;
        auto str = String::tryCreateUninitialized(bytes.size(), data);
        if (str.isNull()) [[unlikely]] {
            return Bun::ERR::MEMORY_ALLOCATION_FAILED(scope, lexicalGlobalObject);
        }
        Bun__encoding__writeLatin1(byteCast<Latin1Character>(bytes.data()), bytes.size(), byteCast<uint8_t>(data.data()), data.size(), static_cast<uint8_t>(encoding));
        return JSValue::encode(jsString(vm, WTF::move(str)));
    }

    case WebCore::BufferEncodingType::utf8:
    case WebCore::BufferEncodingType::base64:
    case WebCore::BufferEncodingType::base64url:
    case WebCore::BufferEncodingType::hex: {
        constexpr size_t lengthOfLongestDigest = 64;
        if (bytes.size() <= lengthOfLongestDigest && encoding == BufferEncodingType::base64)
            return JSValue::encode(jsString(vm, WTF::base64EncodeToString(bytes)));
        if (bytes.size() <= lengthOfLongestDigest && encoding == BufferEncodingType::hex) {
            std::span<Latin1Character> digits;
            auto text = String::createUninitialized(bytes.size() * 2, digits);
            for (size_t i = 0; i < bytes.size(); ++i) {
                digits[2 * i] = "0123456789abcdef"[bytes[i] >> 4];
                digits[2 * i + 1] = "0123456789abcdef"[bytes[i] & 15];
            }
            return JSValue::encode(jsString(vm, WTF::move(text)));
        }
        EncodedJSValue res = Bun__encoding__toString(bytes.data(), bytes.size(), lexicalGlobalObject, static_cast<uint8_t>(encoding));
        RETURN_IF_EXCEPTION(scope, {});

        JSValue stringValue = JSValue::decode(res);
        if (!stringValue.isString()) [[unlikely]] {
            scope.throwException(lexicalGlobalObject, stringValue);
            return {};
        }

        RELEASE_AND_RETURN(scope, JSValue::encode(stringValue));
    }
    default: {
        throwTypeError(lexicalGlobalObject, scope, "Unsupported encoding? This shouldn't happen"_s);
        return {};
    }
    }
}

static JSC::EncodedJSValue jsBufferToString(JSC::JSGlobalObject* lexicalGlobalObject, ThrowScope& scope, JSC::JSArrayBufferView* castedThis, size_t offset, size_t length, WebCore::BufferEncodingType encoding)
{
    auto& vm = JSC::getVM(lexicalGlobalObject);

    auto byteLength = castedThis->byteLength();

    if (!byteLength) [[unlikely]] {
        RELEASE_AND_RETURN(scope, JSValue::encode(jsEmptyString(vm)));
    }

    // Callers snapshot byteLength before coercing their arguments, and the user JS
    // those coercions can run may shrink a resizable buffer underneath us, so
    // `offset` and `length` are clamped here rather than asserted.
    if (offset >= byteLength) {
        offset = byteLength;
    }

    if (length > byteLength) {
        length = byteLength;
    }

    if (offset + length > byteLength) {
        length = byteLength - offset;
    }

    auto bytes = castedThis->span().subspan(offset, length);
    if (castedThis->isShared() && encoding == BufferEncodingType::utf8) [[unlikely]] {
        auto copy = Bun::copySharedBytes(lexicalGlobalObject, scope, bytes);
        RETURN_IF_EXCEPTION(scope, {});
        return jsBufferToStringFromBytes(lexicalGlobalObject, scope, copy.span(), encoding);
    }
    return jsBufferToStringFromBytes(lexicalGlobalObject, scope, bytes, encoding);
}

static void unmapBufferBytes(void* mapping, void* lengthAsContext)
{
#if !OS(WINDOWS)
    munmap(mapping, reinterpret_cast<size_t>(lengthAsContext));
#else
    UNUSED_PARAM(lengthAsContext);
    UnmapViewOfFile(mapping);
#endif
}

extern "C" JSC::EncodedJSValue JSBuffer__fromMmap(Zig::GlobalObject* globalObject, void* ptr, size_t length)
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);

    void* lengthAsContext = reinterpret_cast<void*>(length);
    if (Bun::rejectBytesNoCopyAboveArrayBufferLimit(globalObject, scope, ptr, length, unmapBufferBytes, lengthAsContext)) [[unlikely]]
        return {};

    auto* structure = globalObject->JSBufferSubclassStructure();

    auto buffer = ArrayBuffer::createFromBytes({ static_cast<const uint8_t*>(ptr), length }, createSharedTask<void(void*)>([lengthAsContext](void* p) {
        unmapBufferBytes(p, lengthAsContext);
    }));

    auto* view = JSC::JSUint8Array::create(globalObject, structure, WTF::move(buffer), 0, length);
    RETURN_IF_EXCEPTION(scope, {});

    if (!view) [[unlikely]] {
        throwOutOfMemoryError(globalObject, scope);
        return {};
    }

    return JSC::JSValue::encode(view);
}

JSC::Structure* JSBufferConstructor::createStructure(JSC::VM& vm, JSC::JSGlobalObject* globalObject)
{
    JSValue prototype = globalObject->m_typedArrayUint8.constructorInitializedOnMainThread(globalObject);
    return Bun::createClassStructure(vm, globalObject, prototype, JSC::TypeInfo(prototype.asCell()->type(), StructureFlags), info());
}

JSBufferConstructor* JSBufferConstructor::create(JSC::VM& vm, JSC::JSGlobalObject* globalObject, JSC::Structure* structure, JSC::JSObject* prototype)
{
    JSBufferConstructor* constructor = new (NotNull, JSC::allocateCell<JSBufferConstructor>(vm)) JSBufferConstructor(vm, structure);
    constructor->finishCreation(vm, globalObject, prototype);
    return constructor;
}

JSBufferConstructor::JSBufferConstructor(JSC::VM& vm, JSC::Structure* structure)
    : Base(vm, structure, callJSBuffer, constructJSBuffer)
{
}

JSC_ANNOTATE_HOST_FUNCTION(JSBufferConstructorConstruct, JSBufferConstructor::construct);

class JSBuffer : public JSC::JSNonFinalObject {

    DECLARE_INFO;

    static constexpr JSC::JSTypeRange typeRange = { Uint8ArrayType, Uint8ArrayType };
};

const ClassInfo JSBuffer::s_info = {
    "Buffer"_s,
    &JSC::JSUint8Array::s_info,
    nullptr,
    nullptr,
    CREATE_METHOD_TABLE(JSBuffer)
};

bool isInspectFunctionOfBuffer(JSValue value)
{
    auto* function = dynamicDowncast<JSFunction>(value);
    return function && function->isHostFunction() && function->nativeFunction() == JSC::toTagged(jsBufferPrototypeFunction_inspect);
}

/* */

/* Hash table for prototype */

// The columns of JSBufferAccessors.def. An 8-byte Signed or Unsigned accessor reads or writes a BigInt.
enum class BufferAccessorDirection : bool { Read,
    Write };
enum class BufferAccessorEndianness : bool { Little,
    Big };
template<size_t byteCount> using BufferAccessorUnsigned = typename WTF::SizedUnsignedTrait<byteCount>::Type;
template<size_t byteCount> using BufferAccessorSigned = std::make_signed_t<BufferAccessorUnsigned<byteCount>>;
template<size_t byteCount>
    requires(byteCount == 4 || byteCount == 8)
using BufferAccessorFloat = std::conditional_t<byteCount == 4, float, double>;

static const HashTableValue JSBufferPrototypeTableValues[]
    = {
          { "asciiSlice"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_asciiSlice, 2 } },
          { "asciiWrite"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_asciiWrite, 3 } },
          { "base64Slice"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_base64Slice, 2 } },
          { "base64Write"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_base64Write, 3 } },
          { "base64urlSlice"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_base64urlSlice, 2 } },
          { "base64urlWrite"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_base64urlWrite, 3 } },
          { "compare"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_compare, 5 } },
          { "copy"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_copy, 4 } },
          { "equals"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_equals, 1 } },
          { "fill"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_fill, 4 } },
          { "hexSlice"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_hexSlice, 2 } },
          { "hexWrite"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_hexWrite, 3 } },
          { "includes"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_includes, 3 } },
          { "indexOf"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_indexOf, 3 } },
          { "inspect"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_inspect, 2 } },
          { "lastIndexOf"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_lastIndexOf, 3 } },
          { "latin1Slice"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_latin1Slice, 2 } },
          { "latin1Write"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_latin1Write, 3 } },
          { "offset"_s, static_cast<unsigned>(JSC::PropertyAttribute::DontEnum | JSC::PropertyAttribute::ReadOnly | JSC::PropertyAttribute::Accessor | JSC::PropertyAttribute::Builtin), NoIntrinsic, { HashTableValue::BuiltinAccessorType, jsBufferPrototypeOffsetCodeGenerator, 0 } },
          { "parent"_s, static_cast<unsigned>(JSC::PropertyAttribute::DontEnum | JSC::PropertyAttribute::ReadOnly | JSC::PropertyAttribute::Accessor | JSC::PropertyAttribute::Builtin), NoIntrinsic, { HashTableValue::BuiltinAccessorType, jsBufferPrototypeParentCodeGenerator, 0 } },
          { "readBigInt64"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readBigInt64LE, 1 } },
          { "readBigInt64BE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readBigInt64BE, 1 } },
          { "readBigInt64LE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readBigInt64LE, 1 } },
          { "readBigUInt64"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readBigUInt64LE, 1 } },
          { "readBigUInt64BE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readBigUInt64BE, 1 } },
          { "readBigUInt64LE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readBigUInt64LE, 1 } },
          { "readDouble"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readDoubleLE, 1 } },
          { "readDoubleBE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readDoubleBE, 1 } },
          { "readDoubleLE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readDoubleLE, 1 } },
          { "readFloat"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readFloatLE, 1 } },
          { "readFloatBE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readFloatBE, 1 } },
          { "readFloatLE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readFloatLE, 1 } },
          { "readInt16"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readInt16LE, 1 } },
          { "readInt16BE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readInt16BE, 1 } },
          { "readInt16LE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readInt16LE, 1 } },
          { "readInt32"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readInt32LE, 1 } },
          { "readInt32BE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readInt32BE, 1 } },
          { "readInt32LE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readInt32LE, 1 } },
          { "readInt8"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readInt8, 1 } },
          { "readIntBE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readIntBE, 2 } },
          { "readIntLE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readIntLE, 2 } },
          { "readUInt16BE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readUInt16BE, 1 } },
          { "readUInt16LE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readUInt16LE, 1 } },
          { "readUInt32BE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readUInt32BE, 1 } },
          { "readUInt32LE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readUInt32LE, 1 } },
          { "readUInt8"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readUInt8, 1 } },
          { "readUIntBE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readUIntBE, 2 } },
          { "readUIntLE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_readUIntLE, 2 } },

          { "slice"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_slice, 2 } },
          { "subarray"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_slice, 2 } },
          { "swap16"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_swap16, 0 } },
          { "swap32"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_swap32, 0 } },
          { "swap64"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_swap64, 0 } },
          { "toJSON"_s, static_cast<unsigned>(JSC::PropertyAttribute::Builtin), NoIntrinsic, { HashTableValue::BuiltinGeneratorType, jsBufferPrototypeToJSONCodeGenerator, 1 } },
          { "toLocaleString"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_toString, 4 } },
          { "toString"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_toString, 4 } },
          { "ucs2Slice"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_utf16leSlice, 2 } },
          { "ucs2Write"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_utf16leWrite, 3 } },
          { "utf16leSlice"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_utf16leSlice, 2 } },
          { "utf16leWrite"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_utf16leWrite, 3 } },
          { "utf8Slice"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_utf8Slice, 2 } },
          { "utf8Write"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_utf8Write, 3 } },
          { "write"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), NoIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_write, 4 } },
          { "writeBigInt64BE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeBigInt64BE, 3 } },
          { "writeBigInt64LE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeBigInt64LE, 3 } },
          { "writeBigUInt64BE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeBigUInt64BE, 3 } },
          { "writeBigUInt64LE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeBigUInt64LE, 3 } },
          { "writeDouble"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeDoubleLE, 2 } },
          { "writeDoubleBE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeDoubleBE, 2 } },
          { "writeDoubleLE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeDoubleLE, 2 } },
          { "writeFloat"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeFloatLE, 2 } },
          { "writeFloatBE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeFloatBE, 2 } },
          { "writeFloatLE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeFloatLE, 2 } },
          { "writeInt16BE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeInt16BE, 2 } },
          { "writeInt16LE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeInt16LE, 2 } },
          { "writeInt32BE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeInt32BE, 2 } },
          { "writeInt32LE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeInt32LE, 2 } },
          { "writeInt8"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeInt8, 2 } },
          { "writeIntBE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeIntBE, 3 } },
          { "writeIntLE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeIntLE, 3 } },
          { "writeUInt16"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeUInt16LE, 2 } },
          { "writeUInt16BE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeUInt16BE, 2 } },
          { "writeUInt16LE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeUInt16LE, 2 } },
          { "writeUInt32"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeUInt32LE, 2 } },
          { "writeUInt32BE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeUInt32BE, 2 } },
          { "writeUInt32LE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeUInt32LE, 2 } },
          { "writeUInt8"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeUInt8, 2 } },
          { "writeUIntBE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeUIntBE, 3 } },
          { "writeUIntLE"_s, static_cast<unsigned>(JSC::PropertyAttribute::Function), JSC::BufferAccessorIntrinsic, { HashTableValue::NativeFunctionType, jsBufferPrototypeFunction_writeUIntLE, 3 } },
      };

// TODO: add this as a feature to the hash table generator mechanism above so that we can avoid all the unnecessary extra calls to `Identifier::fromString` and `this->getDirect`.
#define ALIAS(to, from)                                                                          \
    do {                                                                                         \
        auto original_ident = Identifier::fromString(vm, ASCIILiteral::fromLiteralUnsafe(from)); \
        auto original = this->getDirect(vm, original_ident);                                     \
        auto alias_ident = Identifier::fromString(vm, ASCIILiteral::fromLiteralUnsafe(to));      \
        this->putDirect(vm, alias_ident, original, PropertyAttribute::Builtin | 0);              \
    } while (false);

// The accessor descriptor JSC's DFG needs, derived from the same template arguments the host
// function is instantiated with so the two cannot disagree.
template<typename T, bool isLittleEndian, bool isWrite>
static void registerBufferAccessor(JSC::NativeFunction function)
{
    JSC::DFG::DataViewData data {};
    data.byteSize = sizeof(T);
    data.isSigned = std::is_signed_v<T> && !std::is_floating_point_v<T>;
    data.isFloatingPoint = std::is_floating_point_v<T>;
    data.isResizable = false;
    data.isLittleEndian = triState(isLittleEndian);
    JSC::registerBufferAccessor(JSC::toTagged(function), { data, isWrite });
}

// read(U)Int{LE,BE} / write(U)Int{LE,BE}: the width comes from the byteLength argument, so the JIT
// only inlines call sites whose byteLength is a constant 1, 2 or 4.
template<bool isSigned, bool isLittleEndian, bool isWrite>
static void registerBufferVarWidthAccessor(JSC::NativeFunction function)
{
    JSC::DFG::DataViewData data {};
    data.byteSize = 0;
    data.isSigned = isSigned;
    data.isFloatingPoint = false;
    data.isResizable = false;
    data.isLittleEndian = triState(isLittleEndian);
    JSC::registerBufferAccessor(JSC::toTagged(function), { data, isWrite, /* byteLengthFromArgument */ true });
}

// Process-global (the descriptor belongs to the function pointer): once, before the functions are
// reachable from JS.
static void registerBufferAccessorsWithJSC()
{
    static std::once_flag registered;
    std::call_once(registered, [] {
#define BUFFER_ACCESSOR(name, direction, byteCount, numberKind, endianness) \
    registerBufferAccessor<BufferAccessor##numberKind<byteCount>, BufferAccessorEndianness::endianness == BufferAccessorEndianness::Little, BufferAccessorDirection::direction == BufferAccessorDirection::Write>(jsBufferPrototypeFunction_##name);
#define BUFFER_ACCESSOR_ALIAS(alias, name)
#include "JSBufferAccessors.def"
#undef BUFFER_ACCESSOR
#undef BUFFER_ACCESSOR_ALIAS
        registerBufferVarWidthAccessor<true, true, false>(jsBufferPrototypeFunction_readIntLE);
        registerBufferVarWidthAccessor<true, false, false>(jsBufferPrototypeFunction_readIntBE);
        registerBufferVarWidthAccessor<false, true, false>(jsBufferPrototypeFunction_readUIntLE);
        registerBufferVarWidthAccessor<false, false, false>(jsBufferPrototypeFunction_readUIntBE);
        registerBufferVarWidthAccessor<true, true, true>(jsBufferPrototypeFunction_writeIntLE);
        registerBufferVarWidthAccessor<true, false, true>(jsBufferPrototypeFunction_writeIntBE);
        registerBufferVarWidthAccessor<false, true, true>(jsBufferPrototypeFunction_writeUIntLE);
        registerBufferVarWidthAccessor<false, false, true>(jsBufferPrototypeFunction_writeUIntBE);
    });
}

void JSBufferPrototype::finishCreation(VM& vm, JSC::JSGlobalObject* globalThis)
{
    Base::finishCreation(vm);
    Bun::putToStringTagWithoutTransition(vm, this, info());
    registerBufferAccessorsWithJSC();
    Bun::reifyStaticPropertyTable(vm, JSBuffer::info(), JSBufferPrototypeTableValues, *this);

    ALIAS("toLocaleString", "toString");

    ALIAS("readUintBE", "readUIntBE");
    ALIAS("readUintLE", "readUIntLE");
    ALIAS("readUint8", "readUInt8");
    ALIAS("readUint16BE", "readUInt16BE");
    ALIAS("readUint16LE", "readUInt16LE");
    ALIAS("readUint32BE", "readUInt32BE");
    ALIAS("readUint32LE", "readUInt32LE");
    ALIAS("readBigUint64BE", "readBigUInt64BE");
    ALIAS("readBigUint64LE", "readBigUInt64LE");

    ALIAS("writeUintBE", "writeUIntBE");
    ALIAS("writeUintLE", "writeUIntLE");
    ALIAS("writeUint8", "writeUInt8");
    ALIAS("writeUint16", "writeUInt16");
    ALIAS("writeUint16BE", "writeUInt16BE");
    ALIAS("writeUint16LE", "writeUInt16LE");
    ALIAS("writeUint32", "writeUInt32");
    ALIAS("writeUint32BE", "writeUInt32BE");
    ALIAS("writeUint32LE", "writeUInt32LE");
    ALIAS("writeBigUint64BE", "writeBigUInt64BE");
    ALIAS("writeBigUint64LE", "writeBigUInt64LE");

    this->putDirect(vm, Identifier::fromUid(vm.symbolRegistry().symbolForKey("nodejs.util.inspect.custom"_s)), this->getDirect(vm, Identifier::fromString(vm, "inspect"_s)), PropertyAttribute::Builtin | 0);
}
#undef ALIAS

const ClassInfo JSBufferPrototype::s_info = {
    // In Node.js, Object.prototype.toString.call(new Buffer(0)) returns "[object Uint8Array]".
    // We must use the same naming convention to match Node
    // Some packages (like MongoDB's official Node.js client) rely on this behavior.
    "Uint8Array"_s,
    &Base::s_info, nullptr, nullptr, CREATE_METHOD_TABLE(JSBufferPrototype)
};

/* Source for JSBuffer.lut.h
@begin jsBufferConstructorTable
    alloc           jsBufferConstructorFunction_alloc              Constructable|Function 1
    allocUnsafe     jsBufferConstructorFunction_allocUnsafe        Constructable|Function 1
    allocUnsafeSlow jsBufferConstructorFunction_allocUnsafeSlow    Constructable|Function 1
    byteLength      jsBufferConstructorFunction_byteLength         Function 2
    compare         jsBufferConstructorFunction_compare            Function 2
    concat          jsBufferConstructorFunction_concat             Function 2
    copyBytesFrom   jsBufferConstructorFunction_copyBytesFrom      Function 1
    from            JSBuiltin                                      Builtin|Function 1
    isBuffer        JSBuiltin                                      Builtin|Function 1
    isEncoding      jsBufferConstructorFunction_isEncoding         Function 1
@end
*/
#include "JSBuffer.lut.h"

const ClassInfo JSBufferConstructor::s_info = { "Buffer"_s, &Base::s_info, &jsBufferConstructorTable, nullptr, CREATE_METHOD_TABLE(JSBufferConstructor) };

void JSBufferConstructor::finishCreation(VM& vm, JSGlobalObject* globalObject, JSC::JSObject* prototype)
{
    Base::finishCreation(vm, 3, "Buffer"_s, PropertyAdditionMode::WithoutStructureTransition);
    putDirectWithoutTransition(vm, vm.propertyNames->prototype, prototype, PropertyAttribute::DontEnum | PropertyAttribute::DontDelete | PropertyAttribute::ReadOnly);
    prototype->putDirect(vm, vm.propertyNames->speciesSymbol, this, PropertyAttribute::DontDelete | PropertyAttribute::ReadOnly);
    putDirectWithoutTransition(vm, Identifier::fromString(vm, "poolSize"_s), jsNumber(8192));
}

JSC::Structure* createBufferStructure(JSC::VM& vm, JSC::JSGlobalObject* globalObject, JSC::JSValue prototype)
{
    return JSBuffer::createStructure(vm, globalObject, prototype);
}

JSC::JSObject* createBufferPrototype(JSC::VM& vm, JSC::JSGlobalObject* globalObject)
{
    return JSBufferPrototype::create(vm, globalObject, JSBufferPrototype::createStructure(vm, globalObject, globalObject->m_typedArrayUint8.prototype(globalObject)));
}

JSC::JSObject* createBufferConstructor(JSC::VM& vm, JSC::JSGlobalObject* globalObject, JSC::JSObject* bufferPrototype)
{
    return JSBufferConstructor::create(
        vm,
        globalObject,
        JSBufferConstructor::createStructure(vm, globalObject),
        bufferPrototype);
}

} // namespace WebCore

EncodedJSValue constructBufferFromArray(JSC::ThrowScope& throwScope, JSGlobalObject* lexicalGlobalObject, JSValue arrayValue)
{
    auto* globalObject = defaultGlobalObject(lexicalGlobalObject);

    // FIXME: Further optimization possible by calling copyFromInt32ShapeArray/copyFromDoubleShapeArray.
    if (JSArray* array = dynamicDowncast<JSArray>(arrayValue)) {
        if (isJSArray(array)) {
            size_t length = array->length();

            // Empty array case
            if (length == 0)
                RELEASE_AND_RETURN(throwScope, JSC::JSValue::encode(createEmptyBuffer(lexicalGlobalObject)));

            // Allocate uninitialized buffer
            auto* uint8Array = createUninitializedBuffer(lexicalGlobalObject, length);
            RETURN_IF_EXCEPTION(throwScope, {});
            if (!uint8Array) [[unlikely]] {
                throwOutOfMemoryError(lexicalGlobalObject, throwScope);
                return {};
            }

            // setFromArrayLike internally detects Int32Shape/DoubleShape and uses
            // copyFromInt32ShapeArray/copyFromDoubleShapeArray for bulk copy
            bool success = uint8Array->setFromArrayLike(lexicalGlobalObject, 0, array, 0, length);
            RETURN_IF_EXCEPTION(throwScope, {});
            if (!success)
                return {};
            RELEASE_AND_RETURN(throwScope, JSC::JSValue::encode(uint8Array));
        }
    }

    // Slow path: array-like objects, iterables
    auto* constructor = lexicalGlobalObject->m_typedArrayUint8.constructor(lexicalGlobalObject);
    MarkedArgumentBuffer argsBuffer;
    argsBuffer.append(arrayValue);
    JSValue target = globalObject->JSBufferConstructor();
    auto* object = JSC::construct(lexicalGlobalObject, constructor, target, argsBuffer, "Buffer failed to construct"_s);
    RETURN_IF_EXCEPTION(throwScope, {});
    RELEASE_AND_RETURN(throwScope, JSC::JSValue::encode(object));
}

bool JSBuffer__isBuffer(JSC::JSGlobalObject* lexicalGlobalObject, JSC::EncodedJSValue value)
{
    JSC::JSValue jsValue = JSC::JSValue::decode(value);
    if (!jsValue || !jsValue.isCell())
        return false;

    JSC::JSUint8Array* cell = dynamicDowncast<JSC::JSUint8Array>(jsValue.asCell());
    if (!cell)
        return false;

    JSValue prototype = cell->getPrototype(lexicalGlobalObject);
    return prototype.inherits<WebCore::JSBufferPrototype>();
}

extern "C" JSC::EncodedJSValue JSBuffer__bufferUninitialized(JSC::JSGlobalObject* globalObject, size_t length, uint8_t** bytes)
{
    auto scope = DECLARE_THROW_SCOPE(globalObject->vm());
    auto* buffer = WebCore::createUninitializedBuffer(globalObject, length);
    RETURN_IF_EXCEPTION(scope, {});
    *bytes = buffer->typedVector();
    return JSC::JSValue::encode(buffer);
}

static JSC::EncodedJSValue bufferOverBytes(JSC::JSGlobalObject* lexicalGlobalObject, RefPtr<JSC::ArrayBuffer>&& buffer, bool resizable, size_t byteOffset, std::optional<size_t> length)
{
    auto scope = DECLARE_THROW_SCOPE(lexicalGlobalObject->vm());
    auto* globalObject = defaultGlobalObject(lexicalGlobalObject);
    auto* structure = resizable ? globalObject->JSResizableOrGrowableSharedBufferSubclassStructure() : globalObject->JSBufferSubclassStructure();
    auto* uint8Array = JSC::JSUint8Array::create(lexicalGlobalObject, structure, WTF::move(buffer), byteOffset, length);
    RETURN_IF_EXCEPTION(scope, {});
    if (!uint8Array) [[unlikely]] {
        JSC::throwOutOfMemoryError(globalObject, scope);
        return {};
    }
    return JSC::JSValue::encode(uint8Array);
}

extern "C" JSC::EncodedJSValue JSBuffer__bufferOfArrayBuffer(JSC::JSGlobalObject* globalObject, JSC::EncodedJSValue arrayBuffer, size_t byteOffset, size_t length)
{
    auto* jsBuffer = uncheckedDowncast<JSC::JSArrayBuffer>(JSC::JSValue::decode(arrayBuffer).asCell());
    RefPtr<JSC::ArrayBuffer> buffer = jsBuffer->impl();
    std::optional<size_t> viewLength;
    if (length != std::numeric_limits<size_t>::max())
        viewLength = length;
    return bufferOverBytes(globalObject, WTF::move(buffer), jsBuffer->isResizableOrGrowableShared(), byteOffset, viewLength);
}

extern "C" JSC::EncodedJSValue JSBuffer__bufferOfView(JSC::JSGlobalObject* globalObject, JSC::EncodedJSValue value, size_t byteOffset, size_t length)
{
    auto scope = DECLARE_THROW_SCOPE(globalObject->vm());
    auto* view = uncheckedDowncast<JSC::JSArrayBufferView>(JSC::JSValue::decode(value).asCell());
    RefPtr<JSC::ArrayBuffer> buffer = view->possiblySharedBuffer();
    if (!buffer) [[unlikely]] {
        JSC::throwOutOfMemoryError(globalObject, scope);
        return {};
    }
    RELEASE_AND_RETURN(scope, bufferOverBytes(globalObject, WTF::move(buffer), view->isResizableOrGrowableShared(), byteOffset, length));
}

extern "C" JSC::EncodedJSValue JSBuffer__bufferOfArrayLike(JSC::JSGlobalObject* globalObject, JSC::EncodedJSValue value)
{
    auto scope = DECLARE_THROW_SCOPE(globalObject->vm());
    RELEASE_AND_RETURN(scope, constructBufferFromArray(scope, globalObject, JSC::JSValue::decode(value)));
}

extern "C" bool JSBuffer__isArray(JSC::JSGlobalObject* globalObject, JSC::EncodedJSValue value)
{
    auto scope = DECLARE_THROW_SCOPE(globalObject->vm());
    RELEASE_AND_RETURN(scope, JSC::isArray(globalObject, JSC::JSValue::decode(value)));
}

extern "C" JSC::EncodedJSValue JSBuffer__ownProperties(JSC::JSGlobalObject* globalObject, JSC::EncodedJSValue value, bool includeDontEnum)
{
    auto& vm = JSC::getVM(globalObject);
    auto scope = DECLARE_THROW_SCOPE(vm);
    auto* view = asObject(JSC::JSValue::decode(value));
    JSC::PropertyNameArrayBuilder names(vm, PropertyNameMode::StringsAndSymbols, PrivateSymbolMode::Exclude);
    if (view->hasNonReifiedStaticProperties()) [[unlikely]] {
        view->reifyAllStaticProperties(globalObject);
        RETURN_IF_EXCEPTION(scope, {});
    }
    view->getOwnNonIndexPropertyNames(globalObject, names, includeDontEnum ? DontEnumPropertiesMode::Include : DontEnumPropertiesMode::Exclude);
    RETURN_IF_EXCEPTION(scope, {});

    JSC::MarkedArgumentBuffer properties;
    for (auto name : names) {
        properties.append(JSC::jsString(vm, name.string()));
        properties.append(JSC::identifierToJSValue(vm, name));
    }
    if (properties.hasOverflowed()) [[unlikely]] {
        JSC::throwOutOfMemoryError(globalObject, scope);
        return {};
    }
    RELEASE_AND_RETURN(scope, JSC::JSValue::encode(JSC::constructArray(globalObject, static_cast<JSC::ArrayAllocationProfile*>(nullptr), properties)));
}

extern "C" JSC::EncodedJSValue JSBuffer__property(JSC::JSGlobalObject* globalObject, JSC::EncodedJSValue value, JSC::EncodedJSValue key)
{
    auto scope = DECLARE_THROW_SCOPE(globalObject->vm());
    auto name = JSC::JSValue::decode(key).toPropertyKey(globalObject);
    RETURN_IF_EXCEPTION(scope, {});
    RELEASE_AND_RETURN(scope, JSC::JSValue::encode(asObject(JSC::JSValue::decode(value))->get(globalObject, name)));
}

extern "C" double JSBuffer__inspectMaxBytes(JSC::JSGlobalObject* globalObject)
{
    return defaultGlobalObject(globalObject)->INSPECT_MAX_BYTES;
}
