/// The thunks of the tiers, where JS_NewRuntime() has not made them already, and the realm: REALM=whole when all of its doors have a body.
static __attribute__((unused)) void readyJIT(JSRuntime *rt)
{
    static const VMExecutableMemory none;
    if (!memcmp(VM_executableMemory(rt), &none, sizeof none))
        VMExecutableMemory_initialize(VM_executableMemory(rt)), JITThunks_initialize(rt);
}
static const char *kindOfRealm(void) { return getenv("REALM") ? getenv("REALM") : "library"; }
