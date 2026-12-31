/// Part 4.G25: what `core.c` and `glue/{json,property,vm,promise}.c` ask of the new core beside `borders/doors.h`.
#ifndef LOKMA_DOORS_HOST_G25_H
#define LOKMA_DOORS_HOST_G25_H
/// The jobs that wait: the contract is in `engine/doors_jobs_today.h`, the bodies in `host_jobs.c` (4.G25).
typedef struct JSWaitingJob {
    JSGlobalObject *ctx, *realm;
    JSJobFunc *func;
    int argc;
    const JSValue *argv;
    JSValue function, async_context;
    bool is_cleanup;
} JSWaitingJob;
struct list_head;
bool js_look_at_job(VM *vm, const void **at, JSWaitingJob *job), js_run_waiting_job(VM *vm);
void js_turn_is_over(VM *vm), js_drop_waiting_job(VM *vm), js_drop_jobs_of(VM *vm, const JSGlobalObject *ctx);
size_t js_count_cleanups(const VM *vm);
bool js_cleanup_put_off(VM *vm, struct list_head *later);
void js_cleanups_return(VM *vm, struct list_head *later), js_cleanups_drop(VM *vm, struct list_head *later);
JSPromiseStateEnum js_promise_state(JSValue promise);
JSValue js_promise_result(JSValue promise);
bool js_promise_is_handled(JSValue promise), js_promise_is_derived(JSValue promise), js_promise_claim(JSValue promise);
void js_promise_note_handled(JSValue promise, bool isHandled), js_promise_give_up(JSValue promise);
void js_promise_resolve_claimed(JSGlobalObject *ctx, JSValue promise, JSValue resolution);
JSGlobalObject *js_resolver_realm(JSGlobalObject *ctx, JSValue function);

/// For `glue/json.c`. A list, and names for an object that may have some of them already, from values that somebody else holds; false without memory, without an exception. Has the object indices?
JSValue js_new_list_of(JSGlobalObject *ctx, size_t count, const JSValue *values);
bool js_put_all(JSGlobalObject *ctx, JSObject *p, size_t count, const JSAtom *names, const JSValue *values);
bool js_has_indices(const JSObject *p);
/// Is it a property of the library that nobody has read yet?
bool js_is_unread_library(JSGlobalObject *ctx, JSObject *p, JSAtom name);

/// For `glue/property.c`: the contract is in `engine/doors_properties_today.h`.
uint32_t js_slot_count(const JSObject *p), js_own_walk_slot(const JSOwnWalk *walk, int at);
bool js_own_walk_is_whole(const JSObject *p);
bool js_slot_get(const JSObject *p, uint32_t slot, JSValue *value), js_slot_set(JSGlobalObject *ctx, JSObject *p, uint32_t slot, JSValue owned);
JSValue js_place_value(JSGlobalObject *ctx, JSObject *p, JSAtom name, JSPlace place);
bool js_shares_slots(const JSObject *p), js_may_share_slots(const JSObject *p);
void js_share_slots(JSGlobalObject *ctx, JSObject *p);
JSValue js_new_same(JSGlobalObject *ctx, const JSObject *like, const JSObject *values), js_new_same_and(JSGlobalObject *ctx, const JSObject *like, JSAtom name), js_new_with_room(JSGlobalObject *ctx, size_t count);
int js_put_direct(JSGlobalObject *ctx, JSValue object, JSAtom name, JSValue value, int flags);
void js_forget_own(JSGlobalObject *ctx, JSObject *p, JSAtom name);
uint32_t js_collection_size(const JSObject *p);

/// For `glue/vm.c` and `glue/node_vm.c`: the contract is in `engine/doors_realms_today.h`, the bodies in `host_realms.c`.
uintptr_t js_stack_top(const VM *vm);
bool js_is_collecting(const VM *vm);
size_t js_memory_capacity(const VM *vm);
static inline void js_keep_structures(VM *vm) { (void)vm; }
static inline bool js_keeps_weak_targets(void) { return true; }
void js_let_go_of_weak_targets(VM *vm);
/// `BUN_JSC_useGC=false`, for whoever measures: no collection begins by itself in this cycle.
void js_keep_garbage(VM *vm);
uint64_t js_collection_number(const VM *vm, bool onlyFull);
/// Lazy properties with `data` of the host behind them. js_late_data() is NULL once the value is made, and for any other property. A live one asks `get` each time and gives `set` what is assigned.
typedef JSValue JSLiveGet(JSGlobalObject *ctx, const void *data);
typedef bool JSLiveSet(JSGlobalObject *ctx, const void *data, JSValue value);
void js_define_late_with(JSGlobalObject *ctx, JSObject *p, JSAtom name, JSValue (*make)(JSGlobalObject *ctx, JSValue object, JSAtom name), const void *data, int flags);
void js_define_live(JSGlobalObject *ctx, JSObject *p, JSAtom name, JSLiveGet *get, JSLiveSet *set, const void *data, int flags);
const void *js_late_data(JSObject *p, JSAtom name);
struct JSFunctionDef;
struct JSParseState;
struct JSModuleDef;
JSValue js_global_put_front(JSGlobalObject *ctx, JSValue front);
bool js_answers_itself(const JSObject *p);
bool js_is_declaring(JSGlobalObject *ctx);
void js_module_take_out(JSGlobalObject *ctx, struct JSModuleDef *m);
#define js_module_visit(rt, m, mark) js_module_edge_mark(rt, m, mark)
static inline void js_module_drop(VM *vm, struct JSModuleDef *m) { (void)vm, (void)m; }
JSValue js_program_code(JSGlobalObject *ctx, JSValue program), js_program_for(JSGlobalObject *ctx, JSValue program);
void js_code_hang(JSGlobalObject *ctx, JSCode *code, JSValue value);
/// The value hangs on the executable of the whole program, so the functions inside need no room.
static inline bool js_def_reserve_host_value(struct JSParseState *parser, struct JSFunctionDef *function) { return (void)parser, (void)function, true; }
int js_def_sees_caller(JSGlobalObject *ctx, struct JSFunctionDef *function, JSCode *caller, int scope);
void js_put_direct_accessor(JSGlobalObject *ctx, JSObject *p, JSAtom name, JSValue getter, JSValue setter, int flags);
#endif
