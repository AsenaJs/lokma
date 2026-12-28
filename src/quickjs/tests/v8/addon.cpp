/// An addon for `checks.js`, which runs on Node and on the engine: the same functions, the same answers.
#include <node.h>
#include <node_object_wrap.h>

#include <cstring>

namespace own {

using namespace v8;

Local<String> text(Isolate* isolate, const char* value) {
  return String::NewFromUtf8(isolate, value).ToLocalChecked();
}

/// One value has one handle identity: in two handles, in a global, and read from another object.
void Identity(const FunctionCallbackInfo<Value>& info) {
  Isolate* isolate = info.GetIsolate();
  Local<Context> context = isolate->GetCurrentContext();
  Local<Object> holder = Object::New(isolate);
  holder->Set(context, 0, info[0]).FromJust();
  Local<Value> read = holder->Get(context, 0).ToLocalChecked();
  Global<Value> global(isolate, info[0]);
  bool same = read == info[0] && global == info[0] && !(read == info[1]);
  global.Reset();
  info.GetReturnValue().Set(same);
}

int alive = 0;

/// The usual way to give a C++ object to JavaScript: `node::ObjectWrap` holds it weakly.
class Counter : public node::ObjectWrap {
 public:
  explicit Counter(double value) : value_(value) { alive++; }
  ~Counter() override { alive--; }

  static void New(const FunctionCallbackInfo<Value>& info) {
    if (!info.IsConstructCall()) {
      info.GetIsolate()->ThrowException(Exception::TypeError(text(info.GetIsolate(), "Class constructor")));
      return;
    }
    auto* counter = new Counter(info[0]->IsNumber() ? info[0].As<Number>()->Value() : 0);
    counter->Wrap(info.This());
    info.GetReturnValue().Set(info.This());
  }

  static void Add(const FunctionCallbackInfo<Value>& info) {
    auto* counter = Unwrap<Counter>(info.This());
    counter->value_ += info[0].As<Number>()->Value();
    info.GetReturnValue().Set(counter->value_);
  }

  static void Hold(const FunctionCallbackInfo<Value>& info) { Unwrap<Counter>(info.This())->Ref(); }
  static void LetGo(const FunctionCallbackInfo<Value>& info) { Unwrap<Counter>(info.This())->Unref(); }

  static void GetValue(Local<Name>, const PropertyCallbackInfo<Value>& info) {
    info.GetReturnValue().Set(Unwrap<Counter>(info.HolderV2())->value_);
  }

  static void SetValue(Local<Name>, Local<Value> value, const PropertyCallbackInfo<void>& info) {
    Unwrap<Counter>(info.HolderV2())->value_ = value.As<Number>()->Value();
  }

