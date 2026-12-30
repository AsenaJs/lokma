/**
 * Checks what the rules for a cut read from texts, without a linked executable: `scripts/build/lokma/cut-text.ts`, the
 * pieces of `cut-pieces.ts`, and which functions `src/lokma/cut/conditions.txt` leaves out.
 */
import assert from "node:assert/strict";
import { mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import {
  armsInArm64,
  lowBitsIn,
  methodsCalledInArm64,
  pageIn,
  targetIn,
  waysWithoutReference,
} from "../../../../scripts/build/lokma/cut-arm64.ts";
import { lostPlaces, SettledPlaces } from "../../../../scripts/build/lokma/cut-places.ts";
import { isRelease, silentFunctions, unwinder } from "../../../../scripts/build/lokma/cut-rules.ts";
import { readBuiltins, type Piece } from "../../../../scripts/build/lokma/cut-pieces.ts";
import {
  armsIn,
  classOfConstructor,
  distancesIn,
  globalsIn,
  hasRegularExpression,
  identifiers,
  methodsCalledIn,
  nameInError,
  otherNamesIn,
  pathsIn,
  takenIn,
  takersIn,
} from "../../../../scripts/build/lokma/cut-text.ts";

const globals = (text: string) => globalsIn(text, [...new Set(text.match(identifiers) ?? [])]);

function takes(text: string, names: string[], absent: string[] = []) {
  const found = globals(text);
  for (const name of [...names, ...absent, "*"])
    assert.equal(found.has(name), names.includes(name), `${name} in ${JSON.stringify(text)}`);
}

takes("var clearTimeoutGlobal = globalThis.clearTimeout;", ["clearTimeout"]);
takes("globalThis?.setImmediate(run)", ["setImmediate"]);
takes("globalThis.setInterval = wrap(globalThis.setInterval, true);", ["setInterval"]);
takes('globalThis["fetch"](url)', ["fetch"]);
takes('if ("navigator" in globalThis) run()', ["navigator"]);
takes("var { setTimeout: later, queueMicrotask } = globalThis;", ["setTimeout", "queueMicrotask"]);
takes("var ffi = globalThis.Bun.FFI;", ["Bun"]);
takes('typeof globalThis < "u"', []);
takes("if (value === globalThis || globalThis !== other) run()", []);
takes("options.globalThis.fetch", [], ["fetch"]);
takes('var known = new Set(["Intl", "Map"]);', ["Set"]);
takes('say("in " + Intl + " it is");', ["say", "Intl"]);
for (const text of [
  "context = globalThis;",
  "ObjectGetOwnPropertyNames(globalThis)",
  "return { ...globalThis };",
  "globalThis[name]",
  "globalThis?.[name]",
  "key in globalThis",
  "for (const key in globalThis) run(key)",
  "var { [name]: value } = globalThis;",
  "var { fetch, ...rest } = globalThis;",
  "var other = globalThis.globalThis;",
  'typeof globalThis < "u" ? globalThis : self',
])
  assert.ok(globals(text).has("*"), `* in ${JSON.stringify(text)}`);
assert.ok(pathsIn("var ffi = globalThis.Bun.FFI;").has("Bun.FFI"));
for (const text of [
  "var own=globalThis.console;",
  "$ = console;",
  "$={...globalThis.console,context}",
  "make(console)",
])
  assert.ok(pathsIn(text).has("console.*"), `console.* in ${JSON.stringify(text)}`);
for (const text of ["var {log}=console;", "globalThis.console.log(1)", "console.error(1)", "$={console:1}"])
  assert.ok(!pathsIn(text).has("console.*"), `no console.* in ${JSON.stringify(text)}`);

const takers = new Set(["start", "install"]);
const whole = "var held;function install(process2,mark){held=process2,mark()}function late(){return held._exiting}";
const paths = (text: string, module = text) => [...pathsIn(text, otherNamesIn(module), takers)].sort();
assert.deepEqual(takersIn(`${whole}function start(process){}function other(mark,process){}if(process){}`), [
  "install",
  "start",
]);
for (const [text, module, names] of [
  ["{let target=process,current=target.nextTick;$call(current,target,first)}", undefined, ["process.nextTick"]],
  ["var process=this.process;return{getStream(process,fd){return process.stdout}}", undefined, ["process.stdout"]],
  ["function install(process2,mark){held=process2,mark()}", whole, []],
  ["function late(){return held._exiting}", whole, ["process._exiting"]],
  ["function late(){let{exit}=held;exit()}", whole, ["process.exit"]],
  [
    "createOnWarning(processObject){let{stderr}=processObject;return processObject.pid}",
    undefined,
    ["process.pid", "process.stderr"],
  ],
  ["ring.start(process,marker)", undefined, []],
  ["Object.getPrototypeOf(process)", undefined, []],
] as const)
  assert.deepEqual(paths(text, module), names, text);
for (const [text, module] of [
  ["run(process,marker)", undefined],
  ["process[name]", undefined],
  ["let target=process;run(target)", undefined],
  ["let target=process;target[name]", undefined],
  ["let target=process;return target}", undefined],
  ["stream||=process,other()", undefined],
  ["function late(){return held}", whole],
  ["if(process){run(process)}", undefined],
] as const)
  assert.ok(paths(text, module).includes("process.*"), `process.* in ${text}`);
assert.ok(!globals("Function.prototype.toString;value instanceof Function").has("Function"));
for (const text of ["new Function(code)", "Function(code)"]) assert.ok(globals(text).has("Function"), text);
for (const text of ["x=/a/.test(y)", "return/^a$/i", "f(/[/]/)", "if(x)/a/.test(y)", "x=>/a/g", "/a/", "[/a/,/b/]"])
  assert.ok(hasRegularExpression(text), text);
for (const text of ["(a+b)/2", "a/b/c", "x[0]/2", "/* text */f()", "f()// text"])
  assert.ok(!hasRegularExpression(text), text);
for (const [code, places] of [
  ["ff 90 18 01 00 00 c3", [0x118]],
  ["48 8b 07 ff 60 58", [0x58]],
  ["41 ff 92 08 02 00 00", [0x208]],
  ["ff 10 c3", [0]],
  ["48 8b 45 10 c3", []],
  ["48 8b 80 88 00 00 00 ff e0", [0x88]],
  ["48 8b 40 20 5d ff d0", [0x20]],
  ["e8 00 00 00 00 c3", []],
  ["ff", []],
] as const)
  assert.deepEqual([...methodsCalledIn(Buffer.from(code.replaceAll(" ", ""), "hex"))], [...places], code);
for (const name of [
  "core::ptr::drop_glue::<core::option::Option<alloc::boxed::Box<bun_runtime::bake::dev_server::DevServer>>>",
  "core::mem::drop::<bun_watcher::watcher_impl::WatchItem>",
  "<bun_http::ssl_config::SSLConfig as core::ops::drop::Drop>::drop",
])
  assert.ok(isRelease.test(name), name);
for (const name of ["bun_bundler::transpiler::drop_all", "<bun_io::Pipe>::drop_reader", "lokma_tls_use"])
  assert.ok(!isRelease.test(name), name);
for (const name of silentFunctions) assert.ok(!isRelease.test(name), `${name} releases something`);
assert.ok(unwinder.test("/usr/lib/gcc/x86_64-linux-gnu/12/libgcc_eh.a(unwind-dw2.o)"));
assert.ok(!unwinder.test("/usr/lib/gcc/x86_64-linux-gnu/12/libgcc.a(cpuinfo.o)"));
assert.equal(nameInError("fetch", "g:", undefined), "fetch\tg:fetch");
assert.equal(nameInError("serve", "p:Bun.", ["p:Bun.serve", "p:Bun.*"]), "Bun.serve\tp:Bun.serve");
assert.equal(nameInError("image", "w:", ["p:Bun.Image", "q:image"]), "image\tw:image,p:Bun.Image");
assert.equal(nameInError("start", "w:", []), "start");
assert.equal(nameInError("answer", "", undefined), "answer");
assert.equal(nameInError("WebSocket", "n:", ["n:WebSocket", "n:*", "m:ws"]), "WebSocket\tn:WebSocket");

assert.equal(classOfConstructor("bindgen_WebSocket_constructWebSocket"), "WebSocket");
assert.equal(classOfConstructor("bindgen_WebSocket_constructWebSocket.llvm.123"), "WebSocket");
assert.equal(classOfConstructor("bindgen_Server_constructServerWebSocket"), "ServerWebSocket");
for (const other of ["bindgen_WebSocket_jsWebSocketPrototypeFunction_send", "bindgen_construct", "constructWebSocket"])
  assert.equal(classOfConstructor(other), undefined, other);
for (const [text, member] of [
  ["var {shared}=$require(35);", "shared"],
  ["var { shared: own } = ($require(35));", "shared"],
  ["const exports = $require(35);", undefined],
] as const)
  assert.deepEqual(takenIn(text), { id: 35, member }, text);
for (const text of [
  "var {a}=$require(35).b;",
  "var a = make($require(35));",
  "$require(35);",
  "function a() { $require(35); }",
])
  assert.equal(takenIn(text), undefined, text);

const table = 0x5000;
const entries = [0x1020, 0x1030];
const entryAt = (address: number) => entries[(address - table) / 8] ?? 0;

function dispatcher(before: string[], index = "%rax") {
  const head = [...before, "cmpq\t$0x1, %rax", "ja\t0x1040 <f+0x40>", `jmpq\t*0x5000(,${index},8)`];
  const lines = head.map((text, at) => [0x1000 + at, text] as const);
  lines.push(
    [0x1020, "callq\t0x2000 <a>"],
    [0x1025, "retq"],
    [0x1030, "callq\t0x2100 <b>"],
    [0x1035, "retq"],
    [0x1040, "retq"],
  );
  const listing = lines.map(([address, text]) => `  ${address.toString(16)}:      \t${text}`).join("\n");
  return armsIn(listing, 0x1000, 0x1041, entryAt);
}

for (const [before, index] of [
  [["pushq\t%rbp", "movq\t%rsp, %rbp", "movzbl\t0xc(%rdi), %eax"]],
  [["movzbl\t%sil, %eax"]],
  [["movzbl\t0x28(%rdi), %ecx", "movl\t%ecx, %eax", "movq\t%rdi, %rbx", "testl\t%eax, %eax"]],
] as const) {
  const arms = dispatcher([...before], index);
  assert.ok(arms, `the arms after ${before.join("; ")}`);
  assert.deepEqual([arms(0x1020), arms(0x1030), arms(0x1000)], [[0], [1], undefined]);
}

for (const [before, index] of [
  [["movzbl\t0xc(%rdi), %eax", "leal\t-0x5(%rax), %ecx"], "%rcx"],
  [["movzbl\t0xc(%rdi), %eax", "addl\t$-0x5, %eax"]],
  [["movzbl\t0xc(%rdi), %eax", "subl\t$0x5, %eax"]],
  [["movzbl\t0xc(%rdi), %eax", "decl\t%eax"]],
  [["movzbl\t0x855000(%rax), %eax"]],
  [["movzbl\t(%rcx,%rax), %eax"]],
  [["movb\t0xc(%rdi), %al"]],
  [["movzbl\t0xc(%rdi), %eax", "callq\t0x2200 <c>"]],
  [["movzbl\t0xc(%rdi), %eax", "xchgl\t%ecx, %edx"]],
  [["movzbl\t0xc(%rdi), %eax", "testl\t%eax, %eax", "je\t0x1002 <f+0x2>"]],
] as const)
  assert.equal(dispatcher([...before], index), undefined, `no arms after ${before.join("; ")}`);

const frequentTagFirst = (changes: Record<number, string> = {}) => {
  const lines: Record<number, string> = {
    0x1000: "movzbl\t0x8(%rdi), %eax",
    0x1002: "cmpl\t$0x1, %eax",
    0x1004: "jne\t0x1010 <f+0x10>",
    0x1006: "callq\t0x2100 <b>",
    0x1008: "retq",
    0x1010: "movl\t%eax, %eax",
    0x1012: "jmpq\t*0x5000(,%rax,8)",
    0x1020: "callq\t0x2000 <a>",
    0x1025: "retq",
    0x1030: "callq\t0x2200 <c>",
    0x1035: "retq",
    ...changes,
  };
  const listing = Object.entries(lines).map(([address, text]) => `  ${Number(address).toString(16)}:      \t${text}`);
  return armsIn(listing.join("\n"), 0x1000, 0x1036, entryAt);
};
const known = frequentTagFirst();
assert.ok(known, "the arms behind a tag that is asked for first");
assert.deepEqual([known(0x1020), known(0x1030), known(0x1006)], [[0], [1], undefined]);
const lowTagFirst = frequentTagFirst({ 0x1002: "cmpl\t$0x0, %eax" });
assert.deepEqual([lowTagFirst?.(0x1020), lowTagFirst?.(0x1030)], [[0], [1]], "a tag above the one that is asked for first");
for (const changes of [
  { 0x1008: "nop" },
  { 0x1025: "jmp\t0x1010 <f+0x10>" },
  { 0x1002: "decl\t%eax" },
  { 0x1004: "jmp\t0x1010 <f+0x10>" },
  { 0x1010: "decl\t%eax" },
])
  assert.equal(frequentTagFirst(changes), undefined, `no arms with ${JSON.stringify(changes)}`);

assert.equal(armsIn("  1000:      \tretq", 0x1000, 0x1001, entryAt), undefined);

const bytesAtTable = [0, 4, 0];
function dispatcherOfArm64(before: string[], changes: Record<number, string> = {}, size = bytesAtTable.length) {
  const lines: Record<number, string> = Object.fromEntries(before.map((text, at) => [0x1000 + at * 4, text]));
  const jump = 0x1000 + before.length * 4;
  [
    "adrp\tx9, 0x5000 <table>",
    "add\tx9, x9, #0x10",
    "adr\tx10, 0x1040 <f+0x40>",
    "ldrb\tw11, [x9, x8]",
    "add\tx10, x10, x11, lsl #2",
    "br\tx10",
  ].forEach((text, at) => (lines[jump + at * 4] = text));
  Object.assign(lines, {
    0x1040: "bl\t0x2000 <a>",
    0x1044: "ret",
    0x1050: "bl\t0x2100 <b>",
    0x1054: "ret",
    0x1058: "bl\t0x2200 <c>",
    0x105c: "ret",
    ...changes,
  });
  const listing = Object.entries(lines).map(([address, text]) => `  ${Number(address).toString(16)}:      \t${text}`);
  return armsInArm64(listing.join("\n"), 0x1000, 0x1060, at => (at - 0x5010 < size ? bytesAtTable[at - 0x5010] : undefined));
}
for (const before of [
  ["ldrb\tw8, [x0, #0xc]", "cmp\tw8, #0x2", "b.hi\t0x1058 <f+0x58>"],
  ["stp\tx29, x30, [sp, #-0x10]!", "mov\tx29, sp", "ldrb\tw8, [x0, #0x28]"],
  ["and\tw8, w1, #0xff", "cmp\tw8, #0x2", "b.hi\t0x1058 <f+0x58>"],
  ["ldrb\tw8, [x0, #0x8]", "cmp\tw8, #0x7", "b.ne\t0x1010 <f+0x10>", "ret"],
]) {
  const arms = dispatcherOfArm64(before);
  assert.ok(arms, `the arms of arm64 after ${before.join("; ")}`);
  assert.deepEqual([arms(0x1040), arms(0x1050), arms(0x1058), arms(0x1000)], [[0, 2], [1], undefined, undefined]);
}
for (const [before, changes, size] of [
  [["ldrb\tw8, [x0, #0xc]", "sub\tw8, w8, #0x5"]],
  [["ldrb\tw8, [x0, x1]"]],
  [["ldrb\tw8, [x0, #0xc]", "bl\t0x2300 <d>"]],
  [["ldrb\tw8, [x0, #0xc]", "swpb\tw1, w2, [x3]"]],
  [["ldrb\tw8, [x0, #0xc]"], { 0x1044: "b\t0x1008 <f+0x8>" }],
  [["ldrb\tw8, [x0, #0xc]", "cmp\tw8, #0x5", "b.hi\t0x1058 <f+0x58>"]],
  [["ldrb\tw8, [x0, #0xc]"], {}, 0],
  [["mov\tx12, #0x1", "mov\tw8, w12"]],
] as [string[], Record<number, string>?, number?][])
  assert.equal(dispatcherOfArm64(before, changes, size), undefined, `no arms of arm64 after ${before.join("; ")}`);
assert.equal(armsInArm64("  1000:      \tret", 0x1000, 0x1004, () => 0), undefined);
for (const [words, places] of [
  [[0xf9400008, 0xf9408d08, 0xd63f0100], [0, 0x118]],
  [[0xf9400008, 0xf9408d08], []],
  [[0xf8408c08, 0xd61f0100], [8]],
  [[0xa9402408, 0xd63f0120], [0, 8]],
  [[0xd65f03c0], []],
] as const)
  assert.deepEqual([...methodsCalledInArm64(new Uint8Array(new Uint32Array(words).buffer))], [...places], `${words.map(word => word.toString(16))}`);
assert.deepEqual(
  distancesIn(
    "\n  1000:      \tcallq\t0x2000 <a>\n  1005:      \tmovq\t0x10(%rip), %rax # 0x3000 <b>\n  100c:      \tjne\t0x1010 <c+0x10>\n  100e:      \tmovl\t$0x2000, %eax\n  1013:      \tjmpq\t*%rax\n  1015:      \tretq",
  ),
  [
    { address: 0x1000, target: 0x2000, end: 0x1005 },
    { address: 0x1005, target: 0x3000, end: 0x100c },
    { address: 0x100c, target: 0x1010, end: 0x100e },
  ],
);
const codeOf = (...words: number[]) => Buffer.from(new Uint32Array(words).buffer);
const planted = codeOf(0x14000001, 0x94000100, 0xd503201f, 0xb0000001, 0x91020c21, 0xb4000020, 0xb4000800);
const knownKinds = new Map([
  [4, 5],
  [12, 6],
  [16, 7],
  [24, 8],
]);
assert.deepEqual([...waysWithoutReference(planted, 0x1000, knownKinds)], []);
for (const [forgotten, what] of [
  [4, "a way to 0x1404"],
  [12, "a page"],
  [16, "the place in a page"],
  [24, "a way to 0x1118"],
] as const)
  assert.deepEqual(
    [...waysWithoutReference(planted, 0x1000, new Map([...knownKinds].filter(([offset]) => offset !== forgotten)))],
    [[forgotten, what]],
  );
const settled = new SettledPlaces();
settled.note(0x1008, "the name is not there");
const placesOf = (kinds: [offset: number, kind: number][], before = 0) =>
  lostPlaces([4, 8, 12], 0x1000, { references: kinds.map(([offset, kind]) => ({ offset, kind })), settled, before });
assert.deepEqual(placesOf([[4, 5], [12, 0]]), []);
assert.deepEqual(placesOf([[12, 0]]), [4], "a place that was read and lost");
assert.deepEqual(placesOf([[4, 4], [12, 0]]), [4], "a mark is no reference");
assert.deepEqual(placesOf([[4, 2], [11, 2]], 1), []);
assert.deepEqual(placesOf([[4, 2], [11, 2]]), [12]);
assert.equal(`${settled}`, "1 the name is not there");
const pageThenPair = codeOf(0x90feed09, 0xa940a66a, 0xf9400129);
assert.deepEqual([...waysWithoutReference(pageThenPair, 0x31f5204, new Map([[0, 6]]))], [], "the pair writes the register of the page");
assert.equal(pageIn(0xb0000001, 0x10004008), 0x10005000);
assert.equal(pageIn(0xf0ffffe8, 0x10004008), 0x10003000);
assert.equal(pageIn(0xd503201f, 0x10004008), undefined);
for (const [word, low] of [
  [0x91020c41, 0x83],
  [0xf9400841, 0x10],
  [0xb9000c41, 0xc],
  [0x3dc00441, 0x10],
  [0x39400c41, 3],
  [0x91400400, undefined],
] as const)
  assert.equal(lowBitsIn(word), low, word.toString(16));
for (const [word, distance] of [
  [0x94000002, 8],
  [0x17ffffff, -4],
  [0x54000040, 8],
  [0xb4000040, 8],
  [0x35ffffe3, -4],
  [0x36080040, 8],
  [0xb7ffffe3, -4],
  [0x70000000, 3],
  [0x10ffffe1, -4],
  [0x58000041, 8],
  [0xd503201f, undefined],
] as const)
  assert.equal(targetIn(word, 0x10004008), distance === undefined ? undefined : 0x10004008 + distance, word.toString(16));

const conditions = readFileSync(join(import.meta.dir, "../../../lokma/cut/conditions.txt"), "utf8")
  .split("\n")
  .filter(line => line !== "" && !line.startsWith("#"))
  .map(line => line.split("\t") as [string, string]);
const conditionOf = (name: string) =>
  conditions.find(([, pattern]) => new RegExp(pattern, "m").test(name))?.[0] ?? "always";
for (const name of [
  "<bun_tar::decoder::MemoryDecoder>::new",
  "<bun_zip::contents::Reader>::start",
  "<bun_watcher::inotify_watcher::EventIterator as core::iter::traits::iterator::Iterator>::next",
  "<bun_watcher::watcher_impl::Watcher>::get_hash",
  "bun_js_printer::write_json_string::<alloc::vec::Vec<u8>>",
  "bun_js_printer::write_pre_quoted_string_inner::<alloc::vec::Vec<u8>>",
  "bun_js_parser::lexer::range_of_identifier",
  "<bun_bundler::HTMLScanner::OutputSink>::call",
  "<bun_bundler::HTMLScanner::OutputBuffer>::grow",
  "bun_runtime::jsc_hooks::console_print_runtime_object",
  "bun_runtime::jsc_hooks::load_preloads",
  "bun_runtime::api::filesystem_router::load_router",
  "<bun_runtime::cli::open_full::EditorContext>::detect_editor",
  "bun_runtime::cli::test_command::handle_top_level_test_error_before_javascript_start",
  "lk_module_mock_is",
  "lk_module_mock_original_builtin",
  "lk_module_mock_evict_loaded",
  "module_mock_evict_table",
  "bun_runtime::cli::lokma_start::refuse_options_that_nobody_reads",
  "bun_runtime::cli::lokma_start::is_cut",
])
  assert.doesNotMatch(conditionOf(name) ?? "", /^never/, name);
for (const name of [
  "lokma_icu_use",
  "bun_jsc::intl_format::languages::with_icu::<bun_jsc::intl_format::Bun__intlResolveLocale::{closure#1}, ()>",
  "bun_icu::lokma::collation::collator::<<bun_icu::bun_collation>::collator::{closure#0}>",
  "bun_icu::sys::lokma_package::unpacked",
  "bun_icu::sys::lokma_package::unpack",
])
  assert.equal(conditionOf(name), "locale:any", name);
for (const name of [
  "bun_jsc::intl_format::Bun__intlResolveLocale",
  "bun_icu::sys::lokma_package::take_removed",
  "bun_icu::lokma::locale::tag",
  "bun_bundler::lokma_defines::say_that_nobody_reads_them",
  "bun_bundler::lokma_defines::are_read",
  "bun_http::lokma_left_out::has_http2",
  "bun_jsc::lokma_clone::has_clone",
  "bun_runtime::lokma_removed_parts::refuse_build_without_bundler",
  "bun_runtime::lokma_removed_parts::refuse_ipc_without_channel",
  "bun_jsc::lokma_preloads::are_there",
  "bun_jsc::lokma_preloads::left_out",
  "bun_jsc::lokma_server::refuse_what_nobody_serves",
  "bun_react_compiler::lokma_left_out::is_there",
  "bun_runtime::cli::lokma_start::refuse_debugger",
  "bun_runtime::cli::lokma_start::refuse_installer",
  "bun_runtime::cli::lokma_start::refuse_preconnect_without_fetch",
  "bun_runtime::cli::lokma_start::tell_whether_defines_are_read",
  "bun_runtime::lokma_absent::refuse_debugger",
  "bun_runtime::lokma_data_files::load",
  "<bun_runtime::lokma_removed_parts::PartOfOptions>::throw_if_left_out",
])
  assert.equal(conditionOf(name), "always", name);
const transpiles = "build:transpiler p:Bun.Transpiler p:Bun.build p:Bun.plugin";
assert.equal(
  conditionOf("<bun_bundler::transpiler::Transpiler>::print"),
  `build:resolver ${transpiles} p:Bun.resolve p:Bun.resolveSync p:Bun.FileSystemRouter q:preload`,
);
for (const name of [
  "<bun_js_parser::parser::Parser>::parse",
  "bun_js_printer::print_ast",
  "bun_runtime::jsc_hooks::transpile_file::<false>",
  "bun_runtime::api::js_transpiler::clone_macro_map",
  "bun_js_printer::print_json::<&mut bun_js_printer::Writer<bun_js_printer::BufferWriter>>",
  "<bun_js_printer::__gated_printer::Printer<&mut bun_js_printer::Writer<bun_js_printer::BufferWriter>>>::print_expr",
])
  assert.equal(conditionOf(name), transpiles, name);
for (const name of ["lk_module_mock_redirect", "module_mock_install"])
  assert.equal(conditionOf(name), "p:Bun.plugin", name);
for (const name of [
  "<bun_runtime::cli::test_command::TestCommand>::exec",
  "Bun__preExecutionBootstrap",
  "lokma_command_line_use",
])
  assert.match(conditionOf(name), /^never:[\w-]+$/, name);
for (const name of [
  "bindgen_WebSocket_constructWebSocket",
  "bindgen_WebSocket_constructWebSocket.llvm.123",
  "<bun_runtime::webcore::websocket::WebSocket>::create",
])
  assert.equal(conditionOf(name), "n:WebSocket m:ws m:undici", name);
assert.equal(conditionOf("bindgen_WebSocket_jsWebSocketPrototypeFunction_send"), "always");
const holdsLargeData = conditionOf("lokma_highway_use_fast");
assert.ok(["p:Bun.serve", "m:node:fs", "g:fetch"].every(word => holdsLargeData.split(" ").includes(word)));
for (const name of ["bun::N_AVX3::IndexOfCharImpl(", "bun::N_AVX3_DL::Crc32(", "bun::N_AVX3_ZEN4::MemMemImpl("])
  assert.equal(conditionOf(name), holdsLargeData, name);
assert.equal(conditionOf("bun::N_AVX2::MemMemImpl("), "always");
for (const [condition, names] of [
  ["never:/bun:info", ["<bun_runtime::server::NewServer<false>>::on_bun_info_request"]],
  [
    "never:HTML-files-as-routes-of-Bun.serve",
    [
      "<bun_runtime::server::html_bundle::Route>::on_any_request",
      "<bun_runtime::server::server_body::ServePlugins>::get_or_start_load",
    ],
  ],
  [
    "build:options",
    [
      "lokma_options_use",
      "bun_runtime::cli::command::create_context_data",
      "bun_runtime::cli::arguments::parse",
      "<bun_clap::streaming::StreamingClap>::next",
      "bun_runtime::cli::compile_options::reject_unknown_flags",
      "bun_runtime::cli::compile_options::suggest",
      "bun_runtime::cli::compile_options::exit_with_message",
      "bun_runtime::cli::compile_command::printing::print_error_and_notes",
      "bun_runtime::cli::apply_watch_mode_flags",
    ],
  ],
  [
    "p:Bun.s3 p:Bun.S3Client q:s3 q:S3Client",
    [
      "<bun_s3_signing::credentials::S3Credentials>::sign",
      "<bun_runtime::webcore::__s3_multipart::NetworkSink>::take_step",
      "bun_runtime::webcore::__s3_client::upload",
    ],
  ],
  ["never:the-command-line-of-Bun", ["bun_runtime::cli::arguments::parse_build_command_options"]],
  ["p:process.stderr", ["lk_stream_of_errors_use"]],
  [
    "always",
    [
      "<bun_uws_sys::h3::Endpoint>::stop",
      "<bun_uws_sys::h3::Endpoint>::app",
      "<bun_uws_sys::h3::Endpoint>::listener",
    ],
  ],
  ["q:http3 q:h3 m:node:quic", ["<bun_uws_sys::h3::Endpoint>::listen", "uws_h3_app_close"]],
  [
    "p:Bun.Archive m:node:zlib",
    [
      "bun_runtime::api::archive::error_to_js",
      "bun_runtime::api::archive::dos_time_to_ms",
      "bun_runtime::api::archive::ms_to_dos_time",
    ],
  ],
  ["p:Bun.Archive", ["<bun_runtime::api::archive::Archive>::write_to_blob"]],
  ["always", ["<bun_deflate::lanes::Lanes>::decode", "bun_deflate::format::offset_slot"]],
  [
    "q:h2 q:http2 m:node:http2 q:http3 q:h3 m:node:quic",
    ["bun_http::h2_client::dispatch::is_malformed_response_field"],
  ],
  ["q:h2 q:http2 m:node:http2", ["bun_http::h2_client::dispatch::parse_frames", "lokma_http2_use", "uws_h2_create_app"]],
  [
    "q:perMessageDeflate n:WebSocket m:ws m:undici",
    ["lokma_compression_use", "<bun_websocket::deflate::Deflate>::new"],
  ],
  [conditionOf("us_internal_ssl_attach"), ["lokma_tls_use", "<bun_http::ssl_config::SSLConfig>::as_usockets", "SSL_new"]],
  [conditionOf("<bun_brotli::encoder::Encoder>::compress"), ["lokma_packers_use", "bun_zstd::compress_append", "<bun_deflate::encoder::parser::Parser>::parse"]],
  ["m:node:cluster p:process.channel.handle", ["lokma_channel_use"]],
  [conditionOf("lk_profiler_sample_from_start"), ["lk_profiler_use"]],
  ["build:options", ["bun_runtime::cli::compile_options::exit_with_error", "<bun_runtime::cli::compile_options::OptionError>::write_message"]],
  [conditionOf("<bun_bundler::transpiler::Transpiler>::init"), ["bun_bundler::transpiler::Transpiler>"]],
  [conditionOf("bun_http::http_thread::init"), ["lokma_fetch_use"]],
  [conditionOf("bun_runtime::jsc_hooks::begin_preloads"), ["lokma_preloads_use"]],
  ["g:Bun p:process.mainModule", ["lk_bun_object_use", "createBunObject"]],
  ["g:File m:node:buffer", ["lk_file_class_use", "createJSDOMFileConstructor"]],
  ["g:crypto m:node:crypto", ["lk_crypto_use", "CryptoObject__create"]],
  [conditionOf("bun_sourcemap::mapping::parse"), ["lokma_source_maps_use"]],
  [conditionOf("bun_bundler::defines::insert_define"), ["lokma_transpiler_use"]],
  ["q:reactCompiler", ["lokma_react_compiler_use", "bun_react_compiler::program::maybe_compile_pending"]],
  ["always", ["bun_react_compiler::lokma_left_out::is_left_out", "bun_react_compiler::program::finish", "<bun_react_compiler::program::ReactCompilerState>::may_compile"]],
  ["w:localeCompare g:Intl q:reactCompiler", ["lk_collation_use", "collation_locale_compare", "bun_icu::bun_collation::compare::<u8>"]],
] as const)
  for (const name of names) assert.equal(conditionOf(name), condition, name);
for (const name of ["Zig__GlobalObject__utilInspectFunction", "mod:internal:util/inspect", "mod:stylizeWithNoColor"]) {
  const words = conditionOf(name)?.split(" ") ?? [];
  for (const word of ["g:URL", "m:node:events", "p:Bun.inspect"]) assert.ok(words.includes(word), `${word} of ${name}`);
  for (const word of ["q:on", "q:once", "q:custom"]) assert.ok(!words.includes(word), `${word} of ${name}`);
}

assert.ok(conditionOf("<bun_deflate::encoder::parser::Parser>::parse")?.startsWith("q:compress "));
for (const name of ["<bun_http::ssl_config::Builder>::build", "<bun_http::ssl_config::SSLConfig>::as_usockets"])
  for (const word of ["q:tls", "m:node:tls", "m:node:https", "g:fetch"])
    assert.ok(conditionOf(name)?.split(" ").includes(word), `${word} of ${name}`);

for (const name of [
  "bun_runtime::cli::lokma_compile::apply_api_defaults",
  "bun_runtime::test_runner::jest::compiled_entry_point_imports_vitest",
])
  assert.equal(conditionOf(name), "always", `${name} goes with its caller, where a link has it alone`);
assert.equal(conditionOf("bun_runtime::cli::lokma_compile::run"), "never:the-command-line-of-Bun");
assert.equal(conditionOf("bun_runtime::test_runner::jest::on_unhandled_rejection"), "never:the-development-server-or-the-test-runner");

const output = process.argv[2]!;
mkdirSync(output, { recursive: true });

function piecesOf(body: string): Piece[] {
  const text = `(function(){${body};return {}})`;
  const path = join(output, "texts.c");
  writeFileSync(
    path,
    `static const char module_0[] =\n${JSON.stringify(text)};\n{ "node:test", 0, ${text.length}, module_0, 0, 0 },\n`,
  );
  return readBuiltins(path)[0]!.pieces;
}

const declaring = (pieces: Piece[], name: string) => pieces.find(piece => piece.declares.includes(name))!;

const classes = piecesOf(
  "var get, set, count, other;" +
    "class Session{static{get=function(session){return session};[set]=[1]}static limit=count++;" +
    "run(){other=1}}" +
    "class Plain{static size=1}",
);
assert.deepEqual(declaring(classes, "Session").sets, ["get", "set", "count"]);
assert.ok(declaring(classes, "Session").own.includes("get"));
assert.deepEqual(declaring(classes, "Plain").sets, []);

const values = piecesOf(
  [
    "var computed={[make()]:1}",
    "var method={[make()](){}}",
    "var accessor={get[make()](){return 1}}",
    "var extending=class extends make(){}",
    "var block=class{static{make()}}",
    "var field=class{static x=make()}",
    "var member=class{[make()](){}}",
    "var symbol={[Symbol.iterator]:1,[kName](){}}",
    "var simple=class extends Base{static x=1;y=make();run(){make()}}",
  ].join(";"),
);
const bound = piecesOf("const {0:first,1:second}=$lazy(3);const {a,b}=$require(4);const {c,d}=$");
assert.equal(bound.filter(({ text }) => text.includes("$lazy(3)")).length, 1);
const shared = bound.find(({ text }) => text.endsWith("=$lazy(3);"))!.declares[0]!;
assert.deepEqual(declaring(bound, "second").own, [shared]);
assert.equal(declaring(bound, "second").text, `const {1:second}=${shared};`);
assert.equal(declaring(bound, "b").text, "const {b}=$require(4);");
assert.equal(declaring(bound, "d").text, "const {d}=$;");
const prototype = piecesOf("function Url(){}$assignPrototype(Url,{});$assignPrototype(make(),{})");
assert.deepEqual(
  prototype.filter(piece => piece.text.includes("$assignPrototype")).map(piece => [piece.always, piece.prepares]),
  [
    [false, ["Url"]],
    [true, []],
  ],
);
for (const name of ["computed", "method", "accessor", "extending", "block", "field", "member"])
  assert.ok(declaring(values, name).always, `${name} always stays`);
for (const name of ["symbol", "simple"]) assert.ok(!declaring(values, name).always, `${name} can be left out`);
assert.equal(conditionOf("_Unwind_Backtrace\nobj:/usr/lib/gcc/x86_64-linux-gnu/12/libgcc_eh.a(unwind-dw2.o)"), "never:the-unwinder");
