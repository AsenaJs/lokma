/// Makes jsc/b3/air/AirOpcodeGenerated.c out of opcodes.def. JavaScriptCore: b3/air/opcode_generator.rb (BSD, two clauses); where that writes a switch, this writes tables.
///
///   limited run bun tools/air-opcodes.ts <opcodes.def> <AirOpcodeGenerated.c>            writes the file
///   limited run bun tools/air-opcodes.ts <opcodes.def> <AirOpcodeGenerated.c> --check    ends with 1 if the file is not what the table gives
import { existsSync, readFileSync, writeFileSync } from "fs";

const [source, target, mode] = process.argv.slice(2);
if (!source || !target) throw new Error("usage: air-opcodes.ts <opcodes.def> <AirOpcodeGenerated.c> [--check]");

const roleCodes: Record<string, string> = {
  U: "Use", D: "Def", ZD: "ZDef", UD: "UseDef", UZD: "UseZDef", UA: "UseAddr", S: "Scratch", ED: "EarlyDef", EZD: "EarlyZDef", LU: "LateUse",
};
const widthCodes: Record<string, string> = { 8: "Width8", 16: "Width16", 32: "Width32", 64: "Width64", 128: "Width128", Ptr: "Width64" };
const generalImmediates = new Set(["Imm", "BigImm", "BitImm", "BitImm64", "ZeroReg"]);
const floatImmediates = new Set(["FPImm32", "FPImm64", "FPImm128"]);
const plainKinds = new Set([
  "Tmp", "SimpleAddr", "Addr", "ExtendedOffsetAddr", "Index", "PreIndex", "PostIndex", "RelCond", "ResCond", "DoubleCond", "StatusCond", "SIMDInfo",
]);
const attributeNames = ["terminal", "branch", "return", "effects", "nocode"];
const customNames = ["EntrySwitch", "Shuffle", "Patch", "ColdCCall", "WasmBoundsCheck"];
const processors = [
  { name: "x64", guard: "defined(__x86_64__) || defined(_M_X64)", features: { x64_avx: "CPU_AVX" } as Record<string, string> },
  { name: "arm64", guard: "", features: { arm64_lse: "CPU_ARM64_LSE", arm64_sha3: "CPU_ARM64_SHA3" } as Record<string, string> },
];
const maximumOperands = 6;

/// The validity that a form with `Tmp*` asks for beside its kinds: the `is...Valid` of AirInstInlines.h.
const customRules: [RegExp, string][] = [
  [/^Add(Zero|Sign)Extend64$/, "AirRule_IndexIsNotStackPointer"],
  [/^(Lshift|Rshift|Urshift|RotateRight|RotateLeft)(32|64)$/, "AirRule_Shift"],
  [/^X86(ConvertToDoubleWord32|ConvertToQuadWord64|U?Div(32|64))$/, "AirRule_X86Div"],
  [/^X86U?MulHigh(32|64)$/, "AirRule_X86MulHigh"],
  [/^AtomicStrongCAS(8|16|32|64)$/, "AirRule_AtomicStrongCAS"],
  [/^BranchAtomicStrongCAS(8|16|32|64)$/, "AirRule_BranchAtomicStrongCAS"],
  [/^VectorSwizzle2$/, "AirRule_VectorSwizzle2"],
];

/// Inst::shouldTryAliasingDef: name, number of operands, the use that should get the register of the def. The last column is for forms that a processor with AVX has with three registers.
const aliases: [RegExp, number, number, boolean][] = [
  [/^(Add|And|Mul|Or|Xor)(32|64)$/, 3, 2, false],
  [/^(And|Or|Xor)(Float|Double)$/, 3, 2, false],
  [/^(Add|Mul)(Float|Double)$/, 3, 2, true],
  [/^BranchAdd(32|64)$/, 4, 3, false],
  [/^Move(Double)?Conditionally(32|64|Test32|Test64|Double|Float)$/, 6, 5, false],
];

type Form = { kinds: string[]; custom: boolean; processors: string[] };
type Overload = { roles: string[]; forms: Form[] };
type Opcode = { name: string; attributes: string[]; overloads: Overload[] };

function fail(line: number, what: string): never {
  throw new Error(`${source}:${line}: ${what}`);
}

