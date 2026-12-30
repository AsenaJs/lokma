/// The parts of the interface that addons use beyond `test/v8`: a database driver in the way of better-sqlite3 needs the
/// first half, `nan` the rest. `wide.js` runs it on Node and on the engine.
#include <node.h>
#include <node_buffer.h>
#include <node_object_wrap.h>

#include <cstring>
#include <string>
#include <vector>

namespace wide {

using namespace v8;

Local<String> text(Isolate* isolate, const char* value) {
  return String::NewFromOneByte(isolate, reinterpret_cast<const uint8_t*>(value), NewStringType::kInternalized).ToLocalChecked();
}

#define ARGUMENTS                           \
  Isolate* isolate = info.GetIsolate();     \
  Local<Context> context = isolate->GetCurrentContext(); \
  (void)context

void Set(Local<Object> object, const char* name, Local<Value> value) {
  Isolate* isolate = Isolate::GetCurrent();
  object->Set(isolate->GetCurrentContext(), text(isolate, name), value).FromJust();
}

#define KIND(name) if (value->Is##name()) kinds += #name " "

/// The names of all kinds that a value is of.
void Kinds(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  Local<Value> value = info[0];
  std::string kinds;
  KIND(Undefined); KIND(Null); KIND(NullOrUndefined); KIND(True); KIND(False); KIND(Boolean); KIND(Number); KIND(Int32); KIND(Uint32);
  KIND(String); KIND(Symbol); KIND(Name); KIND(BigInt); KIND(Object); KIND(Function); KIND(Array); KIND(Date); KIND(RegExp);
  KIND(NativeError); KIND(Promise); KIND(Map); KIND(Set); KIND(WeakMap); KIND(WeakSet); KIND(WeakRef); KIND(MapIterator);
  KIND(SetIterator); KIND(Proxy); KIND(AsyncFunction); KIND(GeneratorFunction); KIND(GeneratorObject); KIND(ArgumentsObject);
  KIND(BigIntObject); KIND(BooleanObject); KIND(NumberObject); KIND(StringObject); KIND(SymbolObject); KIND(External);
  KIND(ArrayBuffer); KIND(SharedArrayBuffer); KIND(ArrayBufferView); KIND(TypedArray); KIND(DataView); KIND(Uint8Array);
  KIND(Uint8ClampedArray); KIND(Int8Array); KIND(Uint16Array); KIND(Int16Array); KIND(Uint32Array); KIND(Int32Array);
  KIND(Float32Array); KIND(Float64Array); KIND(BigInt64Array); KIND(BigUint64Array); KIND(ModuleNamespaceObject);
  info.GetReturnValue().Set(text(isolate, kinds.c_str()));
}

void Conversions(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  Local<Object> result = Object::New(isolate);
  Local<Value> value = info[0];
  Set(result, "boolean", Boolean::New(isolate, value->BooleanValue(isolate)));
  Set(result, "toBoolean", value->ToBoolean(isolate));
  Set(result, "typeOf", value->TypeOf(isolate));
  Maybe<double> number = value->NumberValue(context);
  if (number.IsNothing()) return;
  Set(result, "number", Number::New(isolate, number.FromJust()));
  Set(result, "toNumber", value->ToNumber(context).ToLocalChecked());
  Set(result, "integer", Number::New(isolate, static_cast<double>(value->IntegerValue(context).FromJust())));
  Set(result, "int32", Integer::New(isolate, value->Int32Value(context).FromJust()));
  Set(result, "uint32", value->ToUint32(context).ToLocalChecked());
  Local<Object> object;
  if (!value->ToObject(context).ToLocal(&object)) return;
  Set(result, "object", object);
  Set(result, "constructorName", object->GetConstructorName());
  Local<Uint32> index;
  Set(result, "isIndex", Boolean::New(isolate, value->ToArrayIndex(context).ToLocal(&index)));
  info.GetReturnValue().Set(result);
}

void Compare(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  bool equals;
  if (!info[0]->Equals(context, info[1]).To(&equals)) return;
  Local<Value> results[] = {
      Boolean::New(isolate, equals),
      Boolean::New(isolate, info[0]->StrictEquals(info[1])),
      Boolean::New(isolate, info[0]->SameValue(info[1])),
  };
  info.GetReturnValue().Set(Array::New(isolate, results, 3));
}

void BigInts(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  bool lossless = false;
  Local<Object> result = Object::New(isolate);
  Local<BigInt> big = info[0].As<BigInt>();
  Set(result, "int64", BigInt::New(isolate, big->Int64Value(&lossless)));
  Set(result, "int64Lossless", Boolean::New(isolate, lossless));
  Set(result, "uint64", BigInt::NewFromUnsigned(isolate, big->Uint64Value(&lossless)));
  Set(result, "uint64Lossless", Boolean::New(isolate, lossless));
  int sign = 0, count = big->WordCount();
  uint64_t words[8] = {};
  int room = 8;
  big->ToWordsArray(&sign, &room, words);
  Set(result, "words", Integer::New(isolate, count));
  Set(result, "again", BigInt::NewFromWords(context, sign, room, words).ToLocalChecked());
  info.GetReturnValue().Set(result);
}

/// Strings in and out, as a driver binds and reads text.
void Strings(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  Local<Object> result = Object::New(isolate);
  String::Utf8Value utf8(isolate, info[0]);
  String::Value utf16(isolate, info[0]);
  Set(result, "utf8", String::NewFromUtf8(isolate, *utf8 ? *utf8 : "null", NewStringType::kNormal).ToLocalChecked());
  Set(result, "bytes", Integer::New(isolate, static_cast<int>(utf8.length())));
  Set(result, "utf16", String::NewFromTwoByte(isolate, *utf16, NewStringType::kNormal, utf16.length()).ToLocalChecked());
  Set(result, "concat", String::Concat(isolate, text(isolate, "<"), info[0]->ToString(context).ToLocalChecked()));
  Set(result, "same", Boolean::New(isolate, info[0]->ToString(context).ToLocalChecked()->StringEquals(info[0]->ToString(context).ToLocalChecked())));
  Set(result, "empty", String::Empty(isolate));
  Set(result, "hash", Boolean::New(isolate, info[0]->ToString(context).ToLocalChecked()->GetIdentityHash() != 0));
  info.GetReturnValue().Set(result);
}

struct Bytes : String::ExternalOneByteStringResource {
  explicit Bytes(std::string value) : value_(std::move(value)) {}
  ~Bytes() override { freed++; }
  const char* data() const override { return value_.data(); }
  size_t length() const override { return value_.size(); }
  std::string value_;
  static int freed;
};
int Bytes::freed = 0;

struct Units : String::ExternalStringResource {
  ~Units() override { Bytes::freed++; }
  const uint16_t* data() const override { return units; }
  size_t length() const override { return 3; }
  uint16_t units[3] = {0x15f, 0x131, 0x11f};
};

void ExternalStrings(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  Local<String> one = String::NewExternalOneByte(isolate, new Bytes("one byte " + std::string(2000, 'x'))).ToLocalChecked();
  Local<String> two = String::NewExternalTwoByte(isolate, new Units).ToLocalChecked();
  Local<Value> strings[] = {
      one, two, Boolean::New(isolate, one->IsExternalOneByte() && !one->IsExternalTwoByte()),
      Boolean::New(isolate, !text(isolate, "own")->IsExternal()),
  };
  info.GetReturnValue().Set(Array::New(isolate, strings, 4));
}

void FreedStrings(const FunctionCallbackInfo<Value>& info) { info.GetReturnValue().Set(Bytes::freed); }

/// A row of a query: the columns are names that all rows share, the prototype is the usual one.
void Row(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  Local<Name> names[] = {text(isolate, "id"), text(isolate, "name"), text(isolate, "id"), text(isolate, "7")};
  Local<Value> values[] = {Integer::New(isolate, 1), text(isolate, "row"), Integer::New(isolate, 2), Null(isolate)};
  info.GetReturnValue().Set(Object::New(isolate, info[0], names, values, 4));
}

void Objects(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  Local<Object> object = info[0].As<Object>();
  Local<Object> result = Object::New(isolate);
  Local<String> key = text(isolate, "a");
  bool has;
  if (!object->Has(context, key).To(&has)) return;
  Set(result, "has", Boolean::New(isolate, has));
  Set(result, "hasIndex", Boolean::New(isolate, object->Has(context, 0u).FromJust()));
  Set(result, "hasOwn", Boolean::New(isolate, object->HasOwnProperty(context, key).FromJust()));
  Set(result, "hasOwnInherited", Boolean::New(isolate, object->HasOwnProperty(context, text(isolate, "toString")).FromJust()));
  Set(result, "hasReal", Boolean::New(isolate, object->HasRealNamedProperty(context, key).FromJust()));
  Set(result, "names", object->GetPropertyNames(context).ToLocalChecked());
  Set(result, "ownNames", object->GetOwnPropertyNames(context).ToLocalChecked());
  Set(result, "allNames", object->GetOwnPropertyNames(context, static_cast<PropertyFilter>(ALL_PROPERTIES), KeyConversionMode::kConvertToString).ToLocalChecked());
  Set(result, "attributes", Integer::New(isolate, object->GetPropertyAttributes(context, key).FromJust()));
  Set(result, "descriptor", object->GetOwnPropertyDescriptor(context, key).ToLocalChecked());
  Set(result, "deleted", Boolean::New(isolate, object->Delete(context, key).FromJust()));
  Set(result, "created", Boolean::New(isolate, object->CreateDataProperty(context, text(isolate, "made"), Integer::New(isolate, 1)).FromJust()));
  Set(result, "createdAt", Boolean::New(isolate, object->CreateDataProperty(context, 3, Integer::New(isolate, 3)).FromJust()));
  Local<Value> prototype = object->GetPrototypeV2();
  Local<Context> creation = object->GetCreationContext(isolate).ToLocalChecked();
  creation->Enter();
  Set(result, "isPlain", Boolean::New(isolate, prototype->StrictEquals(Object::New(isolate)->GetPrototypeV2())));
  creation->Exit();
  Set(result, "sameContext", Boolean::New(isolate, creation == context));
  Set(result, "clone", object->Clone(isolate));
  Set(result, "toString", object->ObjectProtoToString(context).ToLocalChecked());
  Set(result, "frozen", Boolean::New(isolate, object->SetIntegrityLevel(context, IntegrityLevel::kFrozen).FromJust()));
  Local<Object> other = Object::New(isolate);
  Set(result, "setPrototype", Boolean::New(isolate, other->SetPrototypeV2(context, object).FromJust()));
  Set(result, "inherited", other->Get(context, text(isolate, "made")).ToLocalChecked());
  Set(result, "callable", Boolean::New(isolate, object->IsCallable()));
  PropertyDescriptor descriptor(Integer::New(isolate, 5), false);
  descriptor.set_enumerable(true);
  Set(result, "defined", Boolean::New(isolate, other->DefineProperty(context, text(isolate, "five"), descriptor).FromJust()));
  Set(result, "other", other);
  info.GetReturnValue().Set(result);
}

void Privates(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  Local<Object> object = info[0].As<Object>();
  Local<Private> mine = Private::New(isolate, text(isolate, "mine"));
  Local<Private> shared = Private::ForApi(isolate, text(isolate, "shared"));
  bool before = object->HasPrivate(context, shared).FromJust();
  object->SetPrivate(context, mine, text(isolate, "secret")).FromJust();
  object->SetPrivate(context, Private::ForApi(isolate, text(isolate, "shared")), Integer::New(isolate, 6)).FromJust();
  Local<Value> results[] = {
      Boolean::New(isolate, before),
      object->GetPrivate(context, mine).ToLocalChecked(),
      object->GetPrivate(context, shared).ToLocalChecked(),
      Boolean::New(isolate, object->DeletePrivate(context, mine).FromJust()),
      object->GetPrivate(context, mine).ToLocalChecked(),
  };
  info.GetReturnValue().Set(Array::New(isolate, results, 5));
}

void Symbols(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  Local<Value> symbols[] = {
      Symbol::New(isolate, text(isolate, "made")), Symbol::For(isolate, text(isolate, "known")), Symbol::GetIterator(isolate),
      Symbol::GetToStringTag(isolate), Symbol::GetAsyncIterator(isolate), Symbol::New(isolate)->Description(isolate),
      Symbol::New(isolate, text(isolate, "told"))->Description(isolate),
      Boolean::New(isolate, Symbol::ForApi(isolate, text(isolate, "api")) == Symbol::ForApi(isolate, text(isolate, "api"))),
  };
  info.GetReturnValue().Set(Array::New(isolate, symbols, 8));
}

/// Runs a function and says what it threw, once caught, once thrown on.
void Try(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  Local<Object> result = Object::New(isolate);
  TryCatch tried(isolate);
  MaybeLocal<Value> returned = info[0].As<Function>()->Call(context, Null(isolate), 0, nullptr);
  Set(result, "caught", Boolean::New(isolate, tried.HasCaught()));
  Set(result, "terminated", Boolean::New(isolate, tried.HasTerminated()));
  Set(result, "canContinue", Boolean::New(isolate, tried.CanContinue()));
  if (!tried.HasCaught()) {
    Set(result, "returned", returned.ToLocalChecked());
  } else {
    Set(result, "exception", tried.Exception());
    Local<Message> message = tried.Message();
    if (!message.IsEmpty()) {
      Set(result, "message", message->Get());
      Set(result, "line", Integer::New(isolate, message->GetLineNumber(context).FromJust()));
      Local<Value> file = message->GetScriptResourceName();
      Set(result, "file", Boolean::New(isolate, file->IsString() && strstr(*String::Utf8Value(isolate, file), "wide.js")));
    }
    Local<Value> stack;
    Set(result, "hasStack", Boolean::New(isolate, tried.StackTrace(context).ToLocal(&stack) && stack->IsString()));
    if (info[1]->IsTrue()) {
      tried.ReThrow();
      return;
    }
    tried.Reset();
    Set(result, "afterReset", Boolean::New(isolate, tried.HasCaught()));
  }
  info.GetReturnValue().Set(result);
}

/// An error thrown and caught in native code alone, one inside of the other.
void TryNative(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  std::string log;
  {
    TryCatch outer(isolate);
    {
      TryCatch inner(isolate);
      isolate->ThrowException(Exception::RangeError(text(isolate, "inner")));
      log += inner.HasCaught() ? "inner " : "- ";
      log += outer.HasCaught() ? "outer " : "- ";
    }
    log += outer.HasCaught() ? "outer " : "- ";
    isolate->ThrowError("outer");
    log += *String::Utf8Value(isolate, outer.Exception());
  }
  info.GetReturnValue().Set(text(isolate, log.c_str()));
}

void Errors(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  Local<String> message = text(isolate, "message");
  Local<Object> options = Object::New(isolate);
  Set(options, "cause", Integer::New(isolate, 7));
  Local<Value> errors[] = {Exception::Error(message, options), Exception::TypeError(message), Exception::RangeError(message),
                           Exception::ReferenceError(message), Exception::SyntaxError(message)};
  info.GetReturnValue().Set(Array::New(isolate, errors, 5));
}

void Buffers(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  Local<Object> result = Object::New(isolate);
  Local<Object> copy = node::Buffer::Copy(isolate, "copied", 6).ToLocalChecked();
  Local<Object> blank = node::Buffer::New(isolate, 4).ToLocalChecked();
  memcpy(node::Buffer::Data(blank), "new!", 4);
  static char lent[] = "lent";
  static int released = 0;
  Local<Object> external = node::Buffer::New(isolate, lent, 4, [](char*, void* count) { ++*static_cast<int*>(count); }, &released).ToLocalChecked();
  Set(result, "copy", copy);
  Set(result, "taken", node::Buffer::New(isolate, strdup("taken"), 5).ToLocalChecked());
  Set(result, "blank", blank);
  Set(result, "external", external);
  Set(result, "text", node::Buffer::New(isolate, text(isolate, "6869"), node::HEX).ToLocalChecked());
  Set(result, "is", Boolean::New(isolate, node::Buffer::HasInstance(info[0]) && !node::Buffer::HasInstance(result)));
  Set(result, "length", Integer::New(isolate, static_cast<int>(node::Buffer::Length(info[0]))));
  Set(result, "first", Integer::New(isolate, node::Buffer::Data(info[0])[0]));
  info.GetReturnValue().Set(result);
}

void Encodings(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  static const uint16_t units[] = {0x15f, 'a'};
  char bytes[16] = {};
  Local<Object> result = Object::New(isolate);
  Set(result, "hex", node::TryEncode(isolate, "\x01\xff", 2, node::HEX).ToLocalChecked());
  Set(result, "latin1", node::Encode(isolate, "a\xe9", 2, node::LATIN1));
  Set(result, "units", node::Encode(isolate, units, 2));
  Set(result, "parsed", Integer::New(isolate, node::ParseEncoding(isolate, text(isolate, "UTF-16LE"), node::HEX)));
  Set(result, "unknown", Integer::New(isolate, node::ParseEncoding(isolate, text(isolate, "none"), node::HEX)));
  Set(result, "size", Integer::New(isolate, node::DecodeBytes(isolate, info[0], node::HEX)));
  Set(result, "written", Integer::New(isolate, node::DecodeWrite(isolate, bytes, 16, info[0], node::HEX)));
  Set(result, "bytes", text(isolate, bytes));
  Local<Value> errors[] = {node::ErrnoException(isolate, 2, "open", nullptr, "/none"), node::UVException(isolate, -2, "rename", nullptr, "/a", "/b"),
                           node::UVException(isolate, -13, "stat", "told")};
  Set(result, "errors", Array::New(isolate, errors, 3));
  info.GetReturnValue().Set(result);
}

void ArrayBuffers(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  Local<Object> result = Object::New(isolate);
  std::unique_ptr<BackingStore> owned = ArrayBuffer::NewBackingStore(isolate, 8);
  memset(owned->Data(), 1, owned->ByteLength());
  Local<ArrayBuffer> first = ArrayBuffer::New(isolate, std::move(owned));
  static int deleted = 0;
  static uint8_t memory[4] = {9, 8, 7, 6};
  std::shared_ptr<BackingStore> lent = ArrayBuffer::NewBackingStore(memory, sizeof memory, [](void*, size_t, void* count) { ++*static_cast<int*>(count); }, &deleted);
  Local<ArrayBuffer> second = ArrayBuffer::New(isolate, lent);
  Set(result, "first", Uint8Array::New(first, 2, 4));
  Set(result, "second", Uint8Array::New(second, 0, 4));
  Set(result, "length", Integer::New(isolate, static_cast<int>(second->ByteLength())));
  Set(result, "sameData", Boolean::New(isolate, second->Data() == memory));
  Local<Uint8Array> view = info[0].As<Uint8Array>();
  uint8_t copied[3] = {};
  Set(result, "copied", Integer::New(isolate, static_cast<int>(view->CopyContents(copied, sizeof copied))));
  Set(result, "third", Integer::New(isolate, copied[2]));
  Set(result, "hasBuffer", Boolean::New(isolate, view->Buffer()->ByteLength() == 4 && view->HasBuffer()));
  Set(result, "elements", Integer::New(isolate, static_cast<int>(info[1].As<TypedArray>()->Length())));
  Local<Value> views[] = {Int8Array::New(first, 0, 8), Uint8ClampedArray::New(first, 0, 8), Int16Array::New(first, 0, 4), Uint16Array::New(first, 0, 4),
                          Int32Array::New(first, 0, 2), Uint32Array::New(first, 0, 2), Float32Array::New(first, 0, 2), Float64Array::New(first, 0, 1),
                          BigInt64Array::New(first, 0, 1), BigUint64Array::New(first, 0, 1), DataView::New(first, 1, 2)};
  Set(result, "views", Array::New(isolate, views, 11));
  Local<ArrayBuffer> third = ArrayBuffer::New(isolate, 3);
  third->Detach(Local<Value>()).FromJust();
  Set(result, "detached", Boolean::New(isolate, third->WasDetached() && third->ByteLength() == 0));
  info.GetReturnValue().Set(result);
}

void Collections(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  Local<Map> map = Map::New(isolate);
  map->Set(context, text(isolate, "one"), Integer::New(isolate, 1)).ToLocalChecked();
  map->Set(context, text(isolate, "two"), Integer::New(isolate, 2)).ToLocalChecked();
  Local<v8::Set> set = v8::Set::New(isolate);
  set->Add(context, Integer::New(isolate, 5)).ToLocalChecked();
  set->Add(context, Integer::New(isolate, 5)).ToLocalChecked();
  Local<Value> results[] = {
      map, set, map->AsArray(), set->AsArray(), Number::New(isolate, static_cast<double>(map->Size())),
      Number::New(isolate, static_cast<double>(set->Size())), map->Get(context, text(isolate, "two")).ToLocalChecked(),
      Boolean::New(isolate, map->Has(context, text(isolate, "one")).FromJust()), Boolean::New(isolate, set->Has(context, Integer::New(isolate, 6)).FromJust()),
      Boolean::New(isolate, set->Delete(context, Integer::New(isolate, 5)).FromJust()),
  };
  map->Clear();
  info.GetReturnValue().Set(Array::New(isolate, results, 10));
}

void Promises(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  Local<Promise::Resolver> resolver = Promise::Resolver::New(context).ToLocalChecked();
  Local<Promise::Resolver> rejected = Promise::Resolver::New(context).ToLocalChecked();
  Local<Promise> promise = resolver->GetPromise();
  std::string states;
  states += std::to_string(promise->State());
  resolver->Resolve(context, text(isolate, "done")).FromJust();
  states += std::to_string(promise->State()) + (promise->HasHandler() ? "h" : "-");
  rejected->GetPromise()->MarkAsHandled();
  states += rejected->GetPromise()->HasHandler() ? "h" : "-";
  rejected->Reject(context, text(isolate, "no")).FromJust();
  states += std::to_string(rejected->GetPromise()->State());
  Local<Value> results[] = {text(isolate, states.c_str()), promise->Then(context, info[0].As<Function>()).ToLocalChecked(), promise->Result(),
                            rejected->GetPromise()->Catch(context, info[0].As<Function>()).ToLocalChecked()};
  info.GetReturnValue().Set(Array::New(isolate, results, 4));
}

void Scripts(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  ScriptOrigin origin(text(isolate, "made.js"), 0, 0);
  Local<Script> script;
  if (!Script::Compile(context, info[0].As<String>(), &origin).ToLocal(&script)) return;
  Local<Value> result;
  if (script->Run(context).ToLocal(&result)) info.GetReturnValue().Set(result);
}

void Origin(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  Local<Function> function = info[0].As<Function>();
  ScriptOrigin origin = function->GetScriptOrigin();
  Local<Value> results[] = {origin.ResourceName(), function->Call(context, Undefined(isolate), 0, nullptr).ToLocalChecked()};
  info.GetReturnValue().Set(Array::New(isolate, results, 2));
}

/// Objects that `new` makes: on macOS with arm64 clang goes on with the address that the constructor gives back.
void Made(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  auto characters = std::make_unique<String::Utf8Value>(isolate, info[0]);
  auto* descriptor = new PropertyDescriptor(info[0], true);
  descriptor->set_enumerable(true);
  Local<Object> object = Object::New(isolate);
  object->DefineProperty(context, text(isolate, "made"), *descriptor).FromJust();
  delete descriptor;
  Local<Value> results[] = {text(isolate, **characters), Integer::New(isolate, characters->length()), object};
  info.GetReturnValue().Set(Array::New(isolate, results, 3));
}

void Values(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  Local<Object> handler = Object::New(isolate);
  Set(handler, "get", Function::New(context, [](const FunctionCallbackInfo<Value>& info) { info.GetReturnValue().Set(info[1]); }).ToLocalChecked());
  Local<Date> date = Date::New(context, 86400000).ToLocalChecked().As<Date>();
  Local<RegExp> pattern = RegExp::New(context, text(isolate, "a+"), static_cast<RegExp::Flags>(RegExp::kGlobal | RegExp::kIgnoreCase)).ToLocalChecked();
  Local<Value> results[] = {
      date, Number::New(isolate, date->ValueOf()), pattern, pattern->GetSource(), Integer::New(isolate, pattern->GetFlags()),
      JSON::Parse(context, text(isolate, "{\"a\":[1,2]}")).ToLocalChecked(), JSON::Stringify(context, info[0]).ToLocalChecked(),
      NumberObject::New(isolate, 5), Number::New(isolate, NumberObject::New(isolate, 5).As<NumberObject>()->ValueOf()),
      BooleanObject::New(isolate, true), StringObject::New(isolate, text(isolate, "boxed")), SymbolObject::New(isolate, Symbol::GetIterator(isolate)),
      Function::New(context, [](const FunctionCallbackInfo<Value>& info) { info.GetReturnValue().Set(info.Data()); }, text(isolate, "data"), 3).ToLocalChecked(),
      Proxy::New(context, Object::New(isolate), handler).ToLocalChecked(),
  };
  info.GetReturnValue().Set(Array::New(isolate, results, 14));
}

void Isolates(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  isolate->SetData(0, &Bytes::freed);
  bool data = isolate->GetData(0) == &Bytes::freed;
  isolate->SetData(0, nullptr);
  HeapStatistics statistics;
  isolate->GetHeapStatistics(&statistics);
  int64_t before = isolate->AdjustAmountOfExternalAllocatedMemory(1000);
  int64_t after = isolate->AdjustAmountOfExternalAllocatedMemory(-1000);
  Local<Value> results[] = {
      Boolean::New(isolate, data), Boolean::New(isolate, statistics.used_heap_size() > 0 && statistics.total_heap_size() >= statistics.used_heap_size()),
      Boolean::New(isolate, before - after == 1000), Boolean::New(isolate, isolate->InContext()),
      Boolean::New(isolate, strlen(V8::GetVersion()) > 0), context->Global(),
  };
  info.GetReturnValue().Set(Array::New(isolate, results, 6));
}

/// `node::MakeCallback` by name and by function, from the event loop or not.
void Callbacks(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  Local<Object> object = info[0].As<Object>();
  Local<Value> arguments[] = {Integer::New(isolate, 1), Integer::New(isolate, 2)};
  Local<Value> results[] = {
      node::MakeCallback(isolate, object, "method", 2, arguments, {0, 0}).ToLocalChecked(),
      node::MakeCallback(isolate, object, text(isolate, "method"), 1, arguments, {0, 0}).ToLocalChecked(),
      node::MakeCallback(isolate, object, object->Get(context, text(isolate, "method")).ToLocalChecked().As<Function>(), 0, nullptr, {0, 0}).ToLocalChecked(),
  };
  info.GetReturnValue().Set(Array::New(isolate, results, 3));
}

std::string record;

void Recorded(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  info.GetReturnValue().Set(text(isolate, record.c_str()));
  record.clear();
}

void NoWords(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  Local<Value> results[] = {BigInt::NewFromWords(context, 0, 0, nullptr).ToLocalChecked(),
                            BigInt::NewFromWords(context, 1, 0, nullptr).ToLocalChecked()};
  info.GetReturnValue().Set(Array::New(isolate, results, 2));
}

void TooManyWords(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  static const uint64_t words[1] = {1};
  TryCatch tried(isolate);
  bool made = !BigInt::NewFromWords(context, 0, 1 << 30, words).IsEmpty();
  Local<Value> results[] = {Boolean::New(isolate, made), Boolean::New(isolate, tried.HasCaught()),
                            tried.HasCaught() ? tried.Exception() : Null(isolate).As<Value>()};
  tried.Reset();
  info.GetReturnValue().Set(Array::New(isolate, results, 3));
}

void WordsWhileThrown(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  static const uint64_t words[1] = {1};
  isolate->ThrowError("pending");
  record = BigInt::NewFromWords(context, 0, 1, words).IsEmpty() ? "empty" : "made";
}

void WordCount(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  int sign = -1, count = 0;
  info[0].As<BigInt>()->ToWordsArray(&sign, &count, nullptr);
  uint64_t word[1] = {0};
  int other = -1, room = 1;
  info[0].As<BigInt>()->ToWordsArray(&other, &room, word);
  Local<Value> results[] = {Integer::New(isolate, sign), Integer::New(isolate, count), Integer::New(isolate, other),
                            Integer::New(isolate, room), BigInt::NewFromUnsigned(isolate, word[0])};
  info.GetReturnValue().Set(Array::New(isolate, results, 5));
}

void Flags(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  info.GetReturnValue().Set(Integer::New(isolate, info[0].As<RegExp>()->GetFlags()));
}

void ProxyParts(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  Local<Value> results[] = {info[0].As<Proxy>()->GetTarget(), info[0].As<Proxy>()->GetHandler()};
  info.GetReturnValue().Set(Array::New(isolate, results, 2));
}

void Attributes(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  Maybe<PropertyAttribute> attributes = info[0].As<Object>()->GetPropertyAttributes(context, info[1]);
  if (attributes.IsNothing()) return;
  info.GetReturnValue().Set(static_cast<int>(attributes.FromJust()));
}

void Keys(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  Local<Array> keys;
  if (info[0].As<Object>()
          ->GetPropertyNames(context, KeyCollectionMode::kOwnOnly,
                             static_cast<PropertyFilter>(info[1].As<Int32>()->Value()),
                             info[2]->IsTrue() ? IndexFilter::kSkipIndices : IndexFilter::kIncludeIndices,
                             KeyConversionMode::kConvertToString)
          .ToLocal(&keys))
    info.GetReturnValue().Set(keys);
}

void MessageOf(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  TryCatch tried(isolate);
  if (info[0].As<Function>()->Call(context, Null(isolate), 0, nullptr).IsEmpty())
    info.GetReturnValue().Set(tried.Message()->Get());
}

void ThrownInACatcher(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  isolate->ThrowError("pending");
  TryCatch tried(isolate);
  isolate->ThrowError("second");
  record = tried.HasCaught() ? *String::Utf8Value(isolate, tried.Exception()) : "not caught";
}

void CatcherWhileThrown(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  if (info.Length())
    isolate->ThrowException(info[0]);
  else
    isolate->ThrowError("pending");
  TryCatch tried(isolate);
  record = tried.HasCaught() ? "caught" : "not caught";
  record += tried.Exception().IsEmpty() ? ", no exception" : ", an exception";
}

void StoreWhileThrown(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  static uint8_t memory[4] = {1, 2, 3, 4};
  isolate->ThrowError("pending");
  std::unique_ptr<BackingStore> store = ArrayBuffer::NewBackingStore(memory, sizeof memory, [](void*, size_t, void*) {}, nullptr);
  record = std::to_string(store->ByteLength());
}

void TooLargeBuffer(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  static char lent[4];
  static int released = 0;
  released = 0;
  TryCatch tried(isolate);
  bool made = !node::Buffer::New(isolate, lent, size_t(1) << 62, [](char*, void* count) { ++*static_cast<int*>(count); }, &released).IsEmpty();
  Local<Value> results[] = {Boolean::New(isolate, made), Boolean::New(isolate, tried.HasCaught()), Integer::New(isolate, released),
                            tried.HasCaught() ? tried.Exception() : Null(isolate).As<Value>()};
  tried.Reset();
  info.GetReturnValue().Set(Array::New(isolate, results, 4));
}

void Decode(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  node::encoding encoding = static_cast<node::encoding>(info[1].As<Int32>()->Value());
  Local<Array> results = Array::New(isolate);
  results->Set(context, 0, Integer::New(isolate, static_cast<int>(node::DecodeBytes(isolate, info[0], encoding)))).FromJust();
  if (info[2]->IsInt32()) {
    size_t room = info[2].As<Int32>()->Value();
    char bytes[16];
    memset(bytes, '.', sizeof bytes);
    ssize_t written = node::DecodeWrite(isolate, bytes, room, info[0], encoding);
    std::string shown;
    for (size_t i = 0; i < room + 2; i++) {
      char hex[3];
      snprintf(hex, sizeof hex, "%02x", static_cast<uint8_t>(bytes[i]));
      shown += hex;
    }
    results->Set(context, 1, Integer::New(isolate, static_cast<int>(written))).FromJust();
    results->Set(context, 2, text(isolate, shown.c_str())).FromJust();
  }
  info.GetReturnValue().Set(results);
}

void Source(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  info.GetReturnValue().Set(info[0].As<RegExp>()->GetSource());
}

void DetachWithStores(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  static uint8_t memory[4] = {9, 8, 7, 6};
  static uint8_t nothing[1];
  static int deleted = 0;
  auto count = [](void*, size_t, void*) { deleted++; };
  std::vector<Local<Value>> results;
  auto number = [&](size_t value) { results.push_back(Integer::New(isolate, static_cast<int>(value))); };
  auto truth = [&](bool value) { results.push_back(Boolean::New(isolate, value)); };
  auto bytes = [&](Local<ArrayBuffer> buffer) {
    std::string copy;
    for (size_t i = 0; i < buffer->ByteLength(); i++) copy += std::to_string(static_cast<uint8_t*>(buffer->Data())[i]);
    results.push_back(text(isolate, copy.c_str()));
  };

  std::shared_ptr<BackingStore> lent = ArrayBuffer::NewBackingStore(memory, sizeof memory, count, nullptr);
  Local<ArrayBuffer> first = ArrayBuffer::New(isolate, lent);
  first->Detach(Local<Value>()).FromJust();
  number(lent->ByteLength());
  truth(lent->Data() == memory);
  number(first->ByteLength());
  truth(first->WasDetached() && first->Data() == nullptr);
  number(first->GetBackingStore()->ByteLength());
  truth(first->GetBackingStore()->Data() == nullptr);
  Local<ArrayBuffer> second = ArrayBuffer::New(isolate, lent);
  truth(second->WasDetached() || second == first);
  truth(second->Data() == memory);
  bytes(second);
  first->Detach(Local<Value>()).FromJust();
  second->Detach(Local<Value>()).FromJust();
  number(lent->ByteLength());
  truth(second->WasDetached() && second->ByteLength() == 0);
  bytes(ArrayBuffer::New(isolate, lent));

  Local<ArrayBuffer> own = ArrayBuffer::New(isolate, 3);
  memset(own->Data(), 5, 3);
  std::shared_ptr<BackingStore> taken = own->GetBackingStore();
  void* before = taken->Data();
  own->Detach(Local<Value>()).FromJust();
  number(own->ByteLength());
  number(taken->ByteLength());
  truth(taken->Data() == before);
  bytes(ArrayBuffer::New(isolate, taken));

  std::shared_ptr<BackingStore> made = ArrayBuffer::NewBackingStore(isolate, 2);
  memset(made->Data(), 3, 2);
  ArrayBuffer::New(isolate, made)->Detach(Local<Value>()).FromJust();
  number(made->ByteLength());
  bytes(ArrayBuffer::New(isolate, made));

  std::shared_ptr<BackingStore> empty = ArrayBuffer::NewBackingStore(nothing, 0, count, nullptr);
  Local<ArrayBuffer> none = ArrayBuffer::New(isolate, empty);
  none->Detach(Local<Value>()).FromJust();
  truth(none->WasDetached());
  truth(empty->Data() == nothing);
  number(deleted);

  Local<ArrayBuffer> given = info[0].As<ArrayBuffer>();
  std::shared_ptr<BackingStore> store = given->GetBackingStore();
  given->Detach(Local<Value>()).FromJust();
  number(store->ByteLength());
  results.push_back(ArrayBuffer::New(isolate, store));
  info.GetReturnValue().Set(Array::New(isolate, results.data(), results.size()));
}

void CallByName(const FunctionCallbackInfo<Value>& info) {
  ARGUMENTS;
  Local<Object> object = info[0].As<Object>();
  TryCatch tried(isolate);
  MaybeLocal<Value> returned =
      info[2]->IsTrue() ? node::MakeCallback(isolate, object, *String::Utf8Value(isolate, info[1]), 0, nullptr, {0, 0})
                        : node::MakeCallback(isolate, object, info[1].As<String>(), 0, nullptr, {0, 0});
  Local<Value> value;
  bool made = returned.ToLocal(&value);
  Local<Value> results[] = {Boolean::New(isolate, made), made ? value : Null(isolate).As<Value>(),
                            Boolean::New(isolate, tried.HasCaught()),
                            tried.HasCaught() ? tried.Exception() : Null(isolate).As<Value>()};
  tried.Reset();
  info.GetReturnValue().Set(Array::New(isolate, results, 4));
}

}

