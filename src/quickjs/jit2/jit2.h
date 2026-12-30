/// The second compiler. It compiles the listing of a function that has run often in the first JIT as a whole: docs/JIT2.md of the project says how and why.
///
/// back.h, registers.h, write.h and the writer of the processor, x64.h or arm64.h, turn simple operations into machine code and know nothing of
/// JavaScript. build.h makes these operations out of a listing. run.h has what the code calls and what calls it, names.h the same for texts that grow and for the names of an object.
///
/// The parts that compile are built for size: they run once for each compile. run.h and names.h run all the time and are built like the rest of the engine.
#if J2_IS_BUILT
#pragma clang attribute push(__attribute__((minsize)), apply_to = function)
#include "back.h"
#if defined(__aarch64__) || defined(B2_SIMULATES)
#include "arm64.h"
#else
#include "x64.h"
#endif
#pragma clang attribute pop
#include "run.h"
#include "names.h"
#include "answers.h"
#pragma clang attribute push(__attribute__((minsize)), apply_to = function)
#include "build.h"
#include "operations.h"
#include "compile.h"
#pragma clang attribute pop
#else
static void j2_forget_names(JSRuntime *rt) {}
static void j2_free_walks(JSRuntime *rt) {}
static void j2_forget(JSRuntime *rt, T2Code *code, bool only_prototypes) {}
static no_inline JSValue j2_call(JSContext *caller_ctx, JSObject *p, JSValueConst this_obj, JSValueConst new_target, int argc, JSValue *argv, int flags, bool moves) { return JS_UNDEFINED; }
static void j2_judge(T2Code *code) {}
#ifdef LOKMA_PLANS
static void j2_choose_entry(T2Code *code) {}
#endif
static void j2_looks_no_more(T2Code *code) {}
static void *j2_entry_in_c(void) { return NULL; }
static void j2_free_past(JSRuntime *rt, T2Code *code) {}
static void j2_close(JSRuntime *rt) {}
static void j2_mark_kept(JSRuntime *rt, JSContext *ctx, JS_MarkFunc *mark_func) {}
static void j2_free_kept(JSContext *ctx) {}
static void j2_read_log(void) {}
static bool j2_wants_round(JSContext *ctx, JSStackFrame *sf, const uint8_t *pc) { return false; }
static bool j2_begins_round(JSRuntime *rt, const JSStackFrame *sf) { return false; }
static void j2_asks_loop(JSContext *ctx, const JSStackFrame *sf) {}
static no_inline JSValue j2_go_round(JSStackFrame *sf, bool borrowed) { return JS_UNDEFINED; }
#ifdef J2_ASKS
static void j2_ask_freed(JSRuntime *rt, void *ptr, size_t size) {}
#endif
#ifdef J2_TALLY
static const char *j2_say_frames(const JSStackFrame *sf) { return ""; }
#endif
#endif
