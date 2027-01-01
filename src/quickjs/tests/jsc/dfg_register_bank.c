#undef NDEBUG
#include "dfg_codegen.h"
#include <assert.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

static void spillOrder(void)
{
    DFGRegisterBank bank;
    const Reg regs[] = { regT4, regT3, regT2, regT1, regT0 };
    const DFGSpillOrder orders[] = { SpillOrderInteger, SpillOrderJS, SpillOrderConstant, SpillOrderCell, SpillOrderSpilled };
    DFGRegisterBank_init(&bank, regs, 5);
    VirtualRegister spill = 42;
    for (int i = 0; i < 5; i++) {
        assert(DFGRegisterBank_allocate(&bank, &spill) == regs[i]);
        assert(spill == InvalidVirtualRegister);
        DFGRegisterBank_retain(&bank, regs[i], -1 - i, orders[i]);
        DFGRegisterBank_unlock(&bank, regs[i]);
        assert(DFGRegisterBank_isInUse(&bank, regs[i]));
    }
    assert(DFGRegisterBank_tryAllocate(&bank) == InvalidReg);
    DFGRegisterBank_lock(&bank, regT2);
    assert(DFGRegisterBank_allocate(&bank, &spill) == regT0 && spill == -5);
    DFGRegisterBank_unlock(&bank, regT2);
    const int victims[] = { 2, 1, 3, 0 };
    for (int i = 0; i < 4; i++) {
        Reg r = DFGRegisterBank_allocate(&bank, &spill);
        assert(r == regs[victims[i]] && spill == -1 - victims[i]);
        assert(DFGRegisterBank_name(&bank, r) == InvalidVirtualRegister);
        assert(DFGRegisterBank_isLocked(&bank, r));
    }
    assert(DFGRegisterBank_lockedCount(&bank) == 5);
    assert(DFGRegisterBank_tryAllocate(&bank) == InvalidReg);
}

static void registerClasses(void)
{
    DFGRegisterBank gp, fp;
    DFGRegisterBank_init(&gp, (Reg[]){ regT0 }, 1);
    DFGRegisterBank_init(&fp, (Reg[]){ firstFPRIndex, firstFPRIndex + 7 }, 2);
    assert(DFGRegisterBank_tryAllocate(&gp) == regT0);
    DFGRegisterBank_retain(&gp, regT0, 0, SpillOrderInteger);
    DFGRegisterBank_unlock(&gp, regT0);
    Reg r = firstFPRIndex + 7;
    assert(DFGRegisterBank_allocateSpecific(&fp, r) == InvalidVirtualRegister);
    DFGRegisterBank_retain(&fp, r, -8, SpillOrderDouble);
    DFGRegisterBank_lock(&fp, r);
    assert(DFGRegisterBank_lockedCount(&fp) == 1);
    DFGRegisterBank_release(&fp, r);
    DFGRegisterBank_unlock(&fp, r);
    assert(DFGRegisterBank_isLocked(&fp, r));
    assert(DFGRegisterBank_tryAllocate(&fp) == firstFPRIndex);
    assert(DFGRegisterBank_tryAllocate(&fp) == InvalidReg);
    DFGRegisterBank_unlock(&fp, r);
    assert(!DFGRegisterBank_isInUse(&fp, r));
    assert(DFGRegisterBank_tryAllocate(&fp) == r);
    assert(DFGRegisterBank_allocateSpecific(&gp, regT0) == 0);
    assert(DFGRegisterBank_name(&gp, regT0) == InvalidVirtualRegister);
    assert(DFGRegisterBank_isLocked(&gp, regT0));
}

static void capacity(void)
{
    DFGRegisterBank bank;
    Reg regs[32];
    for (int i = 0; i < 32; i++)
        regs[i] = 63 - i;
    DFGRegisterBank_init(&bank, regs, 32);
    for (int i = 0; i < 32; i++)
        assert(DFGRegisterBank_tryAllocate(&bank) == regs[i]);
    assert(DFGRegisterBank_lockedCount(&bank) == 32);
    DFGRegisterBank_unlock(&bank, 63);
    assert(DFGRegisterBank_tryAllocate(&bank) == 63);
    DFGRegisterBank_init(&bank, NULL, 0);
    assert(!DFGRegisterBank_lockedCount(&bank));
    assert(DFGRegisterBank_tryAllocate(&bank) == InvalidReg);
}

static void invalidInput(void)
{
    for (int i = 0; i < 6; i++) {
        pid_t child = fork();
        assert(child >= 0);
        if (!child) {
            DFGRegisterBank bank;
            VirtualRegister spill;
            DFGRegisterBank_init(&bank, (Reg[]){ regT0 }, 1);
            switch (i) {
            case 0: DFGRegisterBank_init(&bank, (Reg[]){ regT0, regT0 }, 2); break;
            case 1: DFGRegisterBank_init(&bank, (Reg[]){ 64 }, 1); break;
            case 2: {
                Reg regs[33];
                for (Reg r = 0; r < 33; r++)
                    regs[r] = r;
                DFGRegisterBank_init(&bank, regs, 33);
                break;
            }
            case 3: DFGRegisterBank_unlock(&bank, regT0); break;
            case 4: DFGRegisterBank_lock(&bank, InvalidReg); break;
            case 5:
                DFGRegisterBank_lock(&bank, regT0);
                DFGRegisterBank_allocate(&bank, &spill);
                break;
            }
            _exit(0);
        }
        int status;
        assert(waitpid(child, &status, 0) == child);
        assert(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
    }
}

int main(void)
{
    spillOrder();
    registerClasses();
    capacity();
    invalidInput();
}
