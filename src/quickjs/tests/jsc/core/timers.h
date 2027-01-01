typedef struct MemoryTimer {
    struct MemoryTimer *next;
    int64_t due;
    JSValue callback;
} MemoryTimer;
static MemoryTimer *timers;

static int64_t Memory_now(void)
{
    struct timespec now;
    CHECK(!clock_gettime(CLOCK_MONOTONIC, &now));
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static JSValue Memory_setTimeout(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    int32_t delay = 0;
    if (!argc || !JS_IsFunction(ctx, argv[0]))
        return JS_ThrowTypeError(ctx, "expected a callback");
    if (argc > 1 && JS_ToInt32(ctx, &delay, argv[1]))
        return JS_EXCEPTION;
    MemoryTimer *timer = malloc(sizeof *timer);
    CHECK(timer);
    timer->callback = JS_DupValue(ctx, argv[0]);
    timer->due = Memory_now() + (delay > 0 ? delay : 0);
    MemoryTimer **at = &timers;
    while (*at && (*at)->due <= timer->due)
        at = &(*at)->next;
    timer->next = *at;
    *at = timer;
    return JS_UNDEFINED;
}

static int Memory_drain(JSContext *ctx, JSContext **other)
{
    for (;;) {
        int left;
        while ((left = JS_ExecutePendingJob(JS_GetRuntime(ctx), other)) > 0)
            ;
        if (left < 0 || !timers)
            return left;
        MemoryTimer *timer = timers;
        timers = timer->next;
        int64_t wait;
        while ((wait = timer->due - Memory_now()) > 0)
            CHECK(poll(NULL, 0, (int)wait) >= 0 || errno == EINTR);
        JSValue value = JS_Call(ctx, timer->callback, JS_UNDEFINED, 0, NULL);
        JS_FreeValue(ctx, timer->callback);
        free(timer);
        if (JS_IsException(value)) {
            *other = ctx;
            return -1;
        }
        JS_FreeValue(ctx, value);
    }
}
