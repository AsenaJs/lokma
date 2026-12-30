/**
 * What a program needs of the runtime, as rules that hold for every program: `src/lokma/cut` only follows them.
 *
 * There are nodes and words. A node is a section of the runtime, a row of a table of names, a built-in module, or a piece
 * of one. A node that stays lets others stay, and brings words with it. A word is a name with what it is a name of, and a
 * condition lets a node stay when another one stays **and** one of some words is known. A program adds the words that it
 * uses itself.
 *
 * | Word | Known when |
 * |---|---|
 * | `w:emit` | the program or JavaScript that stays has the word anywhere |
 * | `q:http2` | the program itself has the word anywhere |
 * | `g:fetch`, `g:*` | it is used as a global |
 * | `n:WebSocket`, `n:*` | the same, but in a built-in module only where it reads the native one, and in the program only if more than its constants are read |
 * | `p:Bun.serve`, `p:Bun.*` | it is read from `Bun`, `process` or `console` |
 * | `b:toClass` | a built-in module uses `$toClass` |
 * | `x:node:fs:readFile`, `x:node:fs:*` | it is taken from what a built-in module exports |
 * | `i:fs`, `i:*` | the program imports the module |
 * | `m:node:fs` | the built-in module stays |
 * | `task:12`, `timer:3`, `poll:5` | code that stays makes a task, a timer or a file poll with the tag (`src/lokma/marks`) |
 * | `build:sourcemap` | the program was built with it (`src/runtime/cli/lokma_cut.rs`) |
 * | `build:computed` | the program loads a module by a name that it computes |
 * | `build:files` | it can load a file from disk: by such a name, or by a path that it writes out |
 * | `build:texts` | the built-in modules of the runtime are texts |
 * | `locale:de`, `locale:*` | the program can ask for this language, or for any (`src/lokma/cut/languages.rs`) |
 * | `locale:any` | it asks for something that needs ICU |
 * | `build:serves` | an entry point exports something that `bun:main` may serve |
 */
import { spawnSync } from "node:child_process";
import { readFileSync } from "node:fs";
import { BuildError } from "../error.ts";
import { nodeAt, type SectionGraph } from "../trim/graph.ts";
import { armsInArm64, methodsCalledInArm64 } from "./cut-arm64.ts";
import { readBuiltins, type Builtin, type Member, type Uses } from "./cut-pieces.ts";
import {
  armsIn,
  classOfConstructor,
  globalsIn,
  hasRegularExpression,
  identifiers,
  methodsCalledIn,
  nameInError,
  otherNamesIn,
  pathsIn,
  takenIn,
  takersIn,
} from "./cut-text.ts";
import type { LinkedBytes, Reference } from "./cut-tables.ts";

/**
 * What a function reads only if something else has brought it. The printer of warnings asks first: without `process.stderr`,
 * which has all streams behind it, a warning goes to the file of errors (`lk_process_writes_warnings_itself`).
 */
