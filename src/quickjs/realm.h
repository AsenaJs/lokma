#ifndef LOKMA_REALM_H
#define LOKMA_REALM_H

#include "lokma.h"

/// What other units use of `glue/vm.c`: the realm, the objects that it makes once, and properties that are made when
/// they are first read.

/// The calling convention of the functions that Rust exports with `#[bun_jsc::host_call]`.
#if defined(_WIN32) && defined(__x86_64__)
#define LK_JS_CALL __attribute__((sysv_abi))
#else
#define LK_JS_CALL
#endif

/// The objects that a realm makes once, at the first use, whatever the program does to `globalThis` afterwards.
typedef enum LkRealmObject {
    LK_REALM_BUN,
    LK_REALM_FILE,
    LK_REALM_CRYPTO,
    LK_REALM_NAVIGATOR,
    LK_REALM_PERFORMANCE,
    LK_REALM_PROCESS,
    LK_REALM_CONSOLE,
    LK_REALM_UTIL_INSPECT,
    LK_REALM_STYLIZE_WITH_COLOR,
    LK_REALM_STYLIZE_WITH_NO_COLOR,
    LK_REALM_OBJECT_COUNT,
} LkRealmObject;

/// The caller owns the value. `JS_EXCEPTION`: making it threw, the next use tries again.
JSValue lk_realm_object(JSContext *ctx, LkRealmObject object);

/// `ctx` if it is a realm of Bun, or else the one that the thread runs its program in: for a context of `node:vm`.
JSContext *lk_realm_default(JSContext *ctx);

/// `bun test --isolate` is done with the file of this realm. Its script does not run again, its jobs are dropped.
bool lk_realm_is_retired(JSContext *ctx);

/// The realm of a new `ShadowRealm` that script of `from` makes: one of Bun, or a context of `node:vm` if `from` is one.
/// The caller owns the reference. NULL with an exception.
JSContext *lk_realm_create_shadow(JSContext *from);

/// Whether `ctx` is the realm that a thread runs its program in: not one of a `ShadowRealm` or of `node:vm`.
bool lk_realm_is_main(JSContext *ctx);

/// Unit `language`. `globalThis.ShadowRealm` of this realm.
LkValue lk_shadow_realm_constructor(JSContext *ctx);
/// Unit `temporal`. `globalThis.Temporal` of this realm.
LkValue lk_temporal_object(JSContext *ctx);
struct IntlTemporal;
/// Reads an object of `Temporal` for `Intl` (`src/temporal/locale.rs`, `glue/intl_temporal.h`).
typedef uint8_t LkTemporalReader(LkValue value, struct IntlTemporal *out);
extern LkTemporalReader *_Atomic lk_temporal_reader;
/// Tells `Intl` that there can be objects of `Temporal` now. Whatever makes the first one calls it.
void lk_temporal_use(void);
/// Unit `temporal`. Gives `Date.prototype` of this realm its `toTemporalInstant`.
bool lk_temporal_define_date(JSContext *ctx);

/// Unit `intl_object`. `globalThis.Intl` of this realm.
LkValue lk_intl_object(JSContext *ctx);
/// Unit `vm`. Gives the global of `ctx` its `Intl`, made at the first read. False with an exception.
bool lk_intl_define(JSContext *ctx);

/// Notes that script of `from` has made `derived`, a context of `node:vm`: it is retired together with `from`.
void lk_realm_derive(JSContext *derived, JSContext *from);

/// Gives `ctx` the global array that the code of `bun test --coverage` counts in, if coverage is on. False with an
/// exception.
bool lk_coverage_define_counters(JSContext *ctx);

/// `bun -e` and `bun -p`: the value of the last statement of the entry point is kept.
bool lk_realm_is_for_eval(JSContext *ctx);

typedef enum LkLazyKind {
    LK_LAZY_VALUE,
    LK_LAZY_VALUE_OF_HOLDER,
    LK_LAZY_FUNCTION,
    LK_LAZY_OBJECT,
    LK_LAZY_BUILTIN_MODULE,
    LK_LAZY_BUILTIN_FUNCTION,
    LK_LAZY_UNNAMED_BUILTIN_FUNCTION,
    LK_LAZY_TEXT,
    LK_LAZY_LIVE,
    LK_LAZY_ACCESSOR,
} LkLazyKind;

/// A data property whose value is made at the first read. `LK_LAZY_LIVE` is one that asks `live.get` each time and
/// gives what is assigned to `live.set`. A failing function returns LK_EMPTY with the exception pending. The function of
/// `LK_LAZY_UNNAMED_BUILTIN_FUNCTION` has the empty string as its `name`.
///
/// `LK_LAZY_ACCESSOR` is a property that script sees as a getter and a setter. The two functions are made when one is
/// needed. They are called as any other: `this_value` is the receiver, which can be another object. Without
/// `accessor.set` the property has no setter. JS_PROP_WRITABLE has no meaning for it.
///
/// `flags` are JS_PROP_CONFIGURABLE, JS_PROP_WRITABLE, JS_PROP_ENUMERABLE. A `name` like `[Symbol.iterator]` is that
/// symbol.
typedef struct LkLazyProperty {
    const char *name;
    uint8_t kind;
    uint8_t flags;
    uint8_t length;
    union {
        LkValue (*value)(JSContext *ctx);
        LkValue (*value_of_holder)(JSContext *ctx, LkValue holder);
        LkHostFunction *function;
        LkRealmObject object;
        const char *text;
        struct {
            LkValue (LK_JS_CALL *get)(JSContext *ctx);
            LkValue (LK_JS_CALL *set)(JSContext *ctx, LkValue value);
        } live;
        struct {
            LkHostFunction *get;
            LkHostFunction *set;
        } accessor;
    };
} LkLazyProperty;

/// Adds the properties to `object`, an ordinary object or one that has lazy properties already, in place of those with
/// the same name. They are listed after its other properties. `properties` is constant data. Returns -1 on exception.
int lk_lazy_define(JSContext *ctx, JSValueConst object, const LkLazyProperty *properties, uint32_t count);

/// From now on `object`, which has lazy properties, lists those that were read in the order of the first read, then
/// the others in their order, which a listing counts as their read. It gets `tag` as `Symbol.toStringTag`, listed after
/// the names. Returns -1 on exception.
int lk_lazy_list_as_read(JSContext *ctx, JSValueConst object, const char *tag);

/// Whether `object`, which has lazy properties, has a LK_LAZY_ACCESSOR of that name. Makes nothing.
bool lk_lazy_is_accessor(JSContext *ctx, JSValueConst object, JSAtom name);

/// The realm that `bun test --isolate` does not replace, made at the first call. It has the globals of Bun.
JSContext *lk_realm_lasting(JSContext *ctx);

/// Whether `object` has a lazy property that a listing of it shows and whose value was not made yet. Makes nothing.
bool lk_lazy_has_waiting(JSContext *ctx, JSValueConst object);

#endif
