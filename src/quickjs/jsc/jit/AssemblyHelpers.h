/// jit/AssemblyHelpers.h (BSD, two clauses): what `assembler.h` does not name. `mode` says whether numberTagRegister and notCellMaskRegister hold their numbers; the names of `assembler.h` without it take them as held.
#ifndef LOKMA_ASSEMBLY_HELPERS_H
#define LOKMA_ASSEMBLY_HELPERS_H
#include "RegisterSet.h"
#include "frame.h"
#include "heap.h"
#include "layout.h"

typedef enum TagRegistersMode { DoNotHaveTagRegisters, HaveTagRegisters } TagRegistersMode;

/// Places in frames. `calleeFrameSlot`: in the frame that is being made, from the stack pointer, before the call has pushed anything.
static inline Address addressForByteOffset(int32_t offset) { return (Address){ callFrameRegister, offset }; }
static inline Address addressFor(VirtualRegister r) { return addressForByteOffset(r * 8); }
static inline Address calleeFrameSlot(VirtualRegister slot) { return (Address){ stackPointerRegister, slot * 8 - 16 }; }
static inline Address calleeArgumentSlot(int32_t argumentIncludingThis) { return calleeFrameSlot(CallFrame_thisArgumentOffset + argumentIncludingThis); }

/// The first of regT0, regT1, … that `preserved` does not have. Ends the process if there is none.
GPRReg selectScratchGPR(RegisterSet preserved);
void emitSave(MacroAssembler *jit, const RegisterAtOffsetList *list), emitRestore(MacroAssembler *jit, const RegisterAtOffsetList *list, GPRReg base);
/// The spoolers: every register of the list but those in `skip`, to or from its place behind `base`.
void moveRegisters(MacroAssembler *jit, const RegisterAtOffsetList *list, GPRReg base, RegisterSet skip, bool isStore);
void emitSaveThenMaterializeTagRegisters(MacroAssembler *jit), emitRestoreSavedTagRegisters(MacroAssembler *jit);
/// The forms with the VM as a constant; `scratch` is overwritten. The one that restores needs none: it uses a register that it restores last.
void copyCalleeSavesToVMEntryFrameCalleeSavesBuffer(MacroAssembler *jit, VM *vm, GPRReg scratch), restoreCalleeSavesFromVMEntryFrameCalleeSavesBuffer(MacroAssembler *jit, VM *vm);
/// What the frame of Baseline has saved comes out of the frame, because its registers hold Baseline's own numbers by now; the rest comes out of the registers. Overwrites `buffer` and `temp`.
void copyLLIntBaselineCalleeSavesFromFrameOrRegisterToEntryFrameCalleeSavesBuffer(MacroAssembler *jit, VM *vm, GPRReg buffer, GPRReg temp);
void preserveReturnAddressAfterCall(MacroAssembler *jit, GPRReg reg), restoreReturnAddressBeforeReturn(MacroAssembler *jit, GPRReg reg);
/// A jump if less than `frameSize` bytes are left below the frame pointer, with the lowest address in `scratch`. It compares with softStackLimit, as all prologues of JavaScriptCore do, so its slow way is the overflow alone:
/// a trap moves trapAwareSoftStackLimit only. The traps are for op_enter and the loops (Baseline: op_check_traps; DFG and FTL: CheckTraps), which a recursion without a loop reaches too.
void emitStackCheck(MacroAssembler *jit, VM *vm, uint32_t frameSize, GPRReg scratch, JumpList *slow);
void getArityPadding(MacroAssembler *jit, VM *vm, uint32_t numberOfParameters, GPRReg argumentCountIncludingThis, GPRReg paddingOutput, GPRReg scratch0, GPRReg scratch1, JumpList *stackOverflow);

