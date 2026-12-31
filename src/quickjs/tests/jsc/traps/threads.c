/// Several runtimes, each on a thread of its own with its watchdog, and beside them threads that fire every kind of trap and ask for the end at any time. For the thread sanitizer.
#define main mainOfPrograms
#define beforeBirth countOfMain
#include "main.c"
#undef main
#undef beforeBirth
#include "ready.h"
/// main.c counts births for one thread.
void beforeBirth(VM *vm) { (void)vm; }
#include "Watchdog.h"

enum { numberOfRuntimes = 3, numberOfTroublemakers = 3, rounds = 60 };
typedef struct Place {
    pthread_mutex_t lock;
    JSRuntime *rt;
    JSContext *ctx;
    int stops, ends;
} Place;
static Place places[numberOfRuntimes];
static pthread_mutex_t birth = PTHREAD_MUTEX_INITIALIZER;
static _Atomic bool isOver;

static int always(JSContext *ctx, void *opaque)
{
    (void)ctx;
    return (*(int *)opaque)++ >= 1;
}
static void *runtime(void *opaque)
{
    static const char *const scripts[] = {
        "for(;;);", "function f(){return 1} for(;;)f()", "for(;;)try{throw 1}catch(e){}", "for(;;)[1,2].map(x=>x)", "function* g(){for(;;)yield 1} for(var x of g());", "function r(n){return r(n+1)} for(;;)try{r(0)}catch(e){}",
    };
    Place *place = opaque;
    for (int round = 0; round < rounds; round++) {
        if (round % 20 == 0) {
            pthread_mutex_lock(&birth);
            JSRuntime *rt = JS_NewRuntime();
            JSContext *ctx = newRealm(rt, kindOfRealm());
            pthread_mutex_unlock(&birth);
            Watchdog_setTimeLimit(VM_ensureWatchdog(rt), 2000000, NULL, NULL);
            pthread_mutex_lock(&place->lock);
            place->rt = rt;
            place->ctx = ctx;
            pthread_mutex_unlock(&place->lock);
        }
        int questions = 0;
        if (round & 1)
            JS_SetInterruptHandler(place->rt, always, &questions);
        else
            Watchdog_setTimeLimit(VM_watchdog(place->rt), 2000000, NULL, NULL);
        JS_SetMaxStackSize(place->rt, (size_t)(200 + round % 7) << 10);
        const char *script = scripts[round % 6];
        JSValue v = JS_Eval(place->ctx, script, strlen(script), "threads.js", JS_EVAL_TYPE_GLOBAL);
        CHECK(JS_IsException(v) && VM_hasPendingTerminationException(place->rt));
        JS_FreeValue(place->ctx, JS_GetException(place->ctx));
        JS_SetInterruptHandler(place->rt, NULL, NULL);
        place->stops++;
        if (round % 20 == 19) {
            pthread_mutex_lock(&place->lock);
            JSRuntime *rt = place->rt;
            place->rt = NULL;
            pthread_mutex_unlock(&place->lock);
            pthread_mutex_lock(&birth);
            JS_FreeContext(place->ctx);
            JS_FreeRuntime(rt);
            pthread_mutex_unlock(&birth);
            place->ends++;
        }
    }
    return NULL;
}
static void *troublemaker(void *opaque)
{
    uint32_t n = (uint32_t)(uintptr_t)opaque * 7919 + 1;
    while (!atomic_load(&isOver)) {
        n = n * 1664525 + 1013904223;
        Place *place = &places[(n >> 16) % numberOfRuntimes];
        pthread_mutex_lock(&place->lock);
        if (place->rt) {
            if (!(n >> 24 & 31))
                VM_notifyNeedTermination(place->rt, Termination_Requested);
            else if (n >> 24 & 1)
                Watchdog_askNow(place->rt);
            else
                VMTraps_fireTrap(place->rt, 1u << (n >> 26) % 5 & ~NeedTermination ? 1u << (n >> 26) % 5 & ~NeedTermination : NeedWatchdogCheck);
        }
        pthread_mutex_unlock(&place->lock);
        usleep(200);
    }
    return NULL;
}
int main(void)
{
    pthread_t runtimes[numberOfRuntimes], others[numberOfTroublemakers];
    Options_initialize();
    Options.useJIT = Options.useBaselineJIT = Options.useDFGJIT = Options.useFTLJIT = Options.useConcurrentJIT = false;
    for (int i = 0; i < numberOfRuntimes; i++)
        pthread_mutex_init(&places[i].lock, NULL);
    for (int i = 0; i < numberOfRuntimes; i++)
        pthread_create(&runtimes[i], NULL, runtime, &places[i]);
    for (intptr_t i = 0; i < numberOfTroublemakers; i++)
        pthread_create(&others[i], NULL, troublemaker, (void *)i);
    int stops = 0;
    for (int i = 0; i < numberOfRuntimes; i++) {
        pthread_join(runtimes[i], NULL);
        stops += places[i].stops;
    }
    atomic_store(&isOver, true);
    for (int i = 0; i < numberOfTroublemakers; i++)
        pthread_join(others[i], NULL);
    printf("%d stops\n", stops);
    return stops != numberOfRuntimes * rounds;
}
