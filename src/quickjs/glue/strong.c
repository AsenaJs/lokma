static void strong_release(LkValue value)
{
    if (lk_thread_runtime)
        lk_release(lk_thread_runtime, value);
}

LkValue *Bun__StrongRef__new(JSContext *ctx, LkValue value)
{
    LkValue *slot = malloc(sizeof(*slot));
    if (!slot)
        abort();
    *slot = lk_peek(lk_dup(value));
    return slot;
}

void Bun__StrongRef__set(LkValue *slot, JSContext *ctx, LkValue value)
{
    LkValue previous = *slot;
    *slot = lk_peek(lk_dup(value));
    strong_release(previous);
}

LkValue Bun__StrongRef__get(LkValue *slot)
{
    return lk_own_runtime(lk_thread_runtime, lk_dup(*slot));
}

void Bun__StrongRef__delete(LkValue *slot)
{
    strong_release(*slot);
    free(slot);
}

void Bun__JSValue__protect(LkValue value)
{
    lk_dup(value);
}

void Bun__JSValue__unprotect(LkValue value)
{
    strong_release(value);
}
