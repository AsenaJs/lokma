#undef NDEBUG
#include "ValueRecovery.h"
#include <assert.h>

#ifdef TEST_FRAME_RECOVERY
#include "CallFrameShuffler.h"

static void frameRecovery(void)
{
    Arena arena;
    Arena_begin(&arena);
    CallFrameShuffleData data;
    CallFrameShuffleData_init(&data);
    assert(!ValueRecovery_isSet(data.callee));
    for (Reg reg = 0; reg < 64; reg++)
        assert(!ValueRecovery_isSet(data.registers[reg]));
    data = CallFrameShuffleData_createForBaselineOrLLIntTailCall(&arena, 5, 20, 3, regT0);
    assert(data.numArgs == 5 && data.numPassedArgs == 5 && data.numParameters == 3 && data.numLocals == 18);
    assert(ValueRecovery_isInGPR(data.callee) && data.callee.source.gpr == regT0);
    for (unsigned i = 0; i < data.numArgs; i++) {
        assert(data.args[i].technique == DisplacedInJSStack);
        assert(data.args[i].source.virtualReg == CallFrame_thisArgumentOffset + (int32_t)i - 20);
    }
    const RegisterAtOffsetList *saved = RegisterAtOffsetList_llintBaselineCalleeSaveRegisters();
    RegisterSet vm = RegisterSet_vmCalleeSaveRegisters();
    for (Reg reg = 0; reg < 64; reg++) {
        ValueRecovery r = data.registers[reg];
        assert(ValueRecovery_isSet(r) == RegisterSet_contains(vm, reg));
        if (!ValueRecovery_isSet(r))
            continue;
        const RegisterAtOffset *entry = RegisterAtOffsetList_find(saved, reg);
        if (entry)
            assert(r.technique == DisplacedInJSStack && r.source.virtualReg == entry->offset / 8);
        else if (reg < firstFPRIndex)
            assert(r.technique == InGPR && r.source.gpr == reg);
        else
            assert(r.technique == InFPR && r.source.fpr == reg);
    }
    Arena_end(&arena);
}
#endif

static void classify(ValueRecovery r, ValueRecoveryTechnique technique, DataFormat format)
{
    assert(r.technique == technique && ValueRecovery_dataFormat(r) == format);
    assert(ValueRecovery_isSet(r) == (technique != DontKnow));
    assert(ValueRecovery_isConstant(r) == (technique == ValueRecovery_Constant));
    assert(ValueRecovery_isInGPR(r) == (technique <= UnboxedCellInGPR));
    assert(ValueRecovery_isInFPR(r) == (technique == InFPR || technique == UnboxedDoubleInFPR));
    assert(ValueRecovery_isInRegisters(r) == (technique <= UnboxedDoubleInFPR));
    assert(ValueRecovery_isInJSStack(r) == (technique >= DisplacedInJSStack && technique <= BooleanDisplacedInJSStack));
}

int main(void)
{
    classify(ValueRecovery_none(), DontKnow, DataFormatNone);
    classify((ValueRecovery){ .technique = DirectArgumentsThatWereNotCreated }, DirectArgumentsThatWereNotCreated, DataFormatNone);
    classify((ValueRecovery){ .technique = ClonedArgumentsThatWereNotCreated }, ClonedArgumentsThatWereNotCreated, DataFormatNone);
    const JSValue values[] = { 0, UINT64_MAX, UINT64_C(0x7ff8000000000042) };
    for (unsigned i = 0; i < sizeof values / sizeof values[0]; i++) {
        ValueRecovery r = ValueRecovery_constant(values[i]);
        classify(r, ValueRecovery_Constant, DataFormatJS);
        assert(r.source.constant == values[i]);
    }
    const struct {
        DataFormat input, output;
        ValueRecoveryTechnique stack, reg;
    } cases[] = {
        { DataFormatInt32, DataFormatInt32, Int32DisplacedInJSStack, UnboxedInt32InGPR },
        { DataFormatInt52, DataFormatInt52, Int52DisplacedInJSStack, UnboxedInt52InGPR },
        { DataFormatStrictInt52, DataFormatStrictInt52, StrictInt52DisplacedInJSStack, UnboxedStrictInt52InGPR },
        { DataFormatCell, DataFormatCell, CellDisplacedInJSStack, UnboxedCellInGPR },
        { DataFormatDouble, DataFormatDouble, DoubleDisplacedInJSStack, UnboxedDoubleInFPR },
        { DataFormatBoolean, DataFormatBoolean, BooleanDisplacedInJSStack, InGPR },
        { DataFormatJS, DataFormatJS, DisplacedInJSStack, InGPR },
        { DataFormatJSInt32, DataFormatJS, DisplacedInJSStack, InGPR },
        { DataFormatJSDouble, DataFormatJS, DisplacedInJSStack, InGPR },
        { DataFormatJSCell, DataFormatJS, DisplacedInJSStack, InGPR },
        { DataFormatJSBoolean, DataFormatJS, DisplacedInJSStack, InGPR },
    };
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        DataFormat format = cases[i].input;
        for (int slot = -17; slot <= 17; slot++) {
            ValueRecovery r = ValueRecovery_displacedInJSStack(slot, format);
            classify(r, cases[i].stack, cases[i].output);
            assert(r.source.virtualReg == slot);
        }
        if (format != DataFormatDouble) {
            ValueRecovery r = ValueRecovery_inRegister(regT1, format);
            classify(r, cases[i].reg, format == DataFormatBoolean ? DataFormatJS : cases[i].output);
            assert(r.source.gpr == regT1);
        }
        if (format == DataFormatDouble || (format & DataFormatJS)) {
            ValueRecovery r = ValueRecovery_inRegister(firstFPRIndex, format);
            classify(r, format == DataFormatDouble ? UnboxedDoubleInFPR : InFPR, cases[i].output);
            assert(r.source.fpr == firstFPRIndex);
        }
    }
#ifdef TEST_FRAME_RECOVERY
    frameRecovery();
#endif
    return 0;
}