void moveValue(MacroAssembler *jit, JSValue value, GPRReg dest, TagRegistersMode mode);
/// toThis() for a function in C: an environment in `value` becomes undefined.
void emitHideScopeAsThis(MacroAssembler *jit, GPRReg value, GPRReg scratch, TagRegistersMode mode);
Jump branchIfNotCell_mode(MacroAssembler *jit, GPRReg v, TagRegistersMode mode), branchIfCell_mode(MacroAssembler *jit, GPRReg v, TagRegistersMode mode);
Jump branchIfInt32_mode(MacroAssembler *jit, GPRReg v, TagRegistersMode mode), branchIfNotInt32_mode(MacroAssembler *jit, GPRReg v, TagRegistersMode mode);
Jump branchIfNumber_mode(MacroAssembler *jit, GPRReg v, TagRegistersMode mode), branchIfNotNumber_mode(MacroAssembler *jit, GPRReg v, TagRegistersMode mode);
Jump branchIfNumber(MacroAssembler *jit, GPRReg v), branchIfOther(MacroAssembler *jit, GPRReg v, GPRReg temp), branchIfBoolean(MacroAssembler *jit, GPRReg v, GPRReg temp);
Jump branchIfNotDoubleKnownNotInt32(MacroAssembler *jit, GPRReg v), branchIfObject(MacroAssembler *jit, GPRReg cell), branchIfNotRopeStringImpl(MacroAssembler *jit, GPRReg impl);
Jump branchIfEmpty(MacroAssembler *jit, GPRReg v), branchIfNotEmpty(MacroAssembler *jit, GPRReg v), branchIfEqual(MacroAssembler *jit, GPRReg v, JSValue value), branchIfNotEqual(MacroAssembler *jit, GPRReg v, JSValue value);
Jump branchIfNaN(MacroAssembler *jit, FPRReg f), branchIfNotNaN(MacroAssembler *jit, FPRReg f), branchStructure(MacroAssembler *jit, RelationalCondition cond, Address structureID, const Structure *structure);
void testIsNumber(MacroAssembler *jit, GPRReg v, GPRReg dest);

void boxDouble_mode(MacroAssembler *jit, FPRReg f, GPRReg to, TagRegistersMode mode), unboxDouble_mode(MacroAssembler *jit, GPRReg from, GPRReg temp, FPRReg to, TagRegistersMode mode);
void boxInt32_mode(MacroAssembler *jit, GPRReg from, GPRReg to, TagRegistersMode mode), boxBoolean(MacroAssembler *jit, GPRReg from, GPRReg to);
/// A jump for everything that is not a double, an Int32 too. `scratch` is overwritten.
Jump unboxDoubleOrBranchIfNotDouble(MacroAssembler *jit, GPRReg v, GPRReg scratch, FPRReg to);
Jump isStrictInt52(MacroAssembler *jit, GPRReg v, GPRReg scratch), isNotStrictInt52(MacroAssembler *jit, GPRReg v, GPRReg scratch);
void boxInt52(MacroAssembler *jit, GPRReg source, GPRReg target, GPRReg scratch, FPRReg fpScratch);
void branchConvertDoubleToInt52(MacroAssembler *jit, FPRReg src, GPRReg dest, JumpList *failure, GPRReg scratch1, FPRReg scratch2, bool canIgnoreNegativeZero);

void emitNonNullDecodeZeroExtendedStructureID(MacroAssembler *jit, GPRReg source, GPRReg dest);
void emitLoadPrototype(MacroAssembler *jit, GPRReg object, GPRReg result, JumpList *slow);
/// The whole head of a cell but its state, which the birth has written with the same store: a new cell is DefinitelyWhite.
void emitStoreStructureWithTypeInfo_i(MacroAssembler *jit, const Structure *structure, GPRReg dest), emitStoreStructureWithTypeInfo_r(MacroAssembler *jit, GPRReg structure, GPRReg dest, GPRReg scratch);
/// `encodedOffset`: from the butterfly if negative, else from the object, in words (MegamorphicCache).
void loadPropertyWithEncodedOffset(MacroAssembler *jit, GPRReg object, GPRReg encodedOffset, GPRReg result);
void storePropertyWithEncodedOffset(MacroAssembler *jit, GPRReg value, GPRReg object, GPRReg encodedOffset, GPRReg scratch);
void loadProperty(MacroAssembler *jit, GPRReg object, PropertyOffset offset, GPRReg result), storeProperty(MacroAssembler *jit, GPRReg value, GPRReg object, PropertyOffset offset, GPRReg scratch);

