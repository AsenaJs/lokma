/// marks.ts <src/quickjs> <borders> <layouts.txt of layouts.sh> <folder for the lists> [files of MARKS=...]
/// For each kind of cell: its fields that can hold a cell or memory of C, against the text of its mark function and of its finalizer, with the functions that they call (four deep).
/// Lists: kinds.tsv, differences.tsv (fields that neither function names), finalizers.tsv (what a finalizer does to another cell), counts.tsv (is a count 1 or 0?), off.tsv (who switches the collector
/// off), places.tsv (the addresses that the test build found). A difference that has a reason stands in marks.tsv beside this file; the last line counts those that have none.
import { readFileSync, writeFileSync, readdirSync, statSync, existsSync } from "node:fs";
import { join, relative } from "node:path";

const [top, borders, layoutFile, out, ...found] = process.argv.slice(2);
const read = (f: string) => readFileSync(f, "utf8");
const walk = (d: string): string[] => existsSync(d) ? readdirSync(d).flatMap(n => { const f = join(d, n); return statSync(f).isDirectory() ? walk(f) : [f]; }) : [];
const sources = [...walk(join(top, "jsc")), ...walk(join(top, "engine")), ...walk(join(top, "glue"))].filter(f => f.endsWith(".c") && !f.includes("standin") && !f.includes("/tests/"));
const headers = [...walk(borders), ...walk(join(top, "jsc"))].filter(f => f.endsWith(".h"));