const notBroughtBy = new Map([["process.stderr", /\bcreateOnWarning\(processObject,/]]);

/** Bits of a section. The numbers are those of `src/lokma/cut/rules.rs`. */
export const SectionFlag = {
  /** Every program has it. */
  Root: 1,
  /** Its references let nothing stay by themselves, only the rules do. */
  Explicit: 2,
  /** A reference from it to what is left out becomes zero. */
  Zeroed: 4,
  /** A function that it refers to and that is left out throws an error that can be caught. */
  Named: 8,
  /** One of `silentFunctions`: what stands in its place does nothing. */
  Silent: 16,
  /**
   * It never reads the data that it refers to and that is left out: a question for a class that nothing makes, or the arm
   * of a task that nothing makes. The table of addresses reads nothing by itself: code that loads an entry has a reference to
   * what the entry leads to, so data that is left out has no reader there. A program with any other code that refers to such data is not built (`check_data` in
   * `src/lokma/cut/compact.rs`), because it would read zeros and take them for an answer.
   */
  ReadsNoLeftOutData: 32,
} as const;

export interface Condition {
  holder: number;
  words: number[];
  target: number;
}

export interface Rules {
  words: string[];
  flags: Uint8Array;
  nodeCount: number;
  /** What a node lets stay, beside the references of a section that is not explicit. */
  edges: Map<number, Set<number>>;
  learns: Map<number, Set<number>>;
  conditions: Condition[];
  /** A node that stays only when one of the words is known, whatever refers to it. Without a word it never stays. */
  guards: Map<number, number[]>;
  /** The word among those of a guard that an error names: the first of its line in `conditions.txt` that a program can have. */
  wordsToKeep: Map<number, number>;
  /** For a function that a program can name, what an error says of it: `nameInError` of it. */
  names: Map<number, string>;
  builtins: BuiltinRule[];
  /** Whether the rows of the built-in modules have bytecode, and not the texts that LOKMA_BUILTIN_TEXTS=1 keeps. */
  hasBytecode: boolean;
  /** For a removable feature (`src/trim/features/bun.def`), the functions that do its work. It is gone where none stays. */
  features: Map<string, number[]>;
  /** What stands in the place of what is left out: `src/quickjs/glue/cut.c`. */
  stubs: { call: number; throw: number; nothing: number; data: number };
}

export interface BuiltinRule {
  builtin: Builtin;
  node: number;
  /** The table and the number of the row in it. */
  table: number;
  row: number;
  pieces: { node: number; members: number[]; hidden: number[][] }[];
}

type TableKind =
  | "properties"
  | "classes"
  | "functions"
  | "bindings"
  | "natives"
  | "native modules"
  | "builtins"
  | "class list"
  | "members"
  | "repl";

interface TableShape {
  kind: TableKind;
  stride: number;
  /** What the words of its rows start with. */
  prefix: string;
}

interface Row {
  node: number;
  name: string | undefined;
  /** `kind` of an `LkLazyProperty` or a `BindgenProperty`. */
  kind: number;
  /** `key` of a `BindgenProperty`: the property has a symbol. */
  key: number;
  fields: { at: number; reference: Reference; text: string | undefined }[];
}

const lazyBuiltinModule = 4;
const lazyBuiltinFunctions = [5, 6];
const bindgenBuiltin = 5;
const bindgenAlias = 6;
/**
 * Properties with a getter. `console.log` of an object reads them all, and no text of the program has their names. It takes
 * a getter that throws for `undefined`, so one that was left out would print a wrong value without an error.
 */
const bindgenAccessors = [1, 2];
/** Native code that uses by itself what other programs name: whoever reaches it has the word, and all that stays with it. */
const bringsWord: [pattern: RegExp, word: string][] = [
  [/^<bun_runtime::webview::chrome_socket::ChromeSocket>::connect$/, "n:WebSocket"],
];
/**
 * A piece of a built-in module that needs another module, which `conditions.txt` guards, brings that module along: it has
 * the word `need:` and its name. So no piece depends on a word that something beside it happens to have.
 *
 * These are left out on purpose, each with the module that it does not bring. An entry needs a reason: nothing calls the
 * module from there unless something else has brought it.
 *
 * - `codecDelivered` hands a result of native code to `internal:webstreams/codec`, and only a codec that this module has
 *   made gets one. The piece itself is in every program with web streams, and the module would cost a small server almost
 *   2 MB.
 * - `createOnWarning` formats a warning with `internal:util/inspect` only if the channel `console.error` has a subscriber.
 *   Only `node:diagnostics_channel` can give it one, and that module is a word of the line that guards the other. The piece
 *   is in every program with a timer or `process.on`, and the module would cost each of them 1.5 MB.
 */
const broughtByOthers: { piece: [module: string, start: string]; needs: string }[] = [
  { piece: ["internal:webstreams/entry", "codecDelivered"], needs: "internal:webstreams/codec" },
  { piece: ["createOnWarning", "(function("], needs: "internal:util/inspect" },
];
/** Static accessors that look like a value: whoever prints the class reads them. */
const readByPrinting = new Set(["supportedEntryTypes"]);

const objectOf: Record<string, string> = {
  bun_object_table: "p:Bun.",
  process_table: "p:process.",
  process_of_main_thread: "p:process.",
  vm_console_properties: "p:console.",
  vm_console_functions: "p:console.",
  vm_globals: "g:",
  vm_more_globals: "g:",
  "lk_intl_define.intl": "g:",
  "lk_wasm_define.webassembly": "g:",
  "vm_define_natives.natives": "g:",
};

const engineFunctionLists =
  /^(intl_format_(number|bigint|date|string)_functions|lk_temporal_define_date\.temporal_date_functions)$/;

const calledMembers = new Set(["inspect", "toLocaleString", "toString"]);

/**
 * What a folder of ICU's data is there for: an item of it stays when its language does and the program itself has one of
 * these names. An item without a folder stays with its language.
 */
const dateNames = ["toLocaleString", "toLocaleDateString", "toLocaleTimeString", "DateTimeFormat"];
const numberNames = ["toLocaleString", "NumberFormat", "DurationFormat"];
const formatNames = [...new Set([...dateNames, ...numberNames, "RelativeTimeFormat", "PluralRules"])];
/** Zone names have the names of regions and languages in them, and are capitalized like those of `DisplayNames`. */
const displayNames = ["DisplayNames", "timeZoneName", "timeStyle"];
const folderNames: Record<string, string[]> = {
  brkitr: ["Segmenter", ...displayNames],
  coll: ["localeCompare", "Collator", "getCollations", "supportedValuesOf"],
  curr: [...formatNames, "DisplayNames", "getHourCycles"],
  lang: displayNames,
  rbnf: formatNames,
  region: displayNames,
  unit: numberNames,
  zone: dateNames,
};

/** The names one of which an item of ICU's data needs, or `undefined` if it needs none. */
export function namesForItem(item: string): string[] | undefined {
  if (item.endsWith(".dict")) return ["Segmenter"];
  const slash = item.indexOf("/");
  return slash < 0 ? undefined : folderNames[item.slice(0, slash)];
}

const glue = /(^|\/)lokma(\.c)?\.o$/;
/** They only ask whether a value has a class. No value has one that nothing makes. */
const asksForClass =
  /^Bun__Bindgen__\w+__(fromJS|fromJSDirect|isInstance|memoryCost|estimatedSize|finalize|visit\w*)$|^bindgen_\w+_js\w+Prototype(Function|Getter|Setter)_|^jsFunctionInherits$|^bindgen_(class_of|is_instance)/;
/**
 * The release of a value. None is left out, only what it calls: one without anything in it is released as in the whole
 * runtime, and one that no program should have runs into a stub that says its part.
 */
export const isRelease = /^core::ptr::drop_glue::<|^core::mem::drop::<| as core::ops::drop::Drop>::drop/;
/** Functions that only say that a part is there. One that shares its code with another function would not be left out. */
const saysThatPartIsThere = /^lokma_\w+_use(_fast)?$|^lk_\w+_use$/;
/**
 * Everything whose stub does nothing and says nothing. The first ones answer whether a part is there, and whoever asks says
 * the sentence. A name that is not here ends the build, and so does one that no function has.
 */
export const silentFunctions = new Set([
  "lk_bun_object_use",
  "lk_collation_use",
  "lk_crypto_use",
  "lk_file_class_use",
  "lk_node_vm_name_sources",
  "lk_parser_use",
  "lk_profiler_use",
  "lk_stream_of_errors_use",
  "lk_temporal_use",
  "lokma_bundler_use",
  "lokma_channel_use",
  "lokma_clone_use",
  "lokma_columns_use",
  "lokma_command_line_use",
  "lokma_compression_use",
  "lokma_data_files_use",
  "lokma_fetch_use",
  "lokma_highway_use_fast",
  "lokma_http2_use",
  "lokma_icu_use",
  "lokma_options_use",
  "lokma_packers_use",
  "lokma_preloads_use",
  "lokma_react_compiler_use",
  "lokma_simdutf_use_fast",
  "lokma_source_maps_use",
  "lokma_tls_use",
  "lokma_transpiler_use",
  "lokma_zones_use",
  "lokma_tell_error",
  "JS_AddIntrinsicRegExp",
  "bun_jsc::bytecode_order_recorder::write_at_exit",
  "bun_jsc::node_compile_cache::persist_now",
  "bun_jsc::node_compile_cache::persist_pass",
  "bun_runtime::cli::run_command::start_profilers",
  "bun_runtime::napi::napi_body::fix_dead_code_elimination",
  "<bun_jsc::virtual_machine::VirtualMachine>::write_profiles",
]);
/**
 * What walks the stack for exceptions of C++ and for backtraces of Rust. It reads the unwind tables, which no runtime has, so it
 * finds the end of the stack at the first frame. A stub that does nothing says the same: a backtrace is empty, and `throw` goes on
 * to `std::terminate`. The linker places each object of it as one section with many names.
 */
export const unwinder = /[/]libgcc_eh\.a\b/;
/** Code that the compiler found in several functions and made one of. */
const outlined = /^OUTLINED_FUNCTION_\d+$/;
/** One object for each kind of processor, which has all methods whether the program calls them or not. */
const simdutf = {
  table: /^vtable for simdutf::\w+::\w*implementation\w*$/,
  callers: /\bsimdutf(::|__)|^lokma_simdutf_/,
  givers: /\bsimdutf::(\w+::)*(get_\w*implementations?|builtin_implementation|get_\w+_singleton)\b/,
};
/** An executable with a program in it runs no command. */
const start = "bun_runtime::cli::command::start";
const commands =
  /::exec_|bun_create|bun_info|getcompletes|print_version|print_revision|HelpCommand|::which|load_program_file/;
const dispatchers: [name: string, word: string, onlyMarked?: boolean][] = [
  ["bun_runtime::dispatch::run_task", "task:"],
  ["bun_jsc.__bun_release_task_unrun", "task:"],
  ["bun_runtime::dispatch::fire_timer", "timer:"],
  ["bun_io.__bun_run_io", "poll:", true],
];
const marks: Record<string, string> = {
  lokma_made_task: "task:",
  lokma_made_timer: "timer:",
  lokma_made_poll: "poll:",
};

function shapeOf(label: string, size: number): TableShape | undefined {
  const prefix = objectOf[label];
  if (label === "vm_console_functions") return { kind: "functions", stride: 16, prefix: prefix! };
  if (engineFunctionLists.test(label)) return { kind: "functions", stride: 32, prefix: "w:" };
  if (/^node_buffer_(prototype|constructor)_members$/.test(label)) return { kind: "members", stride: 32, prefix: "w:" };
  if (prefix !== undefined) return { kind: "properties", stride: 32, prefix };
  if (label === "vm_module_globals") return { kind: "repl", stride: 32, prefix: "" };
  if (/^bindgen_.*_(prototype|constructor|functions|own|properties)$/.test(label) && size % 32 === 0)
    return { kind: "classes", stride: 32, prefix: "w:" };
  if (label === "builtins_host_functions") return { kind: "bindings", stride: 24, prefix: "b:" };
  if (label === "lk_natives") return { kind: "natives", stride: 32, prefix: "" };
  if (label === "lk_native_modules") return { kind: "native modules", stride: 16, prefix: "" };
  if (label === "lk_builtin_modules" || label === "lk_builtin_functions")
    return { kind: "builtins", stride: 40, prefix: "" };
  if (label === "bindgen_generated_classes") return { kind: "class list", stride: 8, prefix: "" };
  return undefined;
}

export interface RuleInput {
  graph: SectionGraph;
  linked: LinkedBytes;
  references: Reference[][];
  executable: string;
  /** `lokma_builtin_texts.c` of the build. */
  texts: string;
  /** `src/quickjs/glue/asked.tsv`. */
  asked: string;
  /** `src/lokma/cut/conditions.txt`. */
  guards: string;
  demangle: (names: string[]) => string[];
  disassembler: string;
}

class RuleBuilder {
  readonly #graph: SectionGraph;
  readonly #linked: LinkedBytes;
  readonly #references: Reference[][];
  readonly #label: string[];
  readonly #demangled: string[];
  /** Every name of a section: the linker makes one of functions that are equal, and it is what all of them were. */
  readonly #allNames: string[][];
  readonly #tables = new Map<number, { shape: TableShape; rows: Row[] }>();
  readonly #byLabel = new Map<string, number>();
  readonly #words = new Map<string, number>();
  readonly #flags: Uint8Array;
  readonly #edges = new Map<number, Set<number>>();
  readonly #learns = new Map<number, Set<number>>();
  readonly #conditions: Condition[] = [];
  readonly #guards = new Map<number, number[]>();
  readonly #wordsToKeep = new Map<number, number>();
  readonly #names = new Map<number, { name: string; prefix: string }>();
  readonly #builtins = new Map<string, BuiltinRule>();
  /** Functions of the built-in modules that take `process` or `Bun` as a parameter of that name. */
  readonly #takers = new Set<string>();
  /** Those of `silentFunctions` that the runtime has. */
  readonly #silent = new Set<string>();
  readonly #builtinByName = new Map<string, BuiltinRule>();
  #nodeCount: number;

  constructor(readonly input: RuleInput) {
    const { graph, linked, references, demangle } = input;
    this.#graph = graph;
    this.#linked = linked;
    this.#references = references;
    this.#nodeCount = graph.count;
    this.#flags = new Uint8Array(graph.count);
    const named = graph.names.map(list => list.filter(name => name !== ""));
    this.#label = named.map((names, node) => names[0] ?? graph.section[node]!);
    this.#demangled = demangle(this.#label);
    const names = named.map((own, node) => [
      ...new Set([this.#label[node]!, ...own, ...(graph.aliases.get(node) ?? []).map(([, name]) => name)]),
    ]);
    demangle(names.flat());
    this.#allNames = names.map(list => demangle(list).map(name => name.replace(/ \(\.llvm\.\d+\)$/, "")));
    graph.names.forEach((names, node) => {
      for (const name of names) if (!this.#byLabel.has(name)) this.#byLabel.set(name, node);
    });
  }

  build(): Rules {
    const { graph } = this;
    this.#readTables();
    this.#addBuiltins(readBuiltins(this.input.texts));
    const loads = this.#readAsked();
    for (let node = 0; node < graph.count; node++) {
      if (graph.isRoot[node]) this.#flags[node]! |= SectionFlag.Root;
      if (graph.output[node] === ".got") this.#flags[node]! |= SectionFlag.Explicit | SectionFlag.ReadsNoLeftOutData;
      if (this.#isCode(node)) this.#noteSilent(node);
      if (graph.isExported[node] && !graph.isRoot[node])
        this.#when(this.#always(), ["p:process.dlopen", "p:process.*", "g:*", "i:bun:ffi", "i:*"], node);
      for (const { mark } of this.#references[node]!) {
        const prefix = mark && marks[mark.name];
        if (prefix !== undefined) this.#learn(node, prefix + mark!.number);
      }
    }
    const gone = [...silentFunctions].filter(name => !this.#silent.has(name));
    if (gone.length > 0) this.#fail(`no function has the name ${gone.join(", ")} of \`silentFunctions\``);
    for (const [node, table] of this.#tables) this.#addRows(node, table.shape, table.rows);
    this.#checkClassesByNumber();
    this.#addQuestionsForClasses();
    this.#addNativeLoads(loads);
    this.#addAliases();
    this.#addLanguages();
    if (!this.#hasBytecode()) this.#learn(this.#always(), "build:texts");
    this.#addStart();
    for (const [name, prefix, onlyMarked] of dispatchers) this.#addDispatcher(name, prefix, onlyMarked);
    this.#addMethodTables(simdutf);
    this.#addGuards();
    return this.#finish();
  }

  #noteSilent(node: number): void {
    if (unwinder.test(this.#graph.object[node]!)) {
      this.#flags[node]! |= SectionFlag.Silent;
      return;
    }
    const names = [...new Set(this.#allNames[node])];
    const silent = names.filter(name => silentFunctions.has(name) || saysThatPartIsThere.test(name));
    if (silent.length === 0) return;
    if (names.length > 1) this.#fail(`one function has the names ${names.join(", ")}: the linker found the same code`);
    if (!silentFunctions.has(silent[0]!)) this.#fail(`${silent[0]} says that a part is there and is not in \`silentFunctions\``);
    this.#silent.add(silent[0]!);
    this.#flags[node]! |= SectionFlag.Silent;
  }

  get graph(): SectionGraph {
    return this.#graph;
  }

  /**
   * Rust asks for the constructor of a class by the number of the class, which no linker sees. `get_constructor` therefore
   * refers to the class as well (`src/codegen/bindgen-emit.ts`), and so the class stays with whoever asks for it. Where the
   * compiler moved the question into a function of its own, its callers refer to the class.
   */
  #checkClassesByNumber(): void {
    const asked = this.#byLabel.get("Bun__Bindgen__constructorForClass");
    if (asked === undefined) this.#fail("the runtime has no function `Bun__Bindgen__constructorForClass`");
    const asking = new Set([asked]);
    for (const node of asking)
      this.#references.forEach((references, from) => {
        if (outlined.test(this.#label[from]!) && references.some(({ target }) => target === node)) asking.add(from);
      });
    this.#references.forEach((references, node) => {
      if (asking.has(node)) return;
      const questions = references.filter(({ target }) => asking.has(target)).length;
      const classes = references.filter(({ target }) => this.#label[target]!.startsWith("bindgen_class_")).length;
      if (questions > classes) this.#fail(`${this.#label[node]} asks for a class by its number and does not refer to it`);
    });
  }

  #isCode(node: number): boolean {
    return this.#graph.output[node] === ".text";
  }

  #node(): number {
    return this.#nodeCount++;
  }

  #word(word: string): number {
    let number = this.#words.get(word);
    if (number === undefined) this.#words.set(word, (number = this.#words.size));
    return number;
  }

  #edge(from: number, to: number): void {
    const targets = this.#edges.get(from);
    if (targets === undefined) this.#edges.set(from, new Set([to]));
    else targets.add(to);
  }

  #learn(node: number, word: string): void {
    const words = this.#learns.get(node);
    if (words === undefined) this.#learns.set(node, new Set([this.#word(word)]));
    else words.add(this.#word(word));
  }

  #when(holder: number, words: string[], target: number): void {
    this.#conditions.push({ holder, words: words.map(word => this.#word(word)), target });
  }

  /** A node that every program has. */
  #always(): number {
    return this.#byLabel.get("main") ?? this.#fail("the runtime has no function `main`");
  }

  #fail(message: string): never {
    throw new BuildError(`rules for a cut: ${message}`);
  }

  /** The text at an address, if one stands there. */
  #textAt(address: number): string | undefined {
    const section = this.#linked.at(address);
    if (section?.bytes === undefined || (section.flags & 4) !== 0) return undefined;
    const start = address - section.address;
    const end = section.bytes.indexOf(0, start);
    const text = end < 0 ? "" : section.bytes.toString("latin1", start, end);
    return /^[\x20-\x7e]+$/.test(text) ? text : undefined;
  }

  /** Where a reference leads. For a distance, as an instruction of x64 means it that ends behind its four bytes. */
  #addressOf(node: number, { offset, kind, target, addend }: Reference): number | undefined {
    if (kind === 6) return this.#graph.address[target]! + (addend ?? 0);
    const place = this.#graph.address[node]! + offset;
    const section = this.#linked.at(place);
    if (section?.bytes === undefined) return undefined;
    const at = place - section.address;
    if (kind === 0) return Number(section.bytes.readBigUInt64LE(at));
    if (kind === 1) return section.bytes.readUInt32LE(at);
    if (kind === 2) return place + (this.#graph.isArm64 ? 0 : 4) + section.bytes.readInt32LE(at);
    return undefined;
  }

  #readTables(): void {
    const { graph } = this;
    for (let node = 0; node < graph.count; node++) {
      if (this.#isCode(node)) continue;
      const shape = shapeOf(this.#label[node]!, graph.size[node]!);
      if (shape === undefined) continue;
      const rows = Array.from({ length: Math.floor(graph.size[node]! / shape.stride) }, (_, row): Row => {
        const start = graph.address[node]! + row * shape.stride;
        const section = this.#linked.at(start)!;
        const byte = (at: number) => section.bytes?.[start - section.address + at] ?? 0;
        return { node: this.#node(), name: undefined, kind: byte(8), key: byte(9), fields: [] };
      });
      for (const reference of this.#references[node]!) {
        const row = rows[Math.floor(reference.offset / shape.stride)];
        if (row === undefined) this.#fail(`${this.#label[node]} has a reference behind its rows`);
        const at = reference.offset % shape.stride;
        const text = this.#textAt(this.#addressOf(node, reference) ?? 0);
        if (at === 0 && shape.kind !== "class list") {
          row.name = text;
          this.#edge(node, reference.target);
        } else row.fields.push({ at, reference, text });
      }
      const isList = shape.kind === "class list" || shape.kind === "builtins";
      this.#flags[node]! |= SectionFlag.Explicit | (isList ? SectionFlag.Zeroed : SectionFlag.Named);
      this.#tables.set(node, { shape, rows });
    }
    for (const label of [
      "lk_builtin_modules",
      "lk_builtin_functions",
      "lk_natives",
      "lk_native_modules",
      "bun_object_table",
    ])
      if (!this.#tables.has(this.#byLabel.get(label) ?? -1)) this.#fail(`the runtime has no table ${label}`);
  }

  #rowsOf(label: string): Row[] {
    return this.#tables.get(this.#byLabel.get(label)!)!.rows;
  }

  #addRows(table: number, { kind, prefix }: TableShape, rows: Row[]): void {
    for (const row of rows) {
      for (const { reference, text } of row.fields) {
        const isText = kind === "builtins" && reference.kind === 0 && row.fields[0]!.reference === reference;
        if (kind === "class list" || isText) continue;
        this.#edge(text === undefined ? row.node : table, reference.target);
        if (row.name !== undefined && this.#isCode(reference.target) && !this.#names.has(reference.target))
          this.#names.set(reference.target, { name: kind === "native modules" ? withWay(row.name) : row.name, prefix });
      }
      if (kind === "members") {
        const isBuiltin = !row.fields.some(field => field.at === 16);
        if (row.name === undefined || isBuiltin || calledMembers.has(row.name)) this.#edge(table, row.node);
        else this.#when(table, [prefix + row.name], row.node);
        if (isBuiltin && row.name !== undefined) this.#load(row.node, row.name, ["*"]);
      }
      if (kind === "properties" || kind === "functions" || kind === "bindings" || kind === "classes") {
        const isAlways =
          row.name === undefined ||
          row.name.startsWith("[Symbol.") ||
          (kind === "classes" && readByPrinting.has(row.name)) ||
          (kind === "classes" && (row.key !== 0 || row.kind === bindgenBuiltin)) ||
          (kind === "classes" && bindgenAccessors.includes(row.kind) && !this.#label[table]!.endsWith("_constructor"));
        if (isAlways) this.#edge(table, row.node);
        else
          this.#when(
            table,
            prefix === "w:" || prefix === "b:" ? [prefix + row.name] : [prefix + row.name, prefix + "*"],
            row.node,
          );
      }
      const text = row.fields.find(field => field.text !== undefined)?.text;
      if (text === undefined) continue;
      if (kind === "properties" && (row.kind === lazyBuiltinModule || lazyBuiltinFunctions.includes(row.kind)))
        this.#load(row.node, text, ["*"]);
      if (kind === "classes" && row.kind === bindgenBuiltin) this.#load(row.node, text, ["*"]);
      if (kind === "classes" && row.kind === bindgenAlias)
        for (const other of rows) if (other.name === text) this.#edge(row.node, other.node);
    }
  }

  #addAliases(): void {
    const table = this.#byLabel.get("node_buffer_aliases");
    if (table === undefined) return;
    const texts = [...this.#references[table]!]
      .sort((a, b) => a.offset - b.offset)
      .map(reference => this.#textAt(this.#addressOf(table, reference) ?? 0));
    for (let at = 0; at + 1 < texts.length; at += 2) {
      const [alias, original] = [texts[at], texts[at + 1]];
      if (alias === undefined || original === undefined) this.#fail("an alias of `Buffer` has no text");
      const node = this.#node();
      this.#when(this.#always(), ["w:" + alias], node);
      this.#learn(node, "w:" + original);
    }
  }

  /**
   * The package of ICU's data (`src/icu/sys/lokma_package.rs`). Its tables stay only for a program that asks for
   * something that needs ICU: without them the code finds nothing. The table of a language stays with `locale:` and its
   * code, and an item in a table only with what `namesForItem` says.
   */
  #addLanguages(): void {
    const tables = ["lokma_icu_languages", "lokma_icu_shared", "lokma_icu_dictionary"].map(
      label => this.#byLabel.get(label) ?? this.#fail(`the runtime has no ${label}`),
    );
    for (const node of tables) this.#guards.set(node, [this.#word("locale:any")]);
    const [languages, shared] = tables as [number, number, number];
    this.#flags[languages]! |= SectionFlag.Explicit | SectionFlag.Zeroed;
    for (const { offset, target } of this.#references[languages]!) {
      const code = this.#bytesAt(languages, offset - 4, 4).toString("latin1").replace(/\0+$/, "");
      this.#when(languages, ["locale:" + code, "locale:*"], target);
      this.#addItems(target);
    }
    this.#addItems(shared);
  }

  /** A table of items: a count, then for each the offset to it, its length, the offset to its name and that length. */
  #addItems(table: number): void {
    this.#flags[table]! |= SectionFlag.Explicit | SectionFlag.Zeroed;
    for (const { offset, target } of this.#references[table]!) {
      const record = this.#bytesAt(table, offset, 16);
      const name = this.#bytesAt(table, offset + 8 + record.readInt32LE(8), record.readUInt32LE(12));
      const names = namesForItem(name.toString("latin1"));
      if (names === undefined) this.#edge(table, target);
      else
        this.#when(
          table,
          names.map(one => "q:" + one),
          target,
        );
    }
  }

  #bytesAt(node: number, offset: number, length: number): Buffer {
    const address = this.#graph.address[node]! + offset;
    const section = this.#linked.at(address) ?? this.#fail(`${this.#label[node]} has no bytes`);
    const start = address - section.address;
    return section.bytes?.subarray(start, start + length) ?? this.#fail(`${this.#label[node]} has no bytes`);
  }

  /** `from` loads a built-in module or function by its name and takes `members` of what it exports. */
  #load(from: number, name: string, members: string[]): void {
    const rule = this.#builtinByName.get(name) ?? this.#fail(`native code loads ${name}, and no built-in has that name`);
    this.#edge(from, rule.node);
    if (rule.builtin.kind === "module") for (const member of members) this.#learn(from, `x:${name}:${member}`);
  }

  #addBuiltins(builtins: Builtin[]): void {
    for (const builtin of builtins) {
      const label = `lk_builtin_${builtin.kind}s`;
      const row = this.#rowsOf(label)[builtin.id];
      if (row?.name !== builtin.name)
        this.#fail(`row ${builtin.id} of ${label} is ${row?.name} and not ${builtin.name}`);
      const rule: BuiltinRule = {
        builtin,
        node: row.node,
        table: this.#byLabel.get(label)!,
        row: builtin.id,
        pieces: builtin.pieces.map(piece => ({
          node: this.#node(),
          members: (piece.members ?? []).map(() => this.#node()),
          hidden: [],
        })),
      };
      this.#builtins.set(`${builtin.kind} ${builtin.id}`, rule);
      for (const name of takersIn(builtin.text)) this.#takers.add(name);
      if (!this.#builtinByName.has(builtin.name)) this.#builtinByName.set(builtin.name, rule);
    }
    for (const rule of this.#builtins.values()) this.#addPieces(rule);
    for (const rule of this.#builtins.values()) this.#addFillings(rule);
    for (const rule of this.#builtins.values()) {
      const { kind, name } = rule.builtin;
      this.#learn(rule.node, "m:" + name);
      if (kind !== "module" || name.startsWith("internal:")) continue;
      const word = "i:" + name.replace(/^node:/, "");
      this.#when(this.#always(), [word, "i:*"], rule.node);
      const taken = this.#node();
      this.#when(this.#always(), [word, "i:*"], taken);
      this.#learn(taken, `x:${name}:*`);
    }
    for (const row of this.#rowsOf("lk_native_modules")) {
      if (row.name === undefined) continue;
      this.#learn(row.node, "m:" + row.name);
      this.#when(this.#always(), ["i:" + row.name.replace(/^node:/, ""), "i:*"], row.node);
    }
  }

  /**
   * What the pieces and members of a built-in module let stay: the pieces that declare or set a name that they use, and
   * what they take of other modules. A variable can hold the exports of a module as a whole: what is read from it is taken
   * from that module.
   */
  #addPieces(rule: BuiltinRule): void {
    const { builtin, pieces } = rule;
    const declaring = new Map<string, number[]>();
    const setting = new Map<string, number[]>();
    builtin.pieces.forEach((piece, index) => {
      for (const name of piece.declares) declaring.set(name, [...(declaring.get(name) ?? []), index]);
      for (const name of piece.sets ?? []) setting.set(name, [...(setting.get(name) ?? []), index]);
    });
    const heldBy = builtin.pieces.map(piece =>
      piece.declares.length === 0 || /^(?:var|let|const) ?\{[^=]*\}=\(?\$require\(\d+\)\)?;$/.test(piece.text)
        ? []
        : [...piece.text.matchAll(/\$require\((\d+)\)\)*(?!\)*\??\.)/g)].map(match => Number(match[1])),
    );
    const otherNames = otherNamesIn(builtin.text);
    const use = (node: number, text: string, uses: Uses) => {
      this.#learnText(node, text, uses, otherNames);
      const isHandedOn = text.includes("$={...") || /\$=\(?\$require\(\d+\)\)?;/.test(text);
      const take = (id: number) => {
        const module = this.#builtins.get(`module ${id}`)?.builtin.name;
        if (module === undefined) return;
        if (isHandedOn) this.#learn(node, `x:${module}:*`);
        for (const word of uses.words) this.#learn(node, `x:${module}:${word}`);
      };
      for (const { of, id } of uses.numbered) {
        this.#edge(node, this.#numbered(of, id));
        if (of !== "require") continue;
        take(id);
        const needed = this.#builtins.get(`module ${id}`)?.builtin.name;
        const isBrought = broughtByOthers.some(
          ({ piece: [of, start], needs }) => of === builtin.name && text.startsWith(start) && needs === needed,
        );
        if (needed !== undefined && !isBrought) this.#learn(node, "need:" + needed);
      }
      for (const name of uses.own)
        for (const index of [...(declaring.get(name) ?? []), ...(setting.get(name) ?? [])]) {
          this.#edge(node, pieces[index]!.node);
          heldBy[index]!.forEach(take);
        }
    };
    builtin.pieces.forEach((piece, index) => {
      const { node, members, hidden } = pieces[index]!;
      if (piece.always) this.#edge(rule.node, node);
      use(node, piece.text, piece);
      for (const name of piece.prepares)
        for (const other of declaring.get(name) ?? []) this.#edge(pieces[other]!.node, node);
      piece.members?.forEach((member: Member, number) => {
        const words =
          member.exported === undefined
            ? ["w:" + member.name]
            : [`x:${builtin.name}:${member.exported}`, `x:${builtin.name}:*`];
        this.#when(node, words, members[number]!);
        use(members[number]!, member.text, member);
      });
      for (const name of piece.hides ?? []) hidden.push((declaring.get(name) ?? []).map(other => pieces[other]!.node));
      if (piece.hides !== undefined)
        hidden.push((declaring.get("hideFromStack") ?? []).map(other => pieces[other]!.node));
    });
  }

  /**
   * A module can fill an object that it takes from another one: `_http_server` sets members of `httpServerParts`, which
   * `internal:http` exports and `node:https` reads. Whoever takes the object needs the statement that fills it, and the
   * declarations that load the module with the statement, in each module that stays.
   */
  #addFillings(rule: BuiltinRule): void {
    const { builtin, pieces } = rule;
    const taken = new Map(
      builtin.pieces.flatMap(({ text, declares }) => {
        const from = takenIn(text);
        return from === undefined ? [] : declares.map(name => [name, from] as const);
      }),
    );
    const words = new Set<string>();
    builtin.pieces.forEach((piece, index) => {
      for (const name of piece.prepares) {
        const from = taken.get(name);
        const module = from && this.#builtins.get(`module ${from.id}`)?.builtin.name;
        if (module === undefined) continue;
        const takes = from!.member === undefined ? ["m:" + module] : [from!.member, "*"].map(it => `x:${module}:${it}`);
        this.#when(rule.node, takes, pieces[index]!.node);
        for (const word of takes) words.add(word);
      }
    });
    if (words.size === 0 || builtin.kind !== "module") return;
    for (const other of this.#builtins.values())
      other.builtin.pieces.forEach(({ text }, index) => {
        if (takenIn(text)?.id === builtin.id) this.#when(other.node, [...words], other.pieces[index]!.node);
      });
  }

  #numbered(of: Uses["numbered"][number]["of"], id: number): number {
    const node =
      of === "builtin"
        ? this.#builtins.get(`function ${id}`)?.node
        : of === "lazy"
          ? this.#rowsOf("lk_natives")[id]?.node
          : (this.#builtins.get(`module ${id}`)?.node ??
            this.#rowsOf("lk_native_modules")[id - this.#rowsOf("lk_builtin_modules").length]?.node);
    return node ?? this.#fail(`a built-in module uses $${of}(${id}), which is in no table`);
  }

  /** The words that a text of a built-in module brings. */
  #learnText(node: number, text: string, uses: Uses, otherNames: Map<string, string>): void {
    for (const word of uses.words) {
      this.#learn(node, "w:" + word);
      if (word.startsWith("$")) this.#learn(node, "b:" + word.slice(1));
    }
    const globals = globalsIn(text, uses.words);
    for (const word of globals) this.#learn(node, "g:" + word);
    if (globals.has("*")) this.#learn(node, "n:*");
    if (text.includes('process.binding("constants")')) this.#learn(node, "g:processBindingConstants");
    if (hasRegularExpression(text)) this.#learn(node, "g:RegExp");
    for (const [, name] of text.matchAll(/(?:\$natives|(?<![\w$.])globalThis)\??\.([A-Za-z_$][\w$]*)/g))
      this.#learn(node, "n:" + name);
    for (const path of pathsIn(text, otherNames, this.#takers))
      if (notBroughtBy.get(path)?.test(text) !== true) this.#learn(node, "p:" + path);
  }

  /**
   * The names of modules and functions that native code loads, and words that every program knows. A name that native code
   * asks for on the way from others is known with one of those: `process.exit` calls `process.reallyExit`.
   */
  #readAsked(): Set<string> {
    const loads = new Set<string>();
    for (const line of readFileSync(this.input.asked, "utf8").split("\n").slice(1)) {
      const [kind, name, by] = line.split("\t");
      if (!name) continue;
      if (by !== undefined && by !== "-") {
        const asker = this.#node();
        const words = by.split(" ").flatMap(word => [word, ...allOf(word)]);
        this.#when(this.#always(), words, asker);
        this.#learn(asker, name);
      }
      if (kind === "always") this.#learn(this.#always(), name);
      if (kind === "loads") loads.add(name);
    }
    return loads;
  }

  #textsNear(node: number): Set<string> {
    const texts = new Set<string>();
    const read = (from: number) => {
      for (const reference of this.#references[from]!) {
        const text = this.#isCode(reference.target) ? undefined : this.#textAt(this.#addressOf(from, reference) ?? 0);
        if (text !== undefined) texts.add(text);
      }
    };
    read(node);
    for (const { target } of this.#references[node]!)
      if (!this.#isCode(target) && !this.#tables.has(target) && this.#graph.output[target] === ".rodata") read(target);
    return texts;
  }

  /** What our C code loads: the names of modules in it that `asked.tsv` calls loaded, with every other text as a member. */
  #addNativeLoads(loads: Set<string>): void {
    for (let node = 0; node < this.#graph.count; node++) {
      if (!this.#isCode(node) || !glue.test(this.#graph.object[node]!)) continue;
      const texts = this.#textsNear(node);
      const loaded = [...texts].filter(text => loads.has(text));
      if (loaded.length === 0) continue;
      const members = [...texts].flatMap(text => text.match(identifiers) ?? []);
      for (const name of loaded) {
        const pieces = this.#builtinByName.get(name)?.builtin.pieces ?? [];
        const exported = new Set(pieces.flatMap(piece => piece.members?.flatMap(member => member.exported ?? []) ?? []));
        const taken = members.filter(member => exported.has(member));
        if (this.#label[node] !== "jsFunctionInherits") this.#load(node, name, taken.length === 0 ? ["*"] : taken);
        else if (this.#builtinByName.get(name)?.builtin.kind === "module")
          for (const member of members) this.#learn(node, `x:${name}:${member}`);
      }
    }
  }

  /** Takes a section out of those whose references count by themselves, and gives it those that `counts` names. */
  #makeExplicit(node: number, counts: (reference: Reference) => boolean): void {
    this.#flags[node]! |= SectionFlag.Explicit;
    for (const reference of this.#references[node]!) if (counts(reference)) this.#edge(node, reference.target);
  }

  #addQuestionsForClasses(): void {
    for (let node = 0; node < this.#graph.count; node++)
      if (this.#isCode(node) && asksForClass.test(this.#label[node]!)) {
        this.#makeExplicit(node, ({ target }) => !this.#label[target]!.startsWith("bindgen_class_"));
        this.#flags[node]! |= SectionFlag.ReadsNoLeftOutData;
      }
  }

  #functionNamed(name: string): number {
    const found = this.#demangled.flatMap((demangled, node) =>
      demangled === name && this.#isCode(node) ? [node] : [],
    );
    if (found.length !== 1) this.#fail(`${found.length} functions have the name ${name}`);
    return found[0]!;
  }

  #addStart(): void {
    this.#makeExplicit(this.#functionNamed(start), ({ target }) => !commands.test(this.#demangled[target]!));
  }

  /**
   * An arm of a central `match` over a tag counts when something that stays makes the tag. Which references are an arm's is
   * read from the machine code. One that is not reached from a single arm counts always, and so do all of them where the
   * code does not have the shape that is known.
   */
  #addDispatcher(name: string, prefix: string, onlyMarked = false): void {
    const marked = new Set(
      this.#references.flatMap(references =>
        references.flatMap(({ mark }) => (mark !== undefined && marks[mark.name] === prefix ? [mark.number] : [])),
      ),
    );
    const node = this.#functionNamed(name);
    const arms = armsOf(this.input, this.#linked, this.#graph.address[node]!, this.#graph.size[node]!);
    if (arms === undefined) {
      console.log(`rules for a cut: the arms of ${name} are not known, all of them stay`);
      return;
    }
    const tagsOf = new Map<number, Set<number> | "always">();
    for (const { offset, target } of this.#references[node]!) {
      const tags = arms(this.#graph.address[node]! + offset);
      const before = tagsOf.get(target);
      if (tags === undefined || before === "always" || (onlyMarked && tags.some(tag => !marked.has(tag))))
        tagsOf.set(target, "always");
      else tagsOf.set(target, new Set([...(before ?? []), ...tags]));
    }
    this.#makeExplicit(node, ({ target }) => tagsOf.get(target) === "always");
    this.#flags[node]! |= SectionFlag.ReadsNoLeftOutData;
    for (const [target, tags] of tagsOf)
      if (tags !== "always")
        this.#when(
          node,
          [...tags].map(tag => prefix + tag),
          target,
        );
  }

  /**
   * A method of the classes with these tables counts when code that stays calls its place in the table. The functions that
   * can have an object of these classes are the `callers`, and all that refer to one of the `givers`.
   */
  #addMethodTables({ table, callers, givers }: Record<"table" | "callers" | "givers", RegExp>): void {
    const { graph } = this;
    const nodes = [...this.#demangled.keys()];
    const tables = nodes.filter(node => table.test(this.#demangled[node]!));
    if (tables.length === 0) this.#fail(`no table of methods has a name like ${table.source}`);
    const first = 16;
    for (const node of tables) this.#makeExplicit(node, ({ target }) => !this.#isCode(target));
    const hasName = (node: number, pattern: RegExp) => this.#allNames[node]!.some(name => pattern.test(name));
    for (const node of nodes) {
      if (!this.#isCode(node)) continue;
      const isGiven = this.#references[node]!.some(({ target }) => hasName(target, givers));
      if (!isGiven && !hasName(node, callers)) continue;
      const section = this.#linked.at(graph.address[node]!);
      const start = graph.address[node]! - (section?.address ?? 0);
      if (section?.bytes === undefined) this.#fail(`${this.#demangled[node]} has no code`);
      const places = (graph.isArm64 ? methodsCalledInArm64 : methodsCalledIn)(
        section.bytes.subarray(start, start + graph.size[node]!),
      );
      for (const of of tables)
        for (const { offset, target } of this.#references[of]!)
          if (this.#isCode(target) && places.has(offset - first)) this.#edge(node, target);
    }
  }

  /** `is_bytecode` of the first `LkBuiltin`. */
  #hasBytecode(): boolean {
    const address = this.#graph.address[this.#byLabel.get("lk_builtin_modules")!]! + 36;
    const section = this.#linked.at(address);
    return section?.bytes?.[address - section.address] === 1;
  }

  #addGuards(): void {
    const lines = readFileSync(this.input.guards, "utf8").split("\n");
    const guards = lines.flatMap(line => {
      if (line === "" || line.startsWith("#")) return [];
      const [condition, pattern] = line.split("\t");
      if (!condition || !pattern) this.#fail(`not a condition: ${line}`);
      return [{ condition, pattern: new RegExp(pattern, "m"), matches: 0 }];
    });
    const conditionOf = (subject: string) => {
      const guard = guards.find(({ pattern }) => pattern.test(subject));
      if (guard !== undefined) guard.matches++;
      return guard?.condition ?? "always";
    };
    const brings = new Set<string>();
    const add = (node: number, conditions: string[]) => {
      if (conditions.includes("always")) return;
      const isNever = (condition: string) => /^never(:|$)/.test(condition);
      const never = conditions.find(condition => condition.startsWith("never:"));
      const words = conditions
        .filter(condition => !isNever(condition))
        .flatMap(condition => condition.split(" "));
      const known = new Set(words.flatMap(word => [word, ...allOf(word)]));
      this.#guards.set(
        node,
        [...known].map(word => this.#word(word)),
      );
      const name = never && "no:" + never.slice("never:".length).replaceAll("-", " ");
      const word = words.find(word => !word.startsWith("build:")) ?? words[0] ?? name;
      if (word !== undefined) this.#wordsToKeep.set(node, this.#word(word));
    };
    for (const { node, builtin } of this.#builtins.values()) {
      add(node, [conditionOf("mod:" + builtin.name)]);
      this.#guards.get(node)?.push(this.#word("need:" + builtin.name));
    }
    for (let node = 0; node < this.#graph.count; node++) {
      if (!this.#isCode(node)) continue;
      const object = this.#graph.object[node]!.replace(/^.*[/]obj[/]/, "");
      const names = this.#allNames[node]!;
      const conditions = names.some(name => isRelease.test(name))
        ? ["always"]
        : names.map(name => conditionOf(`${name}\nobj:${object}`));
      add(node, conditions);
      for (const [pattern, word] of bringsWord)
        if (this.#allNames[node]!.some(name => pattern.test(name))) {
          this.#learn(node, word);
          brings.add(word);
        }
      this.#nameConstructor(node);
    }
    for (const [pattern, word] of bringsWord)
      if (!brings.has(word)) console.log(`rules for a cut: nothing has the name ${pattern.source}, which brings ${word}`);
    for (const { pattern, matches } of guards)
      if (matches === 0) console.log(`rules for a cut: nothing fits the condition ${pattern.source.slice(0, 80)}`);
  }

  /**
   * A class whose constants are read stays without its native code, and its constructor can still be reached: it throws
   * with the name of the class where a `n:` word keeps it.
   */
  #nameConstructor(node: number): void {
    const name = this.#allNames[node]!.map(classOfConstructor).find(name => name !== undefined);
    if (name !== undefined && this.#guards.get(node)?.includes(this.#word("n:" + name)))
      this.#names.set(node, { name, prefix: "n:" });
  }

  #findFeatures(): Map<string, number[]> {
    const features = new Map(featureFunctions.map(([name]) => [name, [] as number[]]));
    this.#allNames.forEach((names, node) => {
      if (!this.#isCode(node)) return;
      for (const [feature, pattern] of featureFunctions)
        if (names.some(name => pattern.test(name))) features.get(feature)!.push(node);
    });
    for (const [name, nodes] of features)
      if (nodes.length === 0) this.#fail(`no function has the name that ${name} is known by`);
    return features;
  }

  #finish(): Rules {
    const heard = new Set([
      ...this.#conditions.flatMap(condition => condition.words),
      ...[...this.#guards.values()].flat(),
      ...this.#wordsToKeep.values(),
    ]);
    const words = [...this.#words.keys()];
    const kept = [...this.#words].filter(([, number]) => heard.has(number));
    const renumbered = new Map(kept.map(([, old], number) => [old, number]));
    const renumber = (words: Iterable<number>) => [...words].flatMap(word => renumbered.get(word) ?? []);
    const stub = (name: string) => this.#byLabel.get(name) ?? this.#fail(`the runtime has no ${name}`);
    return {
      words: kept.map(([word]) => word),
      flags: this.#flags,
      nodeCount: this.#nodeCount,
      edges: this.#edges,
      learns: new Map([...this.#learns].map(([node, words]) => [node, new Set(renumber(words))])),
      conditions: this.#conditions.map(condition => ({ ...condition, words: renumber(condition.words) })),
      guards: new Map([...this.#guards].map(([node, words]) => [node, renumber(words)])),
      wordsToKeep: new Map([...this.#wordsToKeep].map(([node, word]) => [node, renumbered.get(word)!])),
      names: new Map(
        [...this.#names].map(([node, { name, prefix }]) => {
          const guard = this.#guards.get(node)?.map(number => words[number]!);
          const error = nameInError(name, prefix, guard);
          const word = words[this.#wordsToKeep.get(node) ?? -1];
          const isWhole = error.includes("\t") || word === undefined || word.startsWith("no:");
          return [node, isWhole ? error : `${error}\t${word}`];
        }),
      ),
      builtins: [...this.#builtins.values()],
      features: this.#findFeatures(),
      hasBytecode: this.#hasBytecode(),
      stubs: {
        call: stub("lokma_cut_call"),
        throw: stub("lokma_cut_throw"),
        nothing: stub("lokma_cut_nothing"),
        data: stub("lokma_cut_data"),
      },
    };
  }
}

/**
 * The guards of these features answer without their functions, or throw an error that can be caught, once a cut has marked
 * them as gone (`src/lokma/cut/features.rs`).
 */
const featureFunctions: [name: string, pattern: RegExp][] = [
  ["FileResolution", /^<bun_jsc::virtual_machine::VirtualMachine>::resolve_with_resolver\b/],
  ["RuntimeTranspiler", /^bun_runtime::jsc_hooks::transpile_file::<false>/],
  ["DataFileLoaders", /^bun_runtime::jsc_hooks::transpile_file::<true>/],
  ["BunInfo", /^<bun_runtime::server::NewServer<.*>>::on_bun_info_request\b/],
  ["Bundler", /^Bun__Bindgen__JSBundler__build$/],
  ["FetchHttp3", /^<bun_http::h3_client::client_context::ClientContext>::connect$/],
  ["ServeHttp2", /^uws_h2_create_app$/],
  ["Http3", /^<bun_uws_sys::h3::Endpoint>::listen$/],
  ["Test", /^<bun_runtime::test_runner::pretty_format::JestPrettyFormat>::print_asymmetric_matcher\b/],
  ["WebAssembly", /^bun_runtime::(webcore::web_assembly::create|jsc_hooks::compile_web_assembly_module_source)\b/],
];

/**
 * A module that native code makes, and behind a tab what `--keep` takes for it: its name, as for every module. No `--keep`
 * brings the test runner back.
 */
function withWay(module: string): string {
  return module.startsWith("bun:test") ? module : `${module}\t${module}`;
}

/**
 * `p:Bun.*` for `p:Bun.serve`, `g:*` for `g:fetch`: a program that can read every member can read this one. Not for a word
 * such as `p:process.channel.handle`, which names no member: `words.rs` gives it to a program that holds all of `process`,
 * and a built-in module that does, as `node:worker_threads`, would bring `node:net` to every Worker.
 */
function allOf(word: string): string[] {
  if (/^p:\w+\.\w+\./.test(word)) return [];
  const path = /^(p:\w+\.|g:|i:|n:)/.exec(word)?.[1];
  return path === undefined ? [] : [path + "*"];
}

/** For the address of a reference, the tags of the arms that lead to it. Undefined: code outside of the arms does. */
function armsOf(
  { disassembler, executable, graph }: RuleInput,
  linked: LinkedBytes,
  start: number,
  size: number,
): ((address: number) => number[] | undefined) | undefined {
  const end = start + size;
  const listing = spawnSync(
    disassembler,
    ["-d", "--no-show-raw-insn", `--start-address=${start}`, `--stop-address=${end}`, executable],
    { encoding: "utf8", maxBuffer: 1 << 28 },
  );
  if (listing.status !== 0) throw new BuildError(`${disassembler} failed`, { cause: listing.error ?? listing.stderr });
  if (graph.isArm64)
    return armsInArm64(listing.stdout, start, end, (at, size) => {
      const section = linked.at(at);
      const node = nodeAt(graph, at);
      if (section?.bytes === undefined || node < 0 || at + size > graph.address[node]! + graph.size[node]!) return undefined;
      return section.bytes.readUIntLE(at - section.address, size);
    });
  return armsIn(listing.stdout, start, end, at => {
    const section = linked.at(at);
    return section?.bytes === undefined ? 0 : Number(section.bytes.readBigUInt64LE(at - section.address));
  });
}

export function buildRules(input: RuleInput): Rules {
  return new RuleBuilder(input).build();
}
