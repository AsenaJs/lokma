/// Doors of 4.G23: how the host names native memory. Contract: `jsc/heap/ExtraMemory.h`. Today's core hears of it in glue/vm.c, which has the pace, and marks to find rings, not sizes: a mark
/// function has nothing to say.
#ifndef LOKMA_DOORS_MEMORY_TODAY_H
#define LOKMA_DOORS_MEMORY_TODAY_H
JS_DOOR void js_visit_extra(JSRuntime *rt, size_t bytes) { }
/// The body of an object of the host is memory of the runtime like any other here.
JS_DOOR void js_body_born(JSRuntime *rt, size_t bytes) { }
JS_DOOR void js_visit_body(JSRuntime *rt, size_t bytes) { }
/// A forgotten handle is closed with its last holder here.
JS_DOOR void js_handle_opened(JSRuntime *rt) { }
#endif