/// The megamorphic lookups (MegamorphicLookups.c; link the handlers by index's MegamorphicCache.c). `uid`: the name if it is known, else 0 and it stands in `uidGPR`, whose upper half does not matter. The jumps are the
/// slow cases; behind the code the lookup has succeeded, and only the scratch registers and `result` are overwritten, `result` only then. `result` may be anything but scratch2.
/// `lookupBase`: whose structure is asked, where it is not `base` (a string's prototype); it may be scratch1. A store has no barrier: the caller writes it.
JumpList loadMegamorphicProperty(MacroAssembler *jit, VM *vm, GPRReg base, GPRReg lookupBase, GPRReg uidGPR, JSAtom uid, GPRReg result, GPRReg scratch1, GPRReg scratch2, GPRReg scratch3);
JumpList loadMegamorphicPrivateProperty(MacroAssembler *jit, VM *vm, GPRReg base, GPRReg uidGPR, JSAtom uid, GPRReg result, GPRReg scratch1, GPRReg scratch2, GPRReg scratch3);
JumpList loadMegamorphicGetterSetter(MacroAssembler *jit, VM *vm, GPRReg base, GPRReg uidGPR, JSAtom uid, GPRReg result, GPRReg scratch1, GPRReg scratch2, GPRReg scratch3);
JumpList storeMegamorphicProperty(MacroAssembler *jit, VM *vm, GPRReg base, GPRReg uidGPR, JSAtom uid, GPRReg value, GPRReg scratch1, GPRReg scratch2, GPRReg scratch3, JumpList *reallocatingCases);
JumpList hasMegamorphicProperty(MacroAssembler *jit, VM *vm, GPRReg base, GPRReg uidGPR, JSAtom uid, GPRReg result, GPRReg scratch1, GPRReg scratch2, GPRReg scratch3);

/// jit/AssemblyHelpersValues.c. The text "" of the VM (SmallStrings.emptyString), which the texts gives: no other text without letters exists.
JSString *jsEmptyString(VM *vm);
/// ToBoolean without a call. An object with MasqueradesAsUndefined counts as undefined in its own realm; that realm is `globalObject`, or the one in `globalObjectGPR`, or, if both are missing (NULL,
/// InvalidReg), the one of Baseline's jitDataRegister. emitConvertValueToBoolean gives 0 or 1, not a boxed value. branchIfValue gives the jumps for a value that is true (`invert`: false).
void emitConvertValueToBoolean(MacroAssembler *jit, VM *vm, GPRReg value, GPRReg result, GPRReg scratchIfShouldCheckMasqueradesAsUndefined, FPRReg valueAsFPR, FPRReg tempFPR,
    bool shouldCheckMasqueradesAsUndefined, JSGlobalObject *globalObject, bool invert);
JumpList branchIfValue(MacroAssembler *jit, VM *vm, GPRReg value, GPRReg scratch, GPRReg scratchIfShouldCheckMasqueradesAsUndefined, FPRReg valueAsFPR, FPRReg tempFPR,
    bool shouldCheckMasqueradesAsUndefined, JSGlobalObject *globalObject, GPRReg globalObjectGPR, bool invert);
