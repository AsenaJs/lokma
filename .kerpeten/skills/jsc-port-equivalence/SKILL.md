---
name: jsc-port-equivalence
description: Check JavaScriptCore port correctness only for changes under src/quickjs/jsc/** or src/quickjs/tests/jsc/**, including test-only changes.
---

# JavaScriptCore port equivalence

Compare the changed operation with the corresponding WebKit JSC implementation at the port's revision. Check its guards and callers. Establish which inputs Lokma supports and what the actual consumer relies on. A different representation or a deliberately omitted feature is fine if the supported behavior holds. A missing guard matters when a supported input can reach it.

## Follow one input

- For a fold, move or elimination, trace both paths through the graph. Preserve the order and number of observable effects, including loads across aliasing writes, exceptions and traps on paths that may never enter a loop. Check the value and its representation at boundaries such as NaN, negative zero, overflow and reboxing.
- For iterative passes, follow the next iteration. A reported change must allow progress to a fixed point. Show a repeating state, or a missed update that leaves a consumer with stale facts.
- Trace a produced operand to its use across the ABI. Match argument order, register bank and width, early and late uses, definitions and clobbers. Compute a spill and its restore from the same address, accounting for the stack or frame base, offset units and alignment. Follow borrowed data through the last use, including deferred callbacks and storage relocation.

## What the test proves

Derive the expected result independently of the helper under test. For a regression, check that the same case fails on the old implementation for the claimed reason and passes with the fix. A fixture that excludes the triggering state can hide the bug.

Distinguish compilation, inspection of emitted bytes, emulation and execution on the target. A standalone test covers only the stages it runs. Respect explicitly deferred integration.

## What is a finding

Report only a mismatch introduced by the diff. Name the changed line, the supported input or state, the upstream rule or consumer contract, and the expected and actual outcomes. For a faulty test, show the wrong result it accepts or the valid result it rejects. Skip speculative risks, checklist gaps and requests for broader coverage. Leave performance to hot-path.