const opcodes: Opcode[] = [];
readFileSync(source, "utf8").split("\n").forEach((text, at) => {
  const line = at + 1;
  const opcodeRow = /^AIR_OPCODE\((\w+), "([a-z ]*)"\)$/.exec(text);
  if (opcodeRow) {
    const [, name, list] = opcodeRow;
    const attributes = list.split(" ").filter(Boolean);
    if (opcodes.some(o => o.name === name)) fail(line, `${name} is there twice`);
    for (const a of attributes) if (a !== "custom" && !attributeNames.includes(a)) fail(line, `no attribute ${a}`);
    if (attributes.includes("custom") !== customNames.includes(name)) fail(line, `${name}: the custom opcodes are ${customNames}`);
    if ((attributes.includes("branch") || attributes.includes("return")) && !attributes.includes("terminal")) attributes.push("terminal");
    if (attributes.includes("nocode") && attributes.includes("terminal")) fail(line, "nocode cannot be terminal");
    opcodes.push({ name, attributes, overloads: [] });
    return;
  }
  const formRow = /^AIR_FORM\((\w+), "([^"]*)", ([\w |]+), "([^"]*)"\)$/.exec(text);
  if (!formRow) {
    if (/^AIR_/.test(text)) fail(line, "a row that nobody understands");
    return;
  }
  const [, name, signature, where, list] = formRow;
  const opcode = opcodes.find(o => o.name === name);
  if (!opcode) fail(line, `${name} has no row AIR_OPCODE in front of it`);
  if (opcode.attributes.includes("custom")) fail(line, "a custom opcode has no forms");
  const roles = signature.split(" ").filter(Boolean);
  if (roles.length > maximumOperands) fail(line, "too many operands");
  if (roles.length && opcode.attributes.includes("nocode")) fail(line, "nocode takes no operands");
  for (const role of roles) {
    const [r, bank, width] = role.split(":");
    if (!roleCodes[r] || !/^[GF]$/.test(bank) || !widthCodes[width]) fail(line, `no role ${role}`);
  }
  let overload = opcode.overloads.find(o => o.roles.length === roles.length);
  if (!overload) opcode.overloads.push((overload = { roles, forms: [] }));
  if (overload.roles.join(" ") !== roles.join(" ")) fail(line, `${name} has two signatures of ${roles.length} operands`);
  const whereNames = where === "all" ? ["x64", "arm64"] : where.split("|").map(w => w.trim());
  for (const w of whereNames) if (!processors.some(p => p.name === w || p.features[w])) fail(line, `no processor ${w}`);
  for (const part of list.split("|")) {
    const written = part.trim().split("=")[0].split(",").filter(Boolean);
    if (written.length !== roles.length) fail(line, `"${part.trim()}" has another number of operands`);
    const kinds = written.map(k => k.replace("*", ""));
    kinds.forEach((kind, index) => {
      const [role, bank] = roles[index].split(":");
      if (written[index].endsWith("*") && kind !== "Tmp") fail(line, "* stands behind Tmp only");
      if (generalImmediates.has(kind)) {
        if (role !== "U" || bank !== "G") fail(line, `${kind} has to be U:G`);
      } else if (floatImmediates.has(kind)) {
        if (role !== "U" || bank !== "F") fail(line, `${kind} has to be U:F`);
      } else if (!plainKinds.has(kind)) fail(line, `no kind ${kind}`);
    });
    const custom = written.some(k => k.endsWith("*"));
    if (custom && !customRules.some(([names]) => names.test(name))) fail(line, `${name} has Tmp* and no rule`);
    const same = overload.forms.find(f => f.kinds.join() === kinds.join());
    if (same) {
      if (same.custom !== custom || same.processors.some(p => whereNames.includes(p))) fail(line, `"${part.trim()}" is there twice`);
      same.processors.push(...whereNames);
    } else overload.forms.push({ kinds, custom, processors: [...whereNames] });
  }
});

const out: string[] = [];
const rows = (items: string[], perRow: number) => {
  for (let i = 0; i < items.length; i += perRow) out.push("    " + items.slice(i, i + perRow).join(" "));
};

out.push(
  "/// Made by tools/air-opcodes.ts out of opcodes.def, not written by hand. The table is a copy in another form of b3/air/AirOpcode.opcodes of JavaScriptCore (BSD, two clauses):",
  "/// the notice in LICENSE-JavaScriptCore.md goes with it.",
  '#include "AirInternal.h"',
  "",
  "#define ROLE(role, bank, width) (AirArg_##role | bank << 4 | width << 5)",
  "#define KIND(at, kind) ((uint32_t)AirArg_##kind << (at) * AirForm_bitsOfKind)",
  "",
  `_Static_assert(AirOpcode_count == ${opcodes.length}, "opcodes.def has changed: run tools/air-opcodes.ts");`,
  "",
  "const uint8_t airOpcodeAttributes[AirOpcode_count] = {",
);
for (const o of opcodes) {
  const custom = customNames.indexOf(o.name);
  const bits = attributeNames.filter(a => o.attributes.includes(a)).map(a => `AirAttribute_${a}`);
  if (custom >= 0) bits.push(`AirCustom_${o.name} << AirAttribute_customShift`);
  if (bits.length) out.push(`    [Air_${o.name}] = ${bits.join(" | ")},`);
}
out.push("};", "", "const uint8_t airOpcodeRules[AirOpcode_count] = {");
for (const o of opcodes) {
  if (!o.overloads.some(v => v.forms.some(f => f.custom))) continue;
  out.push(`    [Air_${o.name}] = ${customRules.find(([names]) => names.test(o.name))![1]},`);
}
out.push("};", "");

