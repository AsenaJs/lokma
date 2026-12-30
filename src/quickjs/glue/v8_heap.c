/// The C++ interface of V8 for addons: what an addon asks about the heap, and the interrupts.
///
/// Ports the rest of `V8Isolate.cpp`, `V8HeapProfiler.cpp`, `V8HeapObjectStatistics.cpp` and `V8TimeTicks.cpp` of
/// `src/jsc/bindings/v8/`.

#include "v8.h"
#include "promise.h"

size_t JSC__VM__runGC(JSRuntime *rt, bool sync);
bool Bun__Bindgen__DomContextNative__postTaskTo(uint32_t identifier, LkEventLoopTask *task);

/// `v8::kGCTypeMarkSweepCompact`: the engine has no other kind that an addon could tell apart.
#define V8_GC_FULL 4

typedef void V8CollectionCallback(V8Isolate *isolate, int type, int flags, void *data);

struct V8GcCallback {
    struct list_head link;
    V8CollectionCallback *callback;
    void *data;
    int types;
    bool is_after;
};

/// Frees what a callback removed while the callbacks ran, which until then was only marked by having none.
static void v8_gc_callbacks_sweep(V8Isolate *isolate)
{
    struct list_head *el, *next;
    list_for_each_safe(el, next, &isolate->gc_callbacks) {
        V8GcCallback *entry = list_entry(el, V8GcCallback, link);
        if (!entry->callback) {
            list_del(&entry->link);
            free(entry);
        }
    }
    if (list_empty(&isolate->gc_callbacks))
        lk_addon_collection_observer = NULL;
}

/// Before and after each collection that Bun starts. The engine tells nobody of the small ones that it does by itself.
///
/// A callback may add and remove callbacks, so no entry leaves the list before the round is over, and what is added is
/// behind `last`. A collection that a callback asks for is not told of.
static void v8_on_collection(JSRuntime *rt, bool is_done)
{
    V8Isolate *isolate = lk_runtime_of(rt)->states[LK_UNIT_V8].state;
    if (isolate->is_telling_of_collection)
        return;
    isolate->is_telling_of_collection = true;
    size_t mark = v8_open(isolate);
    const struct list_head *last = isolate->gc_callbacks.prev;
    struct list_head *el;
    list_for_each(el, &isolate->gc_callbacks) {
        const V8GcCallback *entry = list_entry(el, V8GcCallback, link);
        if (entry->callback && entry->is_after == is_done && entry->types & V8_GC_FULL)
            entry->callback(isolate, V8_GC_FULL, 0, entry->data);
        if (el == last)
            break;
    }
    v8_close(isolate, mark);
    isolate->is_telling_of_collection = false;
    v8_gc_callbacks_sweep(isolate);
}

static void v8_gc_callback_add(V8Isolate *isolate, V8CollectionCallback *callback, void *data, int types, bool is_after)
{
    V8GcCallback *entry = malloc(sizeof(*entry));
    if (!entry)
        abort();
    *entry = (V8GcCallback){ .callback = callback, .data = data, .types = types, .is_after = is_after };
    list_add_tail(&entry->link, &isolate->gc_callbacks);
    lk_addon_collection_observer = v8_on_collection;
}

static void v8_gc_callback_remove(V8Isolate *isolate, V8CollectionCallback *callback, void *data, bool is_after)
{
    struct list_head *el;
    list_for_each(el, &isolate->gc_callbacks) {
        V8GcCallback *entry = list_entry(el, V8GcCallback, link);
        if (entry->callback == callback && entry->data == data && entry->is_after == is_after) {
            entry->callback = NULL;
            break;
        }
    }
    if (!isolate->is_telling_of_collection)
        v8_gc_callbacks_sweep(isolate);
}

