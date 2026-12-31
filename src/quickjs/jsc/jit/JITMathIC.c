/// WebKit 84806acd06f6, Source/JavaScriptCore/jit
/// Copyright (C) 2016-2024 Apple Inc. All rights reserved.
/// Copyright (C) 2016 Apple Inc. All rights reserved.
///
/// Redistribution and use in source and binary forms, with or without
/// modification, are permitted provided that the following conditions
/// are met:
/// 1. Redistributions of source code must retain the above copyright
///    notice, this list of conditions and the following disclaimer.
/// 2. Redistributions in binary form must reproduce the above copyright
///    notice, this list of conditions and the following disclaimer in the
///    documentation and/or other materials provided with the distribution.
///
/// THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
/// EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
/// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
/// PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
/// CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
/// EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
/// PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
/// PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
/// OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
/// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
/// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
///
/// The cache of +, -, * and unary minus, after jit/JITMathIC.h and jit/JITMathICInlineResult.h of JavaScriptCore (two-clause BSD). One struct with a kind stands for the four templates.
///
/// The machine code of a snippet is that of jsc/jit/JITSnippets.c (the snippets): JITSnippet_generateInline writes the short form for the kinds that the profile has seen, JITSnippet_generateFastPath the whole
/// one. ftlThunkAwareRepatchCall is of the part that repatches property caches (jit/Repatch.cpp): in FTL the call goes through a thunk that saves registers.
#include "JITMathICWanted.h"
#include "code_block.h"
#include "profile.h"

static Jump patchableJump(MacroAssembler *jit)
{
#if !defined(__x86_64__) && !defined(_M_X64)
    return MacroAssembler_patchableJump(jit);
#else
    return MacroAssembler_jump(jit);
#endif
}
static JITSnippetKind snippetKind(const JITMathIC *ic)
{
    switch ((MathICKind)ic->kind) {
    case MathIC_Add: return JITAddGenerator;
    case MathIC_Sub: return JITSubGenerator;
    case MathIC_Mul: return JITMulGenerator;
    case MathIC_Negate: return JITNegGenerator;
    }
    __builtin_trap();
}
static JITBinaryGenerator generatorFor(const JITMathIC *ic)
{
    return (JITBinaryGenerator){
        .left = ic->left, .right = ic->right, .result = ic->result, .leftGPR = ic->left.gpr, .rightGPR = ic->right.gpr, .scratchGPR = ic->scratch,
        .leftFPR = ic->leftFPR, .rightFPR = ic->rightFPR, .scratchFPR = ic->scratchFPR,
    };
}
/// isObservedTypeEmpty: no kind of an operand has been noted.
static bool isObservedTypeEmpty(const JITMathIC *ic)
{
    return !ArithProfile_rhsObservedType(ic->arithProfile) && (ic->kind == MathIC_Negate || !ArithProfile_lhsObservedType(ic->arithProfile));
}
static uint32_t bytesSince(MacroAssembler *jit, Label start) { return MacroAssembler_label(jit).offset - start.offset; }

/// Baseline writes the whole snippet of an operation with two sides before it has run once, because repatching at the first run takes and flushes memory for code on the thread of the program. That
/// snippet notes no kinds of operands, which DFG reads only for operations with one side and for its own caches. Those, and the ones with two sides in DFG and FTL, wait for the first run.
bool JITMathIC_generateInline(MacroAssembler *jit, JITMathIC *ic, MathICGenerationState *state, bool isBaseline, bool emitsProfiling)
{
    state->fastPathStart = MacroAssembler_label(jit);
    bool generatesBeforeFirstRun = isBaseline && ic->kind != MathIC_Negate;
    if (!generatesBeforeFirstRun && ic->arithProfile && isObservedTypeEmpty(ic)) {
        JumpList_append(jit, &state->slowPathJumps, patchableJump(jit));
        state->shouldSlowPathRepatch = true;
        state->fastPathEnd = MacroAssembler_label(jit);
        if (ic->generateFastPathOnRepatch)
            __builtin_trap();
        ic->generateFastPathOnRepatch = true;
        return true;
    }
    JITBinaryGenerator generator = generatorFor(ic);
    switch (JITSnippet_generateInline(jit, snippetKind(ic), &generator, state, ic->arithProfile)) {
    case GeneratedFastPath: {
        uint32_t size = bytesSince(jit, state->fastPathStart);
        if (size < MacroAssembler_patchableJumpSize())
            emitNops(jit, MacroAssembler_patchableJumpSize() - size);
        state->shouldSlowPathRepatch = true;
        state->fastPathEnd = MacroAssembler_label(jit);
        return true;
    }
    case GenerateFullSnippet: {
        generator = generatorFor(ic);
        generator.slowPathJumpList = state->slowPathJumps;
        JITSnippet_generateFastPath(jit, snippetKind(ic), &generator, ic->arithProfile, emitsProfiling);
        state->slowPathJumps = generator.slowPathJumpList;
        if (!generator.didEmitFastPath)
            return false;
        state->fastPathEnd = MacroAssembler_label(jit);
        state->shouldSlowPathRepatch = false;
        JumpList_link(jit, &generator.endJumpList);
        return true;
    }
    case DontGenerate:
        return false;
    }
    __builtin_trap();
}

