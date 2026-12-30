#define P_COUNTS
#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static const char attack[] = {
#embed "plans/attack.js"
    , 0
};
static const char looks[] = {
#embed "jit/looks.js"
    , 0
};

#include "plans/same.h"

static void the_attack(void)
{
    same_with_plans("attack.js", attack, 0, 1, 0, true);
    same_with_plans("attack.js", attack, 0, 1, 4, true);
}
/// A build that collects at every allocation takes a small part of what is long.
#ifdef FORCE_GC_AT_MALLOC
#define ROUNDS "8"
#else
#define ROUNDS "120"
#endif

/// The world changes at random between the calls. Each function has a twin beside it that says `arguments` and so never gets a plan, and the script itself compares the two.
static void the_changing_world(void)
{
    static const char start[] = "globalThis.process = { argv: [0, 0, 7, " ROUNDS "], env: {} }; globalThis.console = { log: print };\n";
    char *source = malloc(sizeof(start) + sizeof(looks));
    strcpy(source, start);
    strcat(source, looks);
    same_with_plans("looks.js", source, 0, 1, 0, true);
    CHECK(strstr(printed[1].text, "every answer is still true") != NULL);
    free(source);
}

RUN_TESTS({ "the attack", the_attack }, { "the changing world", the_changing_world })