static void v8_gc_callbacks_free(V8Isolate *isolate)
{
    if (list_empty(&isolate->gc_callbacks))
        return;
    lk_addon_collection_observer = NULL;
    struct list_head *el, *next;
    list_for_each_safe(el, next, &isolate->gc_callbacks)
        free(list_entry(el, V8GcCallback, link));
    init_list_head(&isolate->gc_callbacks);
}

/// `v8::Isolate::AddGCPrologueCallback(void (*)(v8::Isolate*, v8::GCType, v8::GCCallbackFlags, void*), void*, v8::GCType)`.
V8_EXPORT void _ZN2v87Isolate21AddGCPrologueCallbackEPFvPS0_NS_6GCTypeENS_15GCCallbackFlagsEPvES4_S2_(V8Isolate *isolate,
    V8CollectionCallback *callback, void *data, int types)
{
    v8_gc_callback_add(isolate, callback, data, types, false);
}

/// `v8::Isolate::AddGCEpilogueCallback(void (*)(v8::Isolate*, v8::GCType, v8::GCCallbackFlags, void*), void*, v8::GCType)`.
V8_EXPORT void _ZN2v87Isolate21AddGCEpilogueCallbackEPFvPS0_NS_6GCTypeENS_15GCCallbackFlagsEPvES4_S2_(V8Isolate *isolate,
    V8CollectionCallback *callback, void *data, int types)
{
    v8_gc_callback_add(isolate, callback, data, types, true);
}

/// `v8::Isolate::RemoveGCPrologueCallback(void (*)(v8::Isolate*, v8::GCType, v8::GCCallbackFlags, void*), void*)`.
V8_EXPORT void _ZN2v87Isolate24RemoveGCPrologueCallbackEPFvPS0_NS_6GCTypeENS_15GCCallbackFlagsEPvES4_(V8Isolate *isolate,
    V8CollectionCallback *callback, void *data)
{
    v8_gc_callback_remove(isolate, callback, data, false);
}

/// `v8::Isolate::RemoveGCEpilogueCallback(void (*)(v8::Isolate*, v8::GCType, v8::GCCallbackFlags, void*), void*)`.
V8_EXPORT void _ZN2v87Isolate24RemoveGCEpilogueCallbackEPFvPS0_NS_6GCTypeENS_15GCCallbackFlagsEPvES4_(V8Isolate *isolate,
    V8CollectionCallback *callback, void *data)
{
    v8_gc_callback_remove(isolate, callback, data, true);
}

/// `v8::Isolate::AddNearHeapLimitCallback(unsigned long (*)(void*, unsigned long, unsigned long), void*)`. The heap has
/// no limit that it could come near to, so there is never a call.
V8_EXPORT void _ZN2v87Isolate24AddNearHeapLimitCallbackEPFmPvmmES1_(V8Isolate *isolate, void *callback, void *data)
{
}

/// `v8::Isolate::RemoveNearHeapLimitCallback(unsigned long (*)(void*, unsigned long, unsigned long), unsigned long)`.
V8_EXPORT void _ZN2v87Isolate27RemoveNearHeapLimitCallbackEPFmPvmmEm(V8Isolate *isolate, void *callback, size_t limit)
{
}

/// `v8::Isolate::AutomaticallyRestoreInitialHeapLimit(double)`: see `AddNearHeapLimitCallback`.
V8_EXPORT void _ZN2v87Isolate36AutomaticallyRestoreInitialHeapLimitEd(V8Isolate *isolate, double threshold)
{
}

/// `v8::Isolate::LowMemoryNotification()`.
V8_EXPORT void _ZN2v87Isolate21LowMemoryNotificationEv(V8Isolate *isolate)
{
    JSC__VM__runGC(isolate->runtime->rt, true);
}

/// `v8::Isolate::NumberOfTrackedHeapObjectTypes()`: V8 tracks none either without `--track-gc-object-stats`.
V8_EXPORT size_t _ZN2v87Isolate30NumberOfTrackedHeapObjectTypesEv(V8Isolate *isolate)
{
    return 0;
}