const signatures: string[] = [];
const signatureAt = new Map<string, number>();
const overloads: { opcode: Opcode; overload: Overload; row: string }[] = [];
const first: string[] = [];
for (const o of opcodes) {
  first.push(`${overloads.length},`);
  for (const overload of o.overloads) {
    const key = overload.roles.join(" ");
    if (!signatureAt.has(key)) {
      signatureAt.set(key, signatures.length);
      for (const role of overload.roles) {
        const [r, bank, width] = role.split(":");
        signatures.push(`ROLE(${roleCodes[r]}, ${bank === "G" ? "GP" : "FP"}, ${widthCodes[width]}),`);
      }
    }
    let always = 0, sometimes = 0;
    overload.roles.forEach((role, index) => {
      if (role.startsWith("UA:")) return;
      const yes = overload.forms.filter(f => f.kinds[index] === "Addr").length;
      if (yes) {
        if (yes === overload.forms.length) always |= 1 << index;
        else sometimes |= 1 << index;
      }
    });
    const alias = aliases.find(([names, count]) => names.test(o.name) && count === overload.roles.length);
    overloads.push({
      opcode: o,
      overload,
      row: `{ ${signatureAt.get(key)}, ${overload.roles.length}, ${always}, ${sometimes}, ${alias ? alias[2] : "AirOverload_noAlias"}, ${alias?.[3] ?? false} },`,
    });
  }
}
first.push(`${overloads.length},`);
for (const [names, count] of aliases) if (!opcodes.some(o => names.test(o.name) && o.overloads.some(v => v.roles.length === count))) throw new Error(`no opcode for ${names}`);

out.push("const uint16_t airOpcodeOverloads[AirOpcode_count + 1] = {");
rows(first, 32);
out.push("};", "", "const uint8_t airSignatures[] = {");
rows(signatures, 6);
out.push("};", "", "const AirOverload airOverloads[] = {");
rows(overloads.map(v => v.row), 4);
out.push("};", "");

processors.forEach((processor, number) => {
  out.push(number ? "#else" : `#if ${processor.guard}`);
  const starts: string[] = [], forms: string[] = [], flags: string[] = [];
  for (const { overload } of overloads) {
    starts.push(`${forms.length},`);
    for (const form of overload.forms) {
      const here = form.processors.filter(p => p === processor.name || processor.features[p]);
      if (!here.length) continue;
      const needs = here.includes(processor.name) ? "" : here.map(p => processor.features[p]).join(" | ");
      if (here.length > 1 && needs) throw new Error("a form that asks for one of two extensions");
      forms.push((form.kinds.map((k, i) => `KIND(${i}, ${k})`).join(" | ") || "0") + ",");
      flags.push([form.custom ? "AirFormFlag_custom" : "", needs ? `AirFormFlag_${needs}` : ""].filter(Boolean).join(" | ") || "0");
    }
  }
  starts.push(`${forms.length},`);
  out.push(`const uint16_t airOverloadForms[] = {`);
  rows(starts, 32);
  out.push("};", "const uint32_t airForms[] = {");
  rows(forms, 2);
  out.push("};", "const uint8_t airFormFlags[] = {");
  flags.forEach((flag, i) => { if (flag !== "0") out.push(`    [${i}] = ${flag},`); });
  out.push(`    [${flags.length}] = 0,`, "};");
});
out.push("#endif", "");

const text = out.join("\n");
if (mode === "--check") {
  if (!existsSync(target) || readFileSync(target, "utf8") !== text) {
    console.error(`${target} is not what ${source} gives: run tools/air-opcodes.ts`);
    process.exit(1);
  }
} else writeFileSync(target, text);
console.log(`${opcodes.length} opcodes, ${overloads.length} overloads, ${overloads.reduce((n, v) => n + v.overload.forms.length, 0)} forms`);
