#include "code_block.h"
#include <assert.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

static void expectTrap(CodeBlock *block)
{
    pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        CodeBlock_baselineAlternative(block);
        _exit(0);
    }
    int status;
    pid_t waited = waitpid(child, &status, 0);
    assert(waited == child && WIFSIGNALED(status));
    assert(WTERMSIG(status) == SIGILL || WTERMSIG(status) == SIGTRAP);
}

int main(void)
{
    CodeBlock baseline = { 0 };
    assert(CodeBlock_baselineAlternative(&baseline) == &baseline);
    JITCode interpreter = { .jitType = JITType_InterpreterThunk };
    JITCode machine = { .jitType = JITType_BaselineJIT };
    CodeBlock other = { .jitCode = &interpreter };
    assert(CodeBlock_baselineAlternative(&other) == &other);
    baseline.jitCode = &machine;
    assert(CodeBlock_baselineAlternative(&baseline) == &baseline);

    JITCode dfg = { .jitType = JITType_DFGJIT };
    JITCode ftl = { .jitType = JITType_FTLJIT };
    CodeBlock mid = { .jitCode = &dfg, .alternative = &baseline };
    CodeBlock top = { .jitCode = &ftl, .alternative = &baseline };
    assert(CodeBlock_baselineAlternative(&mid) == &baseline);
    assert(CodeBlock_baselineAlternative(&top) == &baseline);
    top.alternative = &mid;
    expectTrap(&top);
    top.alternative = &baseline;
    mid.alternative = &top;
    expectTrap(&mid);
    mid.alternative = NULL;
    top.alternative = NULL;
    expectTrap(&mid);
    expectTrap(&top);
    JITCode host = { .jitType = JITType_HostCallThunk };
    CodeBlock thunk = { .jitCode = &host };
    expectTrap(&thunk);
    top.alternative = &thunk;
    expectTrap(&top);
    return 0;
}