/// `typeof v === "object"`, `=== "function"`, boxed. The jumps: the class has to be asked.
JumpList emitTypeofIsObject(MacroAssembler *jit, GPRReg value, GPRReg result), emitTypeofIsFunction(MacroAssembler *jit, GPRReg value, GPRReg result);
/// The lower 64 bits of a BigInt in two's complement, and the other way round: `allocator` for one digit, `zero` the BigInt 0 of the VM (VM_bigInts() of the big numbers has it and the structure).
void toBigInt64(MacroAssembler *jit, GPRReg cell, GPRReg dest);
void emitAllocateJSBigInt64(MacroAssembler *jit, VM *vm, GPRReg result, GPRReg value, GPRReg scratch1, GPRReg scratch2, LocalAllocator *allocator, const Structure *structure, const JSBigInt *zero,
    bool isSigned, JumpList *slowCases);
/// `impl` is `fiber` of `string`, loaded already. The jumps: the letters are no atom.
JumpList branchIfNotAtomStringImpl(MacroAssembler *jit, GPRReg string, GPRReg impl, bool canBeRope);
JumpList branchIfInlineWatchpointSetIsStillValid(MacroAssembler *jit, GPRReg setThenScratch), branchIfInlineWatchpointSetIsStillValid_i(MacroAssembler *jit, const InlineWatchpointSet *set, GPRReg scratch);
/// Typed arrays, those over a buffer that changes its size too. `type` is the JSType, or 0 if it is not known (never for a DataView). The length is in elements; 0 for a view that is detached or reaches over
/// the end. `value` may be `base` or `scratch2`. The vector is a plain load of JSArrayBufferView.vector, NULL once detached.
void loadTypedArrayLength(MacroAssembler *jit, GPRReg base, GPRReg value, GPRReg scratch, GPRReg scratch2, uint8_t type), loadTypedArrayByteLength(MacroAssembler *jit, GPRReg base, GPRReg value, GPRReg scratch, GPRReg scratch2, uint8_t type);
/// The jump: out of bounds, where the caller throws. `done` gets the ends of the good ways, nothing falls through. A detached DataView is asked for by the caller.
Jump loadDataViewByteLength(MacroAssembler *jit, GPRReg base, GPRReg value, GPRReg scratch, GPRReg scratch2, uint8_t type, JumpList *done);
JumpList branchIfResizableOrGrowableSharedTypedArrayIsOutOfBounds(MacroAssembler *jit, GPRReg base, GPRReg scratch, GPRReg scratch2, uint8_t type);
/// `view.buffer` if its object is there already.
JumpList loadTypedArrayBufferWrapper(MacroAssembler *jit, GPRReg base, GPRReg result);
/// Math.random with the WeakRandom whose address is in a register.
void emitRandomThunk(MacroAssembler *jit, GPRReg weakRandom, GPRReg scratch0, GPRReg scratch1, GPRReg scratch2, FPRReg result);
/// The size of `divisor` if x % divisor can be worked out with a multiplication, else 0. The form that ignores the sign gives +0 where the answer is -0.
double powerOfTwoDivisorForDoubleMod(double divisor);
void emitDoubleModByPowerOfTwo(MacroAssembler *jit, FPRReg dividend, double divisor, FPRReg result, FPRReg scratch), emitDoubleModByPowerOfTwoIgnoringSignOfZero(MacroAssembler *jit, FPRReg dividend, double divisor, FPRReg result, FPRReg scratch);
/// dest = base + (index << shift).
void shiftAndAdd(MacroAssembler *jit, GPRReg base, GPRReg index, uint8_t shift, GPRReg dest);

Jump barrierBranchWithoutFence(MacroAssembler *jit, GPRReg cell, bool reverse), barrierBranch_reverse(MacroAssembler *jit, VM *vm, GPRReg cell, GPRReg scratch);
Jump jumpIfMutatorFenceNotNeeded(MacroAssembler *jit, VM *vm);
void barrierStoreLoadFence(MacroAssembler *jit, VM *vm);

