#include "testing.h"
#include "jsc/dfg/DFGDoesGCCheck.h"
#include "options.h"
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static void testdfgchecks_encoding(void)
{
    DoesGCCheck initial = { .encoded = DoesGCCheck_initial() };
    CHECK(DoesGCCheck_expectDoesGC(initial) && DoesGCCheck_isSpecial(initial));
    CHECK(DoesGCCheck_special(initial) == DoesGCCheck_Uninitialized);
    for (unsigned flag = 0; flag < 2; flag++) {
        for (unsigned op = 0; op < DFG_NODE_TYPE_COUNT; op++) {
            DoesGCCheck c = { .encoded = DoesGCCheck_encodeNode(flag, UINT32_MAX, op) };
            CHECK(c.encoded == (UINT64_C(0xffffffff00000000) | (op << 2) | flag));
            CHECK(c.nodeIndex == UINT32_MAX && DoesGCCheck_nodeOp(c) == op);
            CHECK(!DoesGCCheck_isSpecial(c) && DoesGCCheck_expectDoesGC(c) == flag);
        }
        for (unsigned s = 0; s < DoesGCCheck_NumberOfSpecials; s++) {
            DoesGCCheck c = { .encoded = DoesGCCheck_encodeSpecial(flag, s) };
            CHECK(c.encoded == ((s << 2) | 2 | flag));
            CHECK(DoesGCCheck_isSpecial(c) && DoesGCCheck_special(c) == s);
            CHECK(DoesGCCheck_expectDoesGC(c) == flag);
        }
    }
}

static void testdfgchecks_failure(DFGGraph *g, DFGNode *exitNode, DoesGCCheck word, const char *message)
{
    FILE *output = tmpfile();
    CHECK(output);
    pid_t child = fork();
    CHECK(child >= 0);
    if (!child) {
        if (dup2(fileno(output), STDERR_FILENO) < 0)
            _exit(2);
        if (exitNode)
            DFG_validateMayExit(g, exitNode);
        else
            DoesGCCheck_verifyCanGC(word);
        _exit(0);
    }
    int status;
    CHECK(waitpid(child, &status, 0) == child);
    rewind(output);
    char text[512] = { 0 };
    size_t bytes = fread(text, 1, sizeof text - 1, output);
    fclose(output);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
    CHECK(bytes && strstr(text, message));
}

static void testdfgchecks_runtime(void *a, void *b)
{
    (void)a, (void)b;
    testdfgchecks_encoding();
    DFGGraph g = { .planStage = DFG_AfterFixup };
    DFGNode jump = { .op = DFG_Jump, .index = 37 };
    DFGNode call = { .op = DFG_Call, .index = 92, .flags = NodeHasVarArgs };
    DoesGCCheck quiet = { .encoded = DFG_doesGCWordFor(&g, &jump) };
    DoesGCCheck loud = { .encoded = DFG_doesGCWordFor(&g, &call) };
    CHECK(quiet.encoded == DoesGCCheck_encodeNode(false, 37, DFG_Jump));
    CHECK(loud.encoded == DoesGCCheck_encodeNode(true, 92, DFG_Call));
    Options.validateDoesGC = Options.validateDFGMayExit = Options.validateDFGClobberize = false;
    DoesGCCheck_verifyCanGC(quiet);
    DFG_validateMayExit(&g, &jump);
    CHECK(!DFG_clobbersTop(&g, &call));
    Options.validateDoesGC = Options.validateDFGMayExit = Options.validateDFGClobberize = true;
    DoesGCCheck_verifyCanGC(loud);
    DoesGCCheck_verifyCanGC((DoesGCCheck){ .encoded = DoesGCCheck_initial() });
    DFG_validateMayExit(&g, &call);
    DFG_validateMayExit(&g, NULL);
    CHECK(DFG_clobbersTop(&g, &call) && !DFG_clobbersTop(&g, &jump));
    DFGBasicBlock head = { 0 };
    CHECK(DFG_mayHaveEnteredVMAtHead(&g, &head));
    DFGNode branch = { .op = DFG_Branch };
    DFGBasicBlock first = { .nodes = { .data = (DFGNode *[]){ &jump }, .size = 1 } };
    DFGBasicBlock second = { .nodes = { .data = (DFGNode *[]){ &branch }, .size = 1 } };
    head.predecessors.data = (DFGBasicBlock *[]){ &first, &second };
    head.predecessors.size = 1;
    CHECK(!DFG_mayHaveEnteredVMAtHead(&g, &head));
    head.isOSRTarget = true;
    CHECK(DFG_mayHaveEnteredVMAtHead(&g, &head));
    head.isOSRTarget = false;
    head.isCatchEntrypoint = true;
    CHECK(DFG_mayHaveEnteredVMAtHead(&g, &head));
    head.isCatchEntrypoint = false;
    head.predecessors.size = 2;
    DFGNode condition = { .op = DFG_CompareStrictEq };
    branch.children.child[0] = DFGEdge_make(&condition, BooleanUse);
    CHECK(!DFG_mayHaveEnteredVMAtHead(&g, &head));
    branch.children.child[0] = DFGEdge_make(&call, BooleanUse);
    CHECK(DFG_mayHaveEnteredVMAtHead(&g, &head));
    branch.children.child[0] = DFG_NO_EDGE;
    CHECK(DFG_mayHaveEnteredVMAtHead(&g, &head));
    second.nodes.size = 0;
    CHECK(DFG_mayHaveEnteredVMAtHead(&g, &head));
    testdfgchecks_failure(&g, NULL, quiet, "D@37 Jump");
    testdfgchecks_failure(&g, NULL, (DoesGCCheck){ .encoded = DoesGCCheck_encodeSpecial(false, DoesGCCheck_FTLOSRExit) }, "FTL osr exit");
    testdfgchecks_failure(&g, &jump, quiet, "an exit is written for D@37 Jump");
}

static void testdfgchecks_register(void) { Test_add("runtimeChecks", testdfgchecks_runtime, NULL, NULL); }
int main(int argc, char **argv) { return Test_main(argc, argv, testdfgchecks_register); }