 private:
  double value_;
};

void Alive(const FunctionCallbackInfo<Value>& info) { info.GetReturnValue().Set(alive); }

void Describe(const FunctionCallbackInfo<Value>& info) { info.GetReturnValue().Set(info.Data()); }

void Method(Local<FunctionTemplate> target, const char* name, FunctionCallback callback) {
  Isolate* isolate = Isolate::GetCurrent();
  target->PrototypeTemplate()->Set(text(isolate, name),
                                   FunctionTemplate::New(isolate, callback, text(isolate, name), Signature::New(isolate, target)));
}

/// A handle scope for each turn: the slots are used again.
void Scopes(const FunctionCallbackInfo<Value>& info) {
  Isolate* isolate = info.GetIsolate();
  Local<Context> context = isolate->GetCurrentContext();
  Local<Array> array = Array::New(isolate, 2);
  int before = HandleScope::NumberOfHandles(isolate);
  for (int i = 0; i < 200000; i++) {
    HandleScope scope(isolate);
    Local<Object> object = Object::New(isolate);
    object->Set(context, 0, Number::New(isolate, i + 0.5)).FromJust();
    Local<Object> again = Local<Object>::New(isolate, object);
    array->Set(context, i & 1, again).FromJust();
  }
  info.GetReturnValue().Set(HandleScope::NumberOfHandles(isolate) == before ? array.As<Value>() : Undefined(isolate).As<Value>());
}

/// Globals that are set again and again inside of one call, while a slot still names what was let go of.
void Churn(const FunctionCallbackInfo<Value>& info) {
  Isolate* isolate = info.GetIsolate();
  Local<Context> context = isolate->GetCurrentContext();
  Global<Object> global(isolate, info[0].As<Object>());
  Local<Object> first = global.Get(isolate);
  for (int i = 0; i < 10000; i++) {
    HandleScope scope(isolate);
    Local<Object> object = Object::New(isolate);
    object->Set(context, 0, Integer::New(isolate, i)).FromJust();
    global.Reset(isolate, object);
  }
  Local<Object> last = global.Get(isolate);
  global.Reset();
  Local<Value> both[] = {first->Get(context, text(isolate, "name")).ToLocalChecked(), last->Get(context, 0).ToLocalChecked()};
  info.GetReturnValue().Set(Array::New(isolate, both, 2));
}

struct Watched {
  Global<Object> handle;
  void* field;
};

int collected = 0;
int second_passes = 0;
bool saw_field = false;

void Weak(const FunctionCallbackInfo<Value>& info) {
  Isolate* isolate = info.GetIsolate();
  Local<ObjectTemplate> shape = ObjectTemplate::New(isolate);
  shape->SetInternalFieldCount(2);
  Local<Object> object = shape->NewInstance(isolate->GetCurrentContext()).ToLocalChecked();
  auto* watched = new Watched{Global<Object>(isolate, object), &collected};
  object->SetAlignedPointerInInternalField(1, watched->field, 0);
  watched->handle.SetWeak(
      watched,
      [](const WeakCallbackInfo<Watched>& weak) {
        collected++;
        weak.GetParameter()->handle.Reset();
        weak.SetSecondPassCallback([](const WeakCallbackInfo<Watched>& weak) {
          second_passes++;
          delete weak.GetParameter();
        });
      },
      WeakCallbackType::kParameter);
  auto* fields = new Global<Object>(isolate, object);
  fields->SetWeak(
      fields,
      [](const WeakCallbackInfo<Global<Object>>& weak) {
        saw_field = weak.GetInternalField(1) == &collected;
        weak.GetParameter()->Reset();
        delete weak.GetParameter();
      },
      WeakCallbackType::kInternalFields);
  info.GetReturnValue().Set(object);
}

void Collected(const FunctionCallbackInfo<Value>& info) {
  info.GetReturnValue().Set(collected == 1 && second_passes == collected && saw_field);
}

Global<Object>* kept = nullptr;

/// Makes the weak handle that `ReadWeak` reads, in a call of its own: when it ends, only `held` keeps the object.
void KeepWeak(const FunctionCallbackInfo<Value>& info) {
  Isolate* isolate = info.GetIsolate();
  Local<Context> context = isolate->GetCurrentContext();
  HandleScope scope(isolate);
  Local<Value> held = info[0].As<Object>()->Get(context, text(isolate, "held")).ToLocalChecked();
  kept = new Global<Object>(isolate, held.As<Object>());
  kept->SetWeak();
}

/// A weak handle that somebody reads keeps its object for the rest of the call.
void ReadWeak(const FunctionCallbackInfo<Value>& info) {
  Isolate* isolate = info.GetIsolate();
  Local<Context> context = isolate->GetCurrentContext();
  Local<Object> holder = info[0].As<Object>();
  Local<Object> object = kept->Get(isolate);
  Local<Value> name = object->Get(context, text(isolate, "name")).ToLocalChecked();
  holder->Set(context, text(isolate, "held"), Undefined(isolate)).FromJust();
  isolate->LowMemoryNotification();
  info.GetReturnValue().Set(object->Get(context, text(isolate, "name")).ToLocalChecked()->StrictEquals(name));
  delete kept;
  kept = nullptr;
}

/// Lets go of what `held` of the object is, in the middle of a call.
void Drop(const FunctionCallbackInfo<Value>& info) {
  Isolate* isolate = info.GetIsolate();
  info[0].As<Object>()->Set(isolate->GetCurrentContext(), text(isolate, "held"), Undefined(isolate)).FromJust();
}

/// The same as an accessor, for the object that has it.
void DropOnRead(Local<Name>, const PropertyCallbackInfo<Value>& info) {
  Isolate* isolate = info.GetIsolate();
  info.HolderV2()->Set(isolate->GetCurrentContext(), text(isolate, "held"), Undefined(isolate)).FromJust();
}

int weakened_twice = 0;

/// A plain `SetWeak()` and then one with a callback, which is the one that counts.
void WeakTwice(const FunctionCallbackInfo<Value>& info) {
  Isolate* isolate = info.GetIsolate();
  auto* handle = new Global<Object>(isolate, Object::New(isolate));
  handle->SetWeak();
  handle->SetWeak(
      handle,
      [](const WeakCallbackInfo<Global<Object>>& weak) {
        weakened_twice++;
        weak.GetParameter()->Reset();
        delete weak.GetParameter();
      },
      WeakCallbackType::kParameter);
}

void CollectedTwice(const FunctionCallbackInfo<Value>& info) { info.GetReturnValue().Set(weakened_twice); }

/// The bytes of a string as UTF-8. With a second argument, half a surrogate pair is replaced.
void Utf8(const FunctionCallbackInfo<Value>& info) {
  Isolate* isolate = info.GetIsolate();
  Local<Context> context = isolate->GetCurrentContext();
  char buffer[32];
  int flags = info.Length() > 1 ? String::WriteFlags::kReplaceInvalidUtf8 : String::WriteFlags::kNone;
  size_t written = info[0].As<String>()->WriteUtf8V2(isolate, buffer, sizeof(buffer), flags);
  Local<Array> bytes = Array::New(isolate, static_cast<int>(written));
  for (uint32_t i = 0; i < written; i++)
    bytes->Set(context, i, Integer::New(isolate, static_cast<uint8_t>(buffer[i]))).FromJust();
  info.GetReturnValue().Set(bytes);
}

/// What the interface says about a view, which its properties may contradict.
void ViewRange(const FunctionCallbackInfo<Value>& info) {
  Isolate* isolate = info.GetIsolate();
  Local<ArrayBufferView> view = info[0].As<ArrayBufferView>();
  Local<Value> parts[] = {Integer::New(isolate, static_cast<int>(view->ByteOffset())),
                          Integer::New(isolate, static_cast<int>(view->ByteLength())), view->Buffer()};
  info.GetReturnValue().Set(Array::New(isolate, parts, 3));
}

/// The return value may come from a global that is gone when the callback ends.
void ReturnGlobal(const FunctionCallbackInfo<Value>& info) {
  Isolate* isolate = info.GetIsolate();
  Local<Context> context = isolate->GetCurrentContext();
  Global<Value> global;
  {
    HandleScope scope(isolate);
    global.Reset(isolate, Object::New(isolate));
    global.Get(isolate).As<Object>()->Set(context, 0, text(isolate, "from a global")).FromJust();
  }
  info.GetReturnValue().Set(global);
  global.Reset();
  if (info[0]->IsFunction()) info[0].As<Function>()->Call(context, Undefined(isolate), 0, nullptr).ToLocalChecked();
}

void Caught(const FunctionCallbackInfo<Value>& info) {
  Isolate* isolate = info.GetIsolate();
  MaybeLocal<Value> result = info[0].As<Function>()->Call(isolate->GetCurrentContext(), Undefined(isolate), 0, nullptr);
  if (!result.IsEmpty()) info.GetReturnValue().Set(result.ToLocalChecked());
}

void Escaped(const FunctionCallbackInfo<Value>& info) {
  Isolate* isolate = info.GetIsolate();
  Local<Value> values[3];
  for (int i = 0; i < 3; i++) {
    EscapableHandleScope outer(isolate);
    Local<Value> inner_value;
    {
      EscapableHandleScope inner(isolate);
      Local<Object> object = Object::New(isolate);
      object->Set(isolate->GetCurrentContext(), 0, Number::New(isolate, i + 0.25)).FromJust();
      inner_value = inner.Escape(object);
    }
    for (int j = 0; j < 10; j++) Object::New(isolate);
    values[i] = i == 1 ? outer.Escape(Undefined(isolate).As<Value>()) : outer.Escape(inner_value);
  }
  info.GetReturnValue().Set(Array::New(isolate, values, 3));
}

void Arguments(const FunctionCallbackInfo<Value>& info) {
  Isolate* isolate = info.GetIsolate();
  Local<Context> context = isolate->GetCurrentContext();
  Local<Object> result = Object::New(isolate);
  result->Set(context, text(isolate, "length"), Integer::New(isolate, info.Length())).FromJust();
  result->Set(context, text(isolate, "last"), info[info.Length() - 1]).FromJust();
  result->Set(context, text(isolate, "missing"), info[info.Length()]).FromJust();
  result->Set(context, text(isolate, "isConstruct"), Boolean::New(isolate, info.IsConstructCall())).FromJust();
  result->Set(context, text(isolate, "newTarget"), info.NewTarget()).FromJust();
  info.GetReturnValue().Set(result);
}

int hooks = 0;

void AddOne(void* data) { *static_cast<int*>(data) += 1; }
void AddTen(void* data) { *static_cast<int*>(data) += 10; }
void AddHundred(void* data) { *static_cast<int*>(data) += 100; }

extern "C" __attribute__((visibility("default"))) int v8_test_hooks() { return hooks; }
extern "C" __attribute__((visibility("default"))) int v8_test_alive() { return alive; }

void Initialize(Local<Object> exports, Local<Value> module, Local<Context> context) {
  Isolate* isolate = Isolate::GetCurrent();
  NODE_SET_METHOD(exports, "identity", Identity);
  NODE_SET_METHOD(exports, "alive", Alive);
  NODE_SET_METHOD(exports, "scopes", Scopes);
  NODE_SET_METHOD(exports, "churn", Churn);
  NODE_SET_METHOD(exports, "weak", Weak);
  NODE_SET_METHOD(exports, "collected", Collected);
  NODE_SET_METHOD(exports, "keepWeak", KeepWeak);
  NODE_SET_METHOD(exports, "readWeak", ReadWeak);
  NODE_SET_METHOD(exports, "weakTwice", WeakTwice);
  NODE_SET_METHOD(exports, "collectedTwice", CollectedTwice);
  NODE_SET_METHOD(exports, "utf8", Utf8);
  NODE_SET_METHOD(exports, "viewRange", ViewRange);
  NODE_SET_METHOD(exports, "returnGlobal", ReturnGlobal);
  NODE_SET_METHOD(exports, "caught", Caught);
  NODE_SET_METHOD(exports, "escaped", Escaped);
  NODE_SET_METHOD(exports, "arguments", Arguments);

  Local<FunctionTemplate> counter = FunctionTemplate::New(isolate, Counter::New, Local<Value>(), Local<Signature>(), 1);
  counter->SetClassName(text(isolate, "Counter"));
  counter->InstanceTemplate()->SetInternalFieldCount(1);
  counter->InstanceTemplate()->SetNativeDataProperty(text(isolate, "value"), Counter::GetValue, Counter::SetValue);
  counter->Set(text(isolate, "kind"), text(isolate, "static"), ReadOnly);
  Method(counter, "add", Counter::Add);
  Method(counter, "hold", Counter::Hold);
  Method(counter, "letGo", Counter::LetGo);
  exports->Set(context, text(isolate, "Counter"), counter->GetFunction(context).ToLocalChecked()).FromJust();

  Local<FunctionTemplate> derived = FunctionTemplate::New(isolate, Counter::New);
  derived->SetClassName(text(isolate, "Derived"));
  derived->Inherit(counter);
  derived->InstanceTemplate()->SetInternalFieldCount(1);
  Method(derived, "describe", Describe);
  exports->Set(context, text(isolate, "Derived"), derived->GetFunction(context).ToLocalChecked()).FromJust();

  Local<ObjectTemplate> made = ObjectTemplate::New(isolate, derived);
  made->SetInternalFieldCount(1);
  made->Set(text(isolate, "own"), Integer::New(isolate, 7), static_cast<PropertyAttribute>(DontEnum | DontDelete));
  exports->Set(context, text(isolate, "made"), made->NewInstance(context).ToLocalChecked()).FromJust();

  Local<FunctionTemplate> plain =
      FunctionTemplate::New(isolate, Arguments, Local<Value>(), Local<Signature>(), 2, ConstructorBehavior::kThrow);
  exports->Set(context, text(isolate, "plain"), plain->GetFunction(context).ToLocalChecked()).FromJust();
  Local<FunctionTemplate> empty = FunctionTemplate::New(isolate);
  exports->Set(context, text(isolate, "Empty"), empty->GetFunction(context).ToLocalChecked()).FromJust();
  exports->Set(context, text(isolate, "drop"), FunctionTemplate::New(isolate, Drop)->GetFunction(context).ToLocalChecked()).FromJust();
  Local<ObjectTemplate> dropper = ObjectTemplate::New(isolate);
  dropper->SetNativeDataProperty(text(isolate, "dropped"), DropOnRead);
  exports->Set(context, text(isolate, "dropper"), dropper->NewInstance(context).ToLocalChecked()).FromJust();

  node::AddEnvironmentCleanupHook(isolate, AddOne, &hooks);
  node::AddEnvironmentCleanupHook(isolate, AddTen, &hooks);
  node::AddEnvironmentCleanupHook(isolate, AddHundred, &hooks);
  node::RemoveEnvironmentCleanupHook(isolate, AddHundred, &hooks);
}

NODE_MODULE_CONTEXT_AWARE(NODE_GYP_MODULE_NAME, Initialize)

}
