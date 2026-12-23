/// Compared with the headers of Node when it is compiled: the layouts and numbers that `glue/v8.h` repeats, and that the
/// types which C passes in registers are passed there by C++ too.
#include <node.h>
#include <v8-statistics.h>

#include <cstddef>
#include <type_traits>

using I = v8::internal::Internals;

struct Scope : v8::EscapableHandleScopeBase {};

static_assert(NODE_MODULE_VERSION == 147);
static_assert(I::kIsolateHandleScopeDataOffset == 560);
static_assert(I::kIsolateEmbedderDataOffset == 584);
static_assert(I::kNumIsolateDataSlots == 4);
static_assert(I::kIsolateRootsOffset == 688);
static_assert(I::kUndefinedValueRootIndex == 0 && I::kTheHoleValueRootIndex == 1 && I::kNullValueRootIndex == 2);
static_assert(I::kTrueValueRootIndex == 3 && I::kFalseValueRootIndex == 4 && I::kEmptyStringRootIndex == 5);
static_assert(I::kHeapObjectMapOffset == 0 && I::kMapInstanceTypeOffset == 12 && I::kOddballKindOffset == 40);
static_assert(I::kFirstNonstringType == 0x80 && I::kOddballType == 0x83);
static_assert(I::kUndefinedOddballKind == 4 && I::kNullOddballKind == 3);
static_assert(!I::CanHaveInternalField(0x80));
static_assert((0x7f & I::kStringRepresentationAndEncodingMask) != I::kExternalTwoByteRepresentationTag);
static_assert(I::kFrameTypeApiCallExit == 18 && I::kFrameTypeApiConstructExit == 19);
static_assert(I::kFrameTypeApiNamedAccessorExit == 20 && I::kFrameCPSlotCount == 0);
static_assert(I::kCallbackInfoDataOffset == 8 && I::kDontThrow == 0);
static_assert(I::kNodeClassIdOffset == 8 && I::kNodeFlagsOffset == 11);
static_assert(I::kNodeStateMask == 3 && I::kNodeStateIsWeakValue == 2);
static_assert(I::kNativeContextEmbedderDataOffset == 48 && I::kEmbedderDataArrayHeaderSize == 16);
static_assert(sizeof(v8::internal::HandleScopeData) == 24);
static_assert(sizeof(v8::HandleScope) == 24 && sizeof(Scope) == 32);
static_assert(sizeof(v8::TryCatch) == 48 && sizeof(v8::HeapStatistics) == 120);
static_assert(sizeof(v8::String::Utf8Value) == 16 && sizeof(v8::String::Value) == 16);
static_assert(sizeof(v8::ScriptOrigin) == 40);
static_assert(sizeof(v8::Maybe<void>) == 1 && sizeof(v8::Maybe<bool>) == 2 && sizeof(v8::Maybe<int64_t>) == 16);
static_assert(sizeof(v8::WeakCallbackInfo<void>) == 40);
static_assert(offsetof(node::node_module, nm_register_func) == 24 && offsetof(node::node_module, nm_priv) == 48);

template <typename T>
constexpr bool in_registers = std::is_trivially_copy_constructible_v<T> && std::is_trivially_destructible_v<T>;

static_assert(in_registers<v8::Local<v8::Value>> && in_registers<v8::MaybeLocal<v8::Value>>);
static_assert(in_registers<v8::Maybe<void>> && in_registers<v8::Maybe<bool>> && in_registers<v8::Maybe<uint32_t>>);
static_assert(in_registers<v8::Maybe<int64_t>> && in_registers<v8::Maybe<double>> && in_registers<node::async_context>);