NODE_MODULE_INIT() {
  using namespace wide;
  v8::Isolate* isolate = v8::Isolate::GetCurrent();
  const struct {
    const char* name;
    FunctionCallback callback;
  } functions[] = {{"kinds", Kinds}, {"conversions", Conversions}, {"compare", Compare}, {"bigints", BigInts}, {"strings", Strings},
                   {"externalStrings", ExternalStrings}, {"freedStrings", FreedStrings}, {"row", Row}, {"objects", Objects},
                   {"privates", Privates}, {"symbols", Symbols}, {"tryCall", Try}, {"tryNative", TryNative}, {"errors", Errors},
                   {"buffers", Buffers}, {"arrayBuffers", ArrayBuffers}, {"encodings", Encodings}, {"collections", Collections}, {"promises", Promises},
                   {"scripts", Scripts}, {"origin", Origin}, {"made", Made}, {"values", Values}, {"isolates", Isolates}, {"callbacks", Callbacks},
                   {"recorded", Recorded}, {"noWords", NoWords}, {"tooManyWords", TooManyWords}, {"wordsWhileThrown", WordsWhileThrown},
                   {"wordCount", WordCount}, {"flags", Flags}, {"proxyParts", ProxyParts}, {"attributes", Attributes}, {"keys", Keys},
                   {"messageOf", MessageOf}, {"catcherWhileThrown", CatcherWhileThrown}, {"thrownInACatcher", ThrownInACatcher}, {"storeWhileThrown", StoreWhileThrown},
                   {"tooLargeBuffer", TooLargeBuffer}, {"decode", Decode}, {"callByName", CallByName}, {"source", Source}, {"detachWithStores", DetachWithStores}};
  for (const auto& function : functions) NODE_SET_METHOD(exports, function.name, function.callback);
}
