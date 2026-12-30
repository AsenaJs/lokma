/// The part of `src/jsc/webcore/Event.rs` that the cases of `own.ts` reach. A function in `unreached.h` aborts.

#ifdef __APPLE__
#define UNREACHED(name) __asm__(".globl _" #name "\n.set _" #name ", _unreached");
#else
#define UNREACHED(name) __asm__(".globl " #name "\n.set " #name ", unreached");
#endif
#define UNREACHED_SIZE(name) const size_t name = 8;

__attribute__((used)) void unreached(void)
{
    abort();
}

#include "unreached.h"
UNREACHED(Bun__Bindgen__TargetClass__finalize)
UNREACHED(Bun__Bindgen__DerivedTargetClass__finalize)
UNREACHED_SIZE(Bun__Bindgen__DerivedTarget__structSize)

static int live_events;

LkValue Bun__Bindgen__EventClass__construct(JSContext *realm, LkValue prototype, LkValue type, ExternEventInit options)
{
    live_events++;
    LkValue event = Bun__Bindgen__Event__create(realm, prototype);
    *(bool *)bindgen_payload(event, &bindgen_class_Event) = options.bubbles;
    bindgen_set_field(event, FIELD(Event, 0), type);
    return event;
}

void Bun__Bindgen__EventClass__finalize(void *payload)
{
    live_events--;
}

static LkValue native_event_bubbles(JSContext *realm, LkCallFrame *frame)
{
    return lk_bool(*(bool *)bindgen_payload(frame->argv[0], &bindgen_class_Event));
}