void JITMathIC_finalizeInlineCode(JITMathIC *ic, const MathICGenerationState *state, LinkBuffer *link)
{
    ic->inlineStart = LinkBuffer_locationOf(link, state->fastPathStart);
    ic->inlineEnd = LinkBuffer_locationOf(link, state->fastPathEnd);
    if ((uintptr_t)ic->inlineEnd <= (uintptr_t)ic->inlineStart)
        __builtin_trap();
    ic->slowPathCallLocation = LinkBuffer_locationOf(link, state->slowPathCall);
    ic->slowPathStartLocation = LinkBuffer_locationOf(link, state->slowPathStart);
}

/// Ends a snippet out of line: from its end to the end of the inline code, from its slow jumps to the slow way there. False without memory for code.
static bool link(VM *vm, MacroAssembler *jit, JITMathIC *ic, Jump done, const JumpList *slowPathJumps, const char *name)
{
    LinkBuffer *buffer = LinkBuffer_new(jit, vm, Profile_InlineCache, JITCompilationCanFail);
    if (!buffer)
        return false;
    LinkBuffer_linkJump(buffer, done, ic->inlineEnd);
    for (uint32_t i = 0; i < slowPathJumps->size; i++)
        LinkBuffer_linkJump(buffer, slowPathJumps->data[i], ic->slowPathStartLocation);
    ExecutableMemoryHandle *code = LinkBuffer_finalizeCode(buffer, name);
    if (!code)
        return false;
    ExecutableMemoryHandle *before = ic->code;
    ic->code = code;
    MacroAssembler_replaceWithJump(ic->inlineStart, code->start);
    if (before)
        ExecutableMemoryHandle_deref(vm, before);
    return true;
}

void JITMathIC_generateOutOfLine(VM *vm, CodeBlock *code, JITMathIC *ic, const void *callReplacement)
{
    JITType type = CodeBlock_jitType(code);
    bool emitsProfiling = !JITCode_isOptimizingJIT(type);
    if ((size_t)((uintptr_t)ic->inlineEnd - (uintptr_t)ic->inlineStart) < MacroAssembler_patchableJumpSize())
        __builtin_trap();

    if (ic->generateFastPathOnRepatch) {
        Arena arena;
        Arena_begin(&arena);
        MacroAssembler *jit = MacroAssembler_new(&arena);
        MathICGenerationState state = { 0 };
        bool generated = JITMathIC_generateInline(jit, ic, &state, type == JITType_BaselineJIT, emitsProfiling);
        ic->generateFastPathOnRepatch = false;
        bool linked = generated && link(vm, jit, ic, MacroAssembler_jump(jit), &state.slowPathJumps, "JITMathIC: the kinds that were seen");
        Arena_end(&arena);
        if (linked) {
            if (!state.shouldSlowPathRepatch)
                ftlThunkAwareRepatchCall(code, ic->slowPathCallLocation, callReplacement);
            return;
        }
    }

    ftlThunkAwareRepatchCall(code, ic->slowPathCallLocation, callReplacement);
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    JITBinaryGenerator generator = generatorFor(ic);
    JITSnippet_generateFastPath(jit, snippetKind(ic), &generator, ic->arithProfile, emitsProfiling);
    if (generator.didEmitFastPath) {
        JumpList_link(jit, &generator.endJumpList);
        link(vm, jit, ic, MacroAssembler_jump(jit), &generator.slowPathJumpList, "JITMathIC: all kinds");
    }
    Arena_end(&arena);
}
