/// What of `interpreter/interpreter.c` touches no layout: one body for both cores. It asks for the rest through functions that each core has its own of.

static bool needs_backtrace(JSValue exc)
{
    return can_store_error_stack(exc) || can_add_backtrace(exc);
}