type Body = { file: string; line: number; text: string };
const bodies = new Map<string, Body[]>();
function take(file: string) {
  const lines = read(file).split("\n");
  for (let i = 0; i < lines.length; i++) {
    let head = "", end = i;
    const one = /^(?!struct|typedef|union|enum|#|\/\/|\*|\/\*|\s|return|else)[A-Za-z_][^;={]*?\b(\w+)\([^=;{]*\)\s*\{/.exec(lines[i]);
    if (one) head = one[1];
    else if (lines[i] === "{") {
      let k = i - 1, joined = "";
      while (k >= 0 && lines[k].trim() && !/^[}#]|^\/\/|;\s*$|\}\s*$/.test(lines[k])) joined = lines[k--] + " " + joined;
      head = /(\w+)\s*\(/.exec(joined)?.[1] ?? "";
    }
    if (!head) continue;
    if (!/\}\s*$/.test(lines[i]) || lines[i].trim() === "{") while (end < lines.length - 1 && !lines[end].startsWith("}")) end++;
    const body = { file: relative(top, file), line: i + 1, text: lines.slice(i, end + 1).join("\n") };
    bodies.set(head, [...(bodies.get(head) ?? []), body]);
    i = end;
  }
}
for (const f of [...sources, ...headers]) take(f);

/// The text of a function and of those that it names. One of the same file goes before another of the same name.
function textOf(name: string, depth = 4, seen = new Set<string>(), near = "", stays = false): string {
  if (seen.has(name) || depth < 0) return "";
  if (name.includes("@")) return textOf(name.split("@")[0], depth, seen, name.split("@")[1]);
  const all = bodies.get(name) ?? bodies.get(real[name] ?? "");
  if (!all) return "";
  seen.add(name);
  const body = all.find(b => b.file === near) ?? all[0];
  let text = body.text;
  for (const called of new Set([...body.text.matchAll(/\b([A-Za-z_]\w+)\b/g)].map(m => m[1]))) if (!stays || bodies.get(called)?.some(b => b.file === body.file)) text += "\n" + textOf(called, depth - 1, seen, body.file, stays);
  return text;
}

type Field = { offset: number; type: string; name: string; path: string };
const records = new Map<string, Field[]>();
for (const block of read(layoutFile).split("*** Dumping AST Record Layout").slice(1)) {
  const lines = block.split("\n").filter(l => /^\s*[\d:-]+ \| /.test(l));
  const record = /\| (?:struct |union )?([\w]+)$/.exec(lines[0] ?? "")?.[1];
  if (!record || records.has(record)) continue;
  const path: string[] = [], fields: Field[] = [];
  for (const l of lines.slice(1)) {
    const m = /^\s*([\d:-]+) \|(\s+)(.*?)\s*(\w+)?$/.exec(l);
    if (!m) continue;
    const depth = (m[2].length - 1) / 2;
    path.length = depth - 1;
    path[depth - 1] = m[4] ?? "";
    fields.push({ offset: parseInt(m[1]), type: m[3], name: m[4] ?? "", path: path.filter(Boolean).join(".") });
  }
  records.set(record, fields);
}

const cellTypes = /^(struct )?(JSCell|JSObject|JSString|JSFunction|JSScope|JSGlobalObject|JSContext|struct JSContext|Structure|StructureChain|StructureRareData|PropertyTable|Symbol|SymbolTable|CodeBlock|UnlinkedCodeBlock|UnlinkedFunctionExecutable|FunctionExecutable|NativeExecutable|ExecutableBase|FunctionRareData|GetterSetter|JSCellButterfly|JSArrayBuffer|JSPromise|JSModuleRecord|AbstractModuleRecord|JSModuleEnvironment|JSModuleNamespaceObject|JSLexicalEnvironment|JSGlobalLexicalEnvironment|SparseArrayValueMap|JSPropertyNameEnumerator|JSBigInt|JSArray|RegExpObject|Exception|ErrorInstance|ScopedArgumentsTable|JSSegmentedVariableObject|JSSymbolTableObject|JSBoundFunction|JSCallee|JSOrderedHashTable) \*/;
const kindOfField = (t: string) => /\[|\*\*/.test(t) && /JSValue|WriteBarrier|\*/.test(t) ? (/JSValue|WriteBarrier/.test(t) ? "values" : "pointers") : /^(volatile )?(JSValue|WriteBarrier|EncodedJSValue)\b/.test(t) ? "value" : /^StructureID/.test(t) ? "structure" : /^Butterfly \*/.test(t) ? "storage" : cellTypes.test(t) ? "cell" : /^JSAtom\b/.test(t) ? "name" : /\*/.test(t) ? "memory" : /^(_Atomic\()?uintptr_t/.test(t) ? "word" : "";

type Kind = { name: string; text: string; struct: string; visit: string; destroy: string; destruction: string };
const kinds: Kind[] = [];
/// The table of classes names these; the cells of the kind lie in a space whose type has the function on the right.
const real: Record<string, string> = { FunctionRareData_destroy: "FunctionRareData_destroyCell", ScopedArgumentsTable_destroy: "ScopedArgumentsTable_destroyCell", SparseArrayValueMap_visitChildren: "visitMap" };
const parts = (s: string) => { const r: string[] = []; let depth = 0, at = ""; for (const c of s) { if (c === "," && !depth) { r.push(at.trim()); at = ""; } else { depth += +(c === "(") - +(c === ")"); at += c; } } return [...r, at.trim()]; };
for (const l of read(join(top, "jsc/runtime/classes.def")).split("\n")) {
  const c = /^CLASS\((.*)\)\s*$/.exec(l), h = /^HEIR\((.*)\)\s*$/.exec(l);
  if (c) {
    const p = parts(c[1]);
    const size = /sizeof\((\w+)\)/.exec(p[1])?.[1];
    kinds.push({ name: p[0], text: p[3], struct: size ?? (/WithFields/.test(p[1]) ? "JSInternalFieldObject" : p[0]), visit: p[9] + "_visitChildren", destroy: p[11] === "None" ? "" : p[11] + "_destroy", destruction: p[12] });
  }
  if (h) {
    const p = parts(h[1]);
    kinds.push({ name: p[0], text: p[2], struct: p[1], visit: p[3] + "_visitChildren", destroy: p[4] === "None" ? "" : p[4] + "_destroy", destruction: p[5] });
  }
}
for (const [name, visit, destroy] of [["Structure", "visitStructure", "Structure_destroy"], ["StructureRareData", "visitRareData", "StructureRareData_destroy"], ["StructureChain", "visitChain", ""], ["PropertyTable", "visitChildren@jsc/runtime/PropertyTable.c", "PropertyTable_destroy"], ["LateValue", "visitLateValue", ""], ["JSNativeClosure", "JSFunction_visitChildren", "JSNativeClosure_destroy"]])
  kinds.push({ name, text: name, struct: name === "JSGlobalObject" ? "JSContext" : name, visit, destroy, destruction: destroy ? "NeedsDestruction" : "DoesNotNeedDestruction" });
const alias: Record<string, string> = { JSModuleRecord: "JSModuleDef", JSGlobalObject: "JSContext", JSGlobalLexicalEnvironment: "JSSegmentedVariableObject", JSFunctionWithFields: "JSFunction", InternalFunction: "JSObject", NullSetterFunction: "JSObject", JSDisposableStack: "JSInternalFieldObject", JSAsyncDisposableStack: "JSInternalFieldObject" };

const reasons = new Map<string, string>();
const reasonFile = join(import.meta.dir, "marks.tsv");
if (existsSync(reasonFile)) for (const l of read(reasonFile).split("\n").slice(1)) { const [k, f, why] = l.split("\t"); if (why) reasons.set(k + "\t" + f, why); }
const reasonOf = (k: string, f: string) => reasons.get(k + "\t" + f) ?? reasons.get("*\t" + f) ?? "";

const namedAt = new Set<string>();
for (const file of found) for (const l of read(file).split("\n")) { const [holder, place, , by] = l.split("\t"); if (by === "named") namedAt.add(holder + "\t" + place); }

const kindRows: string[] = [], neverFull: string[] = [], differences: string[] = [], silent: string[] = [];
const save = (n: string, head: string, rows: string[]) => writeFileSync(join(out, n), head + "\n" + rows.map(r => r + "\n").join(""));
for (const k of kinds) {
  if (k.visit === "None_visitChildren") { kindRows.push([k.name, k.struct, "only its heirs are born", "-", k.destruction, 0, 0].join("\t")); continue; }
  const fields = records.get(alias[k.struct] ?? k.struct), visit = textOf(k.visit), base = /^(None|JSCell)_/.test(k.visit), destroy = k.destroy ? textOf(k.destroy) : "";
  const problems = [!fields && "no layout", !visit && !base && "no text of the mark function", k.destroy && !destroy && "no text of the finalizer"].filter(Boolean);
  if (problems.length) silent.push(k.name + ": " + problems.join(", "));
  let held = 0, unnamed = 0;
  for (const f of fields ?? []) {
    const kind = kindOfField(f.type);
    if (!kind || f.offset < 8 || /classInfo/.test(f.name)) continue;
    held++;
    const holder = k.text.replaceAll('"', ""), wasNamed = namedAt.has(holder + "\t" + f.offset);
    if (found.length && !wasNamed && ["value", "cell", "storage"].includes(kind) && !/\*\)|\*$/.test(f.type.replace(cellTypes, ""))) neverFull.push([k.name, f.path, f.offset, f.type].join("\t"));
    const has = (t: string) => new RegExp(`(->|\\.)${f.name}\\b`).test(t), v = has(visit), d = has(destroy);
    const right = ["value", "values", "structure", "storage", "cell"].includes(kind) ? v : kind === "name" ? d : kind === "word" ? v || d : d || v;
    if (right || wasNamed) continue;
    unnamed++;
    differences.push([k.name, f.path, f.offset, f.type, kind, v ? "marks" : "-", d ? "ends" : "-", reasonOf(k.name, f.path)].join("\t"));
  }
  kindRows.push([k.name, k.struct, k.visit, k.destroy || "-", k.destruction, held, unnamed].join("\t"));
}
save("kinds.tsv", "kind\tstruct\tmark function\tfinalizer\tdestruction\tfields that hold\tof them not named", kindRows);
save("never-full.tsv", "kind\tfield\toffset\ttype", neverFull);
save("differences.tsv", "kind\tfield\toffset\ttype\twhat\tmark function\tfinalizer\treason", differences);

const nativeFinalizers = new Set<string>();
for (const f of sources) for (const m of read(f).matchAll(/\b(\w+_finalizer(?:_\w+)?|\w+_finalize)\b(?=\s*[,}(])/g)) if (bodies.has(m[1])) nativeFinalizers.add(m[1]);
const ends = new Map<string, string>();
for (const k of kinds) if (k.destroy) ends.set(k.destroy, "kind");
for (const n of nativeFinalizers) ends.set(n, "class of the library or the host");
const touches: [string, RegExp][] = [
  ["lets a value go", /\b(JS_FreeValueRT|JS_FreeValue|JS_FreeContext|free_var_ref|JS_FreeAtomRT|js_free_shape\w*)\(/], ["counts up or revives", /\b(JS_DupValue\w*|js_dup\w*|JS_DupContext|Heap_protect\w*|Strong_new|JS_EnqueueJob|js_try_enqueue_job|JS_Call\w*)\(/],
  ["asks whether another lives", /\b(JS_IsLiveObject|Heap_isMarked|HeapCell_isLive|HeapCell_isPendingDestruction|free_mark|in_free)\b/], ["reads another by its type", /\b(JSCell_classInfo|JSCell_structure|JS_GetOpaque2?|JS_VALUE_GET_OBJ|JS_GetAnyOpaque)\(/],
  ["writes into a list of others", /\b(list_del|SentinelNode_remove|Watchpoint_destroy|BasicRawSentinelNode_remove)\(/], ["allocates", /\b(Heap_allocate|LocalAllocator_allocate|JS_NewObject\w*|JS_NewString\w*)\(/],
];
const finalizerRows: string[] = [];
for (const [name, whose] of [...ends].sort()) {
  const own = bodies.get(name)?.[0], text = textOf(name, 3, new Set(), "", true);
  const does = touches.filter(([, r]) => r.test(text)).map(([w, r]) => `${w} (${[...new Set([...text.matchAll(new RegExp(r, "g"))].map(m => m[1]))].join(", ")})`);
  if (own) finalizerRows.push([name, whose, `${own.file}:${own.line}`, does.length, does.join("; ") || "nothing of others"].join("\t"));
}
save("finalizers.tsv", "finalizer\twhose\twhere\tkinds of touching\twhat", finalizerRows);

function places(r: RegExp) {
  const rows: string[] = [];
  for (const f of [...sources, ...headers, join(top, "core.c")]) if (existsSync(f)) read(f).split("\n").forEach((l, i) => { if (!/^\s*(\/\/|\*|\/\*)/.test(l) && r.test(l)) rows.push([f.startsWith(top) ? relative(top, f) : "borders/" + relative(borders, f), i + 1, l.trim().slice(0, 170)].join("\t")); });
  return rows;
}
const counts = places(/\b(ref_?count|refCount|header\.ref_count)\b[^=;]*(==|!=|>|<=|>=|<)\s*[012]\b|\b(js_refcount|js_is_shared|js_is_unique|hasOneRef|WriteBarrier_shared|js_is_exclusive\w*)\(/i);
const off = places(/\b(gc_threshold|gcThreshold)\b.*=|JS_SetGCThreshold\(|\bin_gc\b\s*=|\bgc_off\b|DeferGC\w*\(|deferralDepth\s*(\+\+|--)|Heap_(increment|decrement)Defer\w*|useGC\s*=/);
save("counts.tsv", "file\tline\ttext", counts);
save("off.tsv", "file\tline\ttext", off);

const seen = new Map<string, { n: number; example: string }>();
for (const file of found) for (const l of read(file).split("\n")) {
  const [holder, place, held, by, n] = l.split("\t");
  if (l.startsWith("#") || !by || by === "named") continue;
  const kind = kinds.find(k => k.text.replaceAll('"', "") === holder);
  const steps = place.split(">"), record = holder === "Object" && +steps[0] > 100 ? "JSContext" : alias[kind?.struct ?? ""] ?? kind?.struct ?? holder;
  const field = records.get(record)?.filter(f => f.offset === +steps[0] && f.type && !/^(struct|union) \w+$/.test(f.type)).pop()?.path ?? (/^JSWeak(Map|Set)$/.test(record) && +steps[0] >= 40 ? "inlineStorage" : "+" + steps[0]);
  const key = [record, field + (steps.length > 1 ? " ->" : ""), held, by].join("\t"), old = seen.get(key);
  seen.set(key, { n: (old?.n ?? 0) + +n, example: old?.example ?? place });
}
const placeRows = [...seen].map(([k, v]) => { const [r, f] = k.split("\t"); return [k, v.n, v.example, reasonOf(r, f.replace(" ->", ""))].join("\t"); }).sort();
save("places.tsv", "holder\tfield\twhat it holds\tmarked by\thow often\texample\treason", placeRows);

const open = differences.filter(r => r.endsWith("\t")).length, openPlaces = placeRows.filter(r => r.endsWith("\t")).length;
const touching = finalizerRows.filter(r => r.split("\t")[3] !== "0").length;
console.log(`${kinds.length} kinds, ${silent.length} without a word${silent.length ? ": " + silent.join("; ") : ""}\n${differences.length} fields that nobody names, ${open} without a reason\n${finalizerRows.length} finalizers, ${touching} touch another cell\n${counts.length} questions whether a count is 1 or 0\n${off.length} places that switch the collector off\n${placeRows.length} places of addresses seen in the test build, ${openPlaces} without a reason\n${neverFull.length} fields for a cell that no program filled`);
process.exit(silent.length || open || openPlaces ? 1 : 0);
