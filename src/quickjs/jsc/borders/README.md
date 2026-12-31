# The borders of the port

*C headers that say what one part of the port may expect of another. They are a design, not the code: bodies come with the parts. Since the [plan](../PLAN.md) each header is held by one part, named in the column `gives_headers` of [parts.tsv](../parts.tsv); a change goes through it.*

**Names** (rule of block 4's `wtf.h`, taken for all blocks by block 1, 03:08): every type, field and method has the name that it has in JavaScriptCore. `Class::method` is the function `Class_method` with the object first, `m_name` is the field `name`, a value of an `enum class` is `Enum_Value`, one of a plain enum has its plain name, unless two enums have the same one: then `Enum_Value` too (`ExitKind_Overflow`). `VM` is `JSRuntime`, `JSGlobalObject` is `JSContext`. The prefixes `LJ`, `lj_` of the first drafts are gone. Options are fields of `Options`, with JavaScriptCore's names.

| Header | Block | What |
|---|---|---|
| `wtf.h` | 4 | memory of a plan, vectors, sets, maps, locks |
| `value.h`, `heap.h`, `layout.h` | 4 | JSValue, JSCell, the heap, Structure, butterfly, functions, scopes, texts |
| `frame.h` | 4 | CallFrame, entry from C, exceptions, native calls |
| `assembler.h` | 4 | registers, MacroAssembler, LinkBuffer, ExecutableAllocator |
| `layout_check.c` | 4 | the numbers and offsets that machine code relies on, against literals read in JavaScriptCore; run it with the check below |
| `doors.h` | 4 | repair R0: the accessors behind which quickjs-ng is repaired |
| `bytecode.h` | **1** | VirtualRegister, BytecodeIndex, the instructions, CodeOrigin, InlineCallFrame, HandlerInfo, jump tables |
| `watch.h` | **1** | WatchpointSet, the sets of a realm, ObjectPropertyCondition, DesiredWatchpoints and its neighbours |
| `call_link.h` | **1** | CallLinkInfo, CallVariant, CallLinkStatus |
| `profile.h` | **1** | ValueProfile, ArrayProfile, ArithProfile, the metadata of every instruction, MetadataTable |
| `inline_cache.h` | **1** | PropertyInlineCache, InlineCacheHandler, AccessCase, MegamorphicCache, GetByStatus and its neighbours |
| `code_block.h` | **1** | UnlinkedCodeBlock, CodeBlock, ExecutionCounter, JITCode, liveness, tier-up, jettison |
| `executable.h` | **1** | FunctionExecutable, UnlinkedFunctionExecutable, SymbolTable, resolving names, BytecodeGenerator_generate |
| `ic_thunks.h` | **1** | the list of shared handlers |
| `osr.h` | **1** | ExitKind, ValueRecovery, OSRExitBase, the common half of every exit, entry |
| `plan.h` | **1** | JITPlan, JITWorklist, safepoints |
| `baseline.h` | **1** | the class JIT, for those who write its instructions |
| `options.h` | **1** | the numbers of OptionsList.h |
| `speculation.h`, `dfg_use.h`, `dfg_array_mode.h`, `dfg_graph.h`, `dfg_abstract_value.h`, `dfg_abstract.h`, `dfg_phases.h`, `dfg_parser.h`, `dfg_codegen.h` | 3 | SpeculatedType; use kinds and edges; ArrayMode; graph; what is proved of one value (part 3.A1); abstract states, clobberize, mayExit, doesGC; phases, DFG::Plan, options; inside of the parser; SpeculativeJIT, exits, DFG::JITCode, CommonData, JITData |
| `dfg_nodes.def`, `dfg_nodes.tsv` | 3 | the kinds of nodes, and the rules of each as a check for part A3 |
| `wtf_graph.h` | 2 | graphs: dominators, loops, liveness, SSA calculator; interval sets, queues, LEB128. For block 3 too |
| `b3.h`, `air.h`, `ftl.h` | 2 | B3, Air, FTL. In front of the names stand `B3`, `Air`, `FTL`, because `Value`, `Kind`, `BasicBlock` exist three times; a function that is free in the namespace is `B3_fixSSA`, `Air_simplifyCFG` |
| `opcodes.def` | 2 | the 488 instructions of Air with roles, widths and forms, made by a script |
| `abstract_heaps.def`, `probe_abstract_heaps.c` | 2 | the fields of the engine that FTL names, their parents and second names; the program that checks the rows |
| `options_b3.def` | 2 | the options of B3, Air and FTL, for `options.h` |
| `operations.h`, `operations.def`, `operations.tsv` | 5 | the functions in C that compiled code calls, how results come back, `JITMathIC` |
| `operation_effects.def` | 5 | what each of them does: frame, collection, script, exception, writes, and whether somebody has read its body |
| `thunks.h`, `intrinsics.def`, `intrinsics.tsv` | 5 | JITThunks, NativeExecutable, SpecializedThunkJIT, DOMJIT, intrinsics |
| `yarr.h` | 5 | regular expressions: tree, compiler, interpreter, RegExp |
| `testing.h` | 5 | the unit shell, fuzz points, rows of evidence, `$vm`, statistics |

**Where two headers said the same:** `ExitKind`, `DataFormat`, `MethodOfGettingAValueProfile` and `ValueRecovery` are in `osr.h`; `VirtualRegister`, `CodeOrigin` and `HandlerInfo` in `bytecode.h`; `SpeculatedType` as a type in `profile.h`, its bits in `speculation.h`; `ArrayModes` as a type in `profile.h`, its bits in `dfg_array_mode.h`; `Safepoint` in `heap.h`.

`spikes/lokma-jit/operations/border-probe.sh` checks numbers and conventions of block 5 against literals typed from the source.

Check of all headers: `for h in *.h; do printf '#include "%s"\n' $h | clang -std=c23 -I. -Wall -Wextra -fsyntax-only -x c -; done`, through `tools/limited`. For arm64 on an x64 computer add `--target=aarch64-unknown-linux-gnu -ffreestanding`, because the system's own headers there answer for x64 only. **`check_block1.c`** holds the layouts and bits of block 1 against numbers read in the source: the same line with `clang -std=c23 -I. -fsyntax-only check_block1.c`, for both processors, after every change of a header of block 1.

## Taken out of JSC by a script

The owner has decided on 2026-12-31: the lists may enter the project, with the licence text kept. [LICENSE-JavaScriptCore.md](LICENSE-JavaScriptCore.md) holds the notices of all files they came from and goes with every copy, in source and in what is shipped. This is for lists only: code is still written by us. Each block enters its own.

| File of ours | File of JavaScriptCore | Licence | What was taken over | Made anew from another source |
|---|---|---|---|---|
| `operations.def`, `operations.tsv`, `operation_effects.def` | `jit/JITOperations.h`, `dfg/DFGOperations.h`, `ftl/FTLOperations.h` | BSD, two clauses | names of 639 functions, kinds of arguments and results, how they are declared. 62 more rows were typed by hand after `dfg/DFGOSRExit.h`, `ftl/FTLOSRExitCompiler.h`, `b3/B3Operations.h`, `yarr/YarrJIT.cpp`, `lol/LOLJITOperations.h`, `runtime/AtomicsObject.h` and `runtime/MathCommon.h`, all BSD. The effects of 97 were typed after reading their bodies, the others are bounds. C types, part and function of quickjs-ng are ours | each part adds the row of a function when it writes the call: from quickjs-ng's instructions and the nodes. Price: no complete border on the first day (port-5, section 15) |
| `intrinsics.def`, `intrinsics.tsv` | `runtime/Intrinsic.h`; the thunk column from `runtime/VM.cpp`, the columns about the parser from `dfg/DFGByteCodeParser.cpp` | BSD, two clauses | 254 names in their order, which has a thunk, which nodes. Place and function are ours | mark in quickjs-ng's own tables (some 470 rows) what a compiler should know, with numbers of our own |
| `dfg_nodes.def` (block 3) | `dfg/DFGNodeType.h` | two-clause BSD | the names of 497 kinds of nodes, their order, three facts of each (kind of result, must it stay, many children) | the parts P1 to P4 write a row when they first write the node: name and facts follow from what the instruction or library function of quickjs-ng gives back. About a day, spread over the parts [estimate]. The order carries no meaning |
| `dfg_nodes.tsv` (block 3) | `dfg/DFGNodeType.h`, `DFGClobberize.h`, `DFGDoesGC.cpp`, `DFGMayExit.cpp`, `DFGSpeculativeJIT*.cpp` | two-clause BSD | for each node which memory it reads and writes, whether it can collect or leave, names of the functions that generate it | never needed in the tree: part A3 writes the rules by hand as code, from what our operation behind the node does (block 5's `operations.tsv` and layout.h say it). The table is only its check |
| `ic_thunks.h` (block 1) | `jit/JITThunks.h` | BSD, two clauses | **by a script:** the names of 296 shared handlers and of the functions that make them | follows from `AccessType` and `AccessCaseType` in `inline_cache.h`: a handler for each pair that `compileHandler` can meet. Parts N13 and N14 write the row with the handler. Little work |
| `bytecode.h`, the list of instructions (block 1) | `bytecode/BytecodeList.rb` | BSD, two clauses | typed by hand while reading: 188 names in their order, kinds of operands, metadata, number of checkpoints | from quickjs-ng's own 278 instructions by `lists/stack-to-bytecode.tsv`. The names and operands have to stay the same: DFG's parser, and the comparison with the stock Bun, rest on them. The order carries no meaning beyond "those with metadata first" |
| `jsc/bytecode/BytecodeDumper.c`, the names of the operands (part 1.N1) | `bytecode/BytecodeList.rb`; ten names of errors from `runtime/ErrorType.h` | BSD, two clauses | **by a script:** the names of the operands of 188 instructions, for the text of the dump | the names of our own fields. But the comparison with the text of the stock Bun rests on them |
| `code_block.h`, the enum SourceParseMode (part 1.N5) | `parser/ParserModes.h` | BSD, two clauses | typed by hand while reading: 21 names in their order | from the kinds of functions that quickjs-ng's parser knows (JSParseFunctionEnum, JSFunctionKindEnum). The order carries no meaning |
| `jsc/bytecode/intrinsic_names.def` (part 1.N4): names of private functions, constants and link-time constants | `bytecode/BytecodeIntrinsicRegistry.h`, `bytecode/LinkTimeConstant.h`, the marks `@linkTimeConstant` in seven files of `builtins/` | BSD, two clauses | by a script, 60, 42 and 147 names in their order | no: library scripts and bytecode are written with these names |
| `speculation.h`, `dfg_use.h`, `dfg_array_mode.h`, `jsc/bytecode/SpeculatedType.c`, `jsc/dfg/DFGAbstractValue.c` (part 3.A1) | `bytecode/SpeculatedType.h`, `.cpp`; `dfg/DFGUseKind.h`, `.cpp`, `DFGArrayMode.h`; `bytecode/ArrayProfile.h`, `.cpp` | BSD, three clauses (SpeculatedType), two clauses (the others) | typed by hand while reading: the kinds with their bits, their names in a dump, long and short, and for tests; use kinds; array types; the names of array modes | names of our own. But the comparison with the text of the stock Bun rests on them |
| `options.h` (block 1) | `runtime/OptionsList.h` | BSD, two clauses | typed by hand: 160 names with their default values, those of blocks 2 and 3 among them | as `options_b3.def` below |
| `lists/stack-to-bytecode.tsv` (block 1) | none by a script: the first column is out of our `quickjs-opcode.h`, the others are written by hand | – | names of instructions | not needed in the tree |
| `lists/block1_files.tsv` (block 1) | names, lines and licence of 504 files | BSD; 3 of them LGPL, of which only the name is there | names of files | not needed in the tree |
| `lists/dfg_files.tsv`, `lists/dfg_functions.tsv` (block 3) | all files of `dfg/`; `DFGByteCodeParser.cpp`, `DFGSpeculativeJIT.cpp`, `DFGSpeculativeJIT64.cpp` | two-clause BSD | names of files and functions, line numbers | not needed in the tree: they only share out the work |
| `opcodes.def` | `b3/air/AirOpcode.opcodes` | BSD, two clauses | **everything but the comments:** 488 names, 565 rows of operands with roles and widths, 987 forms for each processor | From the manuals of Intel and Arm: for each operation that our lowering selects, which operands the processor takes and whether a write of 32 bits clears the upper half. The assembler of the pinned clang is the judge: each form is assembled, and one that it refuses goes. The lowering decides which rows are needed, so 125 names for vectors can wait. A row too few costs speed, never an answer. Work: the largest of these lists, a part of its own beside G13; the names stay those of `MacroAssembler`, as the owner wants |
| `abstract_heaps.def` | `b3/B3AbstractHeapRepository.h` | BSD (it names fields of classes whose own files are partly LGPL) | names of 160 heaps, which field each stands for, whether it changes | From our own `layout.h`, `heap.h`, `frame.h`: a row for each field that our lowering reads or writes. The compiler names every one that is missing. Whether a field ever changes is read in quickjs-ng after its repair. Little work, spread over parts L1 to L9 |
| `b3.h`, the `enum` of opcodes | `b3/B3Opcode.h` | BSD | 183 names and their order | From what the machine can do in each width and what the lowering asks for. The names are wanted to be the same, so a new list ends as nearly the same list; only the order and the choice would be ours. Little work |
| `ftl.h`, 81 prototypes of `FTLOutput` | `ftl/FTLOutput.h` | BSD | names and number of operands | One for each opcode of B3 that the lowering writes: follows from the row above. Little work |
| `options_b3.def` | `runtime/OptionsList.h` | BSD | 24 names with their default values; typed by hand, not by a script | The names are ours to choose; the values are JavaScriptCore's tuning, which the owner wants to begin with. New values would have to be measured |
| `lists/files.tsv`, `b3_reduce_strength.tsv`, `b3_lower_to_air.tsv`, `ftl_nodes.tsv` | the names and sizes of all files of `b3/`, `b3/air/`, `ftl/`; `B3ReduceStrength.cpp`, `B3LowerToAir.cpp`, `FTLLowerDFGToB3.cpp` | BSD | names of files, functions and opcodes, numbers of lines | Not at all: they are an index into JavaScriptCore, of use only to who reads it, and are deleted when the port is done |

Typed by hand while reading, so no script, but the same names in the same order: access types and kinds of cases (`inline_cache.h`), exit kinds and recoveries (`osr.h`), jettison reasons (`code_block.h`), the sets of a realm (`watch.h`), the lists of use kinds (`dfg_use.h`), array types (`dfg_array_mode.h`), abstract heaps, heap locations and promoted locations (`dfg_abstract.h`, `dfg_graph.h`), linker constants (`dfg_codegen.h`), and the bits of `speculation.h` (three-clause BSD). If the owner's word covers names too, they stand on the same footing as the rows above.