/// `v8::Isolate::GetHeapObjectStatisticsAtLastGC(v8::HeapObjectStatistics*, unsigned long)`: there is no type to ask for.
V8_EXPORT bool _ZN2v87Isolate31GetHeapObjectStatisticsAtLastGCEPNS_20HeapObjectStatisticsEm(V8Isolate *isolate, void *statistics,
    size_t type)
{
    return false;
}

/// `v8::HeapObjectStatistics`.
typedef struct V8ObjectStatistics {
    const char *type;
    const char *sub_type;
    size_t count;
    size_t size;
} V8ObjectStatistics;

/// `v8::HeapObjectStatistics::HeapObjectStatistics()`.
V8_EXPORT V8ObjectStatistics *_ZN2v820HeapObjectStatisticsC1Ev(V8ObjectStatistics *this)
{
    *this = (V8ObjectStatistics){ 0 };
    return this;
}

/// `v8::Isolate::GetContinuationPreservedEmbedderData()`, as in Bun.
V8_EXPORT V8Local _ZN2v87Isolate36GetContinuationPreservedEmbedderDataEv(V8Isolate *isolate)
{
    return v8_local(isolate, JS_UNDEFINED);
}

/// `v8::Isolate::GetHeapProfiler()`: one for each isolate, which it is known by.
V8_EXPORT V8Isolate *_ZN2v87Isolate15GetHeapProfilerEv(V8Isolate *isolate)
{
    return isolate;
}

/// `v8::HeapProfiler::StartSamplingHeapProfiler(unsigned long, int, v8::HeapProfiler::SamplingFlags)`: false if it
/// runs.
V8_EXPORT bool _ZN2v812HeapProfiler25StartSamplingHeapProfilerEmiNS0_13SamplingFlagsE(V8Isolate *profiler, uint64_t interval, int depth,
    int flags)
{
    bool was_running = profiler->samples_heap;
    profiler->samples_heap = true;
    return !was_running;
}

/// `v8::HeapProfiler::StopSamplingHeapProfiler()`.
V8_EXPORT void _ZN2v812HeapProfiler24StopSamplingHeapProfilerEv(V8Isolate *profiler)
{
    profiler->samples_heap = false;
}

/// `v8::HeapProfiler::GetAllocationProfile()`. The engine does not sample allocations. Null is what V8 gives without a
/// running profiler, so callers know it.
V8_EXPORT void *_ZN2v812HeapProfiler20GetAllocationProfileEv(V8Isolate *profiler)
{
    return NULL;
}

/// `v8::base::TimeTicks::Now()`: microseconds.
V8_EXPORT int64_t _ZN2v84base9TimeTicks3NowEv(void)
{
    return js__hrtime_ns() / 1000;
}

typedef struct V8Interrupt {
    V8Isolate *isolate;
    void (*callback)(V8Isolate *isolate, void *data);
    void *data;
} V8Interrupt;

static void v8_interrupt_run(JSContext *ctx, void *opaque)
{
    V8Interrupt request = *(V8Interrupt *)opaque;
    size_t mark = v8_open(request.isolate);
    request.callback(request.isolate, request.data);
    v8_close(request.isolate, mark);
}

/// `v8::Isolate::RequestInterrupt(void (*)(v8::Isolate*, void*), void*)`, from any thread. It runs with the next turn of
/// the event loop, and never if there is none any more.
V8_EXPORT void _ZN2v87Isolate16RequestInterruptEPFvPS0_PvES2_(V8Isolate *isolate, void (*callback)(V8Isolate *, void *), void *data)
{
    V8Interrupt *request = malloc(sizeof(*request));
    if (!request)
        abort();
    *request = (V8Interrupt){ isolate, callback, data };
    Bun__Bindgen__DomContextNative__postTaskTo(isolate->event_loop, lk_event_loop_task_create(v8_interrupt_run, free, request));
}