/// JITAllocator. Constant: `allocator` is known (NULL: always the slow way). The others have it in the register, for Variable it may be NULL.
typedef enum JITAllocatorKind { JITAllocator_Constant, JITAllocator_Variable, JITAllocator_VariableNonNull } JITAllocatorKind;
typedef struct JITAllocator { JITAllocatorKind kind; LocalAllocator *allocator; } JITAllocator;
typedef enum SlowAllocationResult { SlowAllocationResult_ClearToNull, SlowAllocationResult_UndefinedBehavior } SlowAllocationResult;
/// emitAllocate(): `allocatorGPR` is overwritten if the allocator is known, `scratch` always. Nobody else may hold the scratch registers of the assembler.
void emitAllocate(MacroAssembler *jit, GPRReg result, JITAllocator allocator, GPRReg allocatorGPR, GPRReg scratch, JumpList *slow, SlowAllocationResult slowResult);
void emitAllocateJSCell(MacroAssembler *jit, GPRReg result, JITAllocator allocator, GPRReg allocatorGPR, const Structure *structure, GPRReg scratch, JumpList *slow, SlowAllocationResult slowResult);
/// With a butterfly of 0. The caller fills the inline storage before anything can collect, then mutatorFence().
void emitAllocateJSObject(MacroAssembler *jit, GPRReg result, JITAllocator allocator, GPRReg allocatorGPR, const Structure *structure, GPRReg scratch, JumpList *slow, SlowAllocationResult slowResult);
void emitFillStorageWithJSEmpty(MacroAssembler *jit, GPRReg base, int32_t initialOffset, uint32_t count, GPRReg scratch), emitFillStorageWithDoubleEmpty(MacroAssembler *jit, GPRReg base, int32_t initialOffset, uint32_t count, GPRReg scratch);
void emitInitializeInlineStorage(MacroAssembler *jit, GPRReg base, uint32_t inlineCapacity, GPRReg scratch), emitInitializeOutOfLineStorage(MacroAssembler *jit, GPRReg butterfly, uint32_t outOfLineCapacity, GPRReg scratch);

/// CCallHelpers. The function goes to nonPreservedNonArgumentGPR0 (nonArgGPR0) in the same parallel move as the arguments.
void setupArgumentsForIndirectCall(MacroAssembler *jit, GPRReg function, uint32_t count, const EmitArg *args);
/// InvalidReg for a result that nobody wants.
void setupResults(MacroAssembler *jit, GPRReg destA, GPRReg destB);
void jumpToExceptionHandler(MacroAssembler *jit, VM *vm);

/// SetupVarargsFrame, for a function that is merged: its number of arguments with `this` is a constant or lies in the frame, `firstArgument` is where its first argument lies.
typedef struct VarargsSource { bool countIsConstant; int32_t count; VirtualRegister countRegister, firstArgument; } VarargsSource;
void emitSetupVarargsFrameFastCaseFrom(MacroAssembler *jit, VM *vm, GPRReg numUsedSlots, GPRReg scratch1, GPRReg scratch2, GPRReg scratch3, VarargsSource source, uint32_t firstVarArgOffset, JumpList *slow);
/// The frame for a list of at most eight elements without an operation, or a jump to `slow` with nothing changed but the scratch registers, `array` and `numUsedSlots`. A list without holes, or the cell of a
/// spread. Behind `this` lie `numPrefix` arguments that the caller stores, as it does callee and `this`.
void emitInlineVarargsFrameForContiguousArray(MacroAssembler *jit, VM *vm, GPRReg array, GPRReg numUsedSlots, GPRReg resultFrame, GPRReg scratch1, GPRReg scratch2, GPRReg scratch3, JumpList *slow, uint32_t numPrefix);
void emitInlineVarargsFrameForSpreadButterfly(MacroAssembler *jit, VM *vm, GPRReg spreadButterfly, GPRReg numUsedSlots, GPRReg resultFrame, GPRReg scratch1, GPRReg scratch2, JumpList *slow, uint32_t numPrefix);
#endif
