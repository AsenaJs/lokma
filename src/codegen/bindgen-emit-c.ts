/**
 * Turns the loaded schema into C for quickjs-ng: what bindgen-emit.ts writes in C++ for JavaScriptCore.
 *
 * The host functions convert the arguments and call the functions that the generated Rust exports. What they need at run
 * time is declared in src/quickjs/bindgen.h. The structs that cross the border have the layout of the `Extern*` in Rust.
 */

import assert from "node:assert";
import { featureNamed } from "../../scripts/build/trim/features.ts";
import { removableFeatures } from "./removable-entry-points.ts";
import {
  banner,
  classesNamedByResults,
  classSymbolName,
  constructorGetterName,
  constructSymbolName,
  getterHostFunctionName,
  getterSymbolName,
  hostFunctionName,
  humanReadableEnumeration,
  isCalledByProtoCaller,
  isConstantConfigurable,
  isPassedByPointer,
  isStaticFunction,
  memberFunctionSymbolName,
  methodHostFunctionName,
  methodSymbolName,
  namespaceCreatorName,
  nativeCounting,
  nativeSymbolName,
  offsetAfterStruct,
  offsetOfInternalField,
  offsetOfPayload,
  overloadSuffix,
  protoCallerArguments,
  type SchemaFile,
  setterSymbolName,
  standInSymbolName,
  symbolName,
  type Tables,
  thunkSymbol,
} from "./bindgen-emit.ts";
import {
  Alias,
  AnyType,
  ArrayType,
  BoolType,
  BufferSourceType,
  Builtin,
  ByteSpanType,
  BytesType,
  type CalledFromRustFunction,
  type ClassMember,
  ClassType,
  Constant,
  DefaultType,
  DictionaryType,
  DoubleType,
  EnumerationType,
  FunctionDefinition,
  Getter,
  ImportedFunction,
  indent,
  InstanceType,
  IntegerType,
  InternalFieldAccessor,
  isIfPassed,
  jsArrayType,
  callableType,
  LocalStringType,
  LocalType,
  memberIdentifier,
  type Method,
  type NamedType,
  type NamespaceDefinition,
  type NativeClassDefinition,
  type NativeFunction,
  nativeKindOf,
  NativePromiseContextType,
  objectType,
  OptionalType,
  type OverloadDispatch,
  PrimitiveType,
  PromisePtrType,
  RangeType,
  RefType,
  refusesNonObjects,
  RestType,
  Signature,
  StringType,
  StringViewType,
  symbolDescription,
  type Type,
  UnionType,
  UnitType,
  Utf8Type,
  type ValueKind,
  VariadicType,
  wellKnownSymbol,
  WithValueType,
  type Origin,
} from "./bindgen-lib-internal.ts";
import { numberedErrorCodes } from "./replacements.ts";

const includes = `#include "bindgen.h"\n`;

function cString(text: string): string {
  assert(!/[^\x20-\x7e]/.test(text), `must be printable ASCII: ${text}`);
  return `"${text.replaceAll("\\", "\\\\").replaceAll('"', '\\"').replaceAll("??", "?\\?")}"`;
}

const errorCode = (name: string): number => {
  const found = numberedErrorCodes.find(code => code.name === name);
  assert(found, `${name} is not in ErrorCode.ts`);
  return found.number;
};

const primitiveTypes: Readonly<Record<string, string>> = {
  bool: "bool",
  u8: "uint8_t",
  u16: "uint16_t",
  i32: "int32_t",
  u32: "uint32_t",
  u64: "uint64_t",
  usize: "uint64_t",
  f64: "double",
};

const optionalName = (inner: string) => `BindgenOptional_${mangle(inner)}`;
const withValueName = (inner: string) => `BindgenWithValue_${mangle(inner)}`;
const mangle = (type: string) => type.replace(" *", "Pointer");

const holdsTag = (type: Type): type is OptionalType =>
  type instanceof OptionalType && type.inner.nullRepresentation === "optional";

/** What an argument is converted to, without the argument itself. */
function convertedType(type: Type): string {
  if (type instanceof WithValueType || type instanceof DefaultType) return convertedType(type.inner);
  if (type instanceof OptionalType) {
    const inner = convertedType(type.inner);
    return holdsTag(type) ? optionalName(inner) : inner;
  }
  if (type instanceof PrimitiveType) return primitiveTypes[type.rustName];
  if (type instanceof UnitType) return "uint8_t";
  if (type instanceof StringViewType) return "EncodedSlice";
  if (type instanceof ByteSpanType || type instanceof Utf8Type) return "BindgenBytes";
  if (type instanceof BytesType) return type.isView ? "BindgenBytes" : "LkStringImpl *";
  if (type instanceof StringType) return "LkStringImpl *";
  if (type instanceof RefType || type instanceof PromisePtrType) return "void *";
  if (type instanceof ClassType) return type.refCounted ? "void *" : "LkValue";
  if (type instanceof EnumerationType) return "uint32_t";
  if (type instanceof DictionaryType || type instanceof UnionType) return `Extern${type.name}`;
  if (type instanceof ArrayType) return "BindgenVector";
  if (type instanceof VariadicType || type instanceof RestType) return "BindgenArguments";
  if (
    type instanceof LocalStringType ||
    type instanceof LocalType ||
    type instanceof BufferSourceType ||
    type instanceof AnyType ||
    type instanceof InstanceType
  )
    return "LkValue";
  throw new TypeError(`${type.tsType} has no type in C`);
}

/** What Rust is passed. */
const externType = (type: Type): string =>
  type.passesValue ? withValueName(convertedType(type)) : convertedType(type);

/** Definitions of the types that wrap another, before their first use. Two files can have the same. */
function wrapperDefinitions(type: Type): string[] {
  const define = (macro: string, name: string, inner: string) =>
    `#ifndef ${name}_DEFINED\n#define ${name}_DEFINED\n${macro}(${name}, ${inner});\n#endif\n`;
  const own: string[] = [];
  if (type instanceof WithValueType || type instanceof DefaultType || type instanceof OptionalType)
    own.push(...wrapperDefinitions(type.inner));
  if (holdsTag(type)) {
    const inner = convertedType(type.inner);
    own.push(define("BINDGEN_OPTIONAL", optionalName(inner), inner));
  }
  if (type.passesValue) own.push(define("BINDGEN_WITH_VALUE", withValueName(convertedType(type)), convertedType(type)));
  return own;
}

const definitionsFor = (types: Iterable<Type>) => [...new Set([...types].flatMap(wrapperDefinitions))].join("");

/** Names what is converted, for the messages. It is written only if a conversion asks for it. */
interface Context {
  /** An expression of type `const BindgenContext *`. */
  reference(): string;
  /** A dictionary names itself, but for these. */
  readonly namesDictionary: boolean;
}

const givenContext: Context = { reference: () => "context", namesDictionary: true };

class StaticContext implements Context {
  readonly namesDictionary: boolean;
  readonly #variable: string;
  readonly #fields: string;
  readonly #before: string;
  #isUsed = false;
  constructor(variable: string, fields: string, before = "", namesDictionary = false) {
    this.#variable = variable;
    this.#fields = fields;
    this.#before = before;
    this.namesDictionary = namesDictionary;
  }
  static of(
    variable: string,
    name: string,
    expected: readonly string[] | string | undefined,
    validatorExpects?: string,
    isElement = false,
  ): StaticContext {
    if (typeof expected === "string")
      return new StaticContext(
        variable,
        `BINDGEN_MESSAGE, .name = ${cString(name)}, .text = ${cString(expected)}`,
        "",
        true,
      );
    if (expected) {
      const list = `${variable}_expected`;
      return new StaticContext(
        variable,
        `BINDGEN_EXPECTED, .name = ${cString(name)}, .expected = ${list}, .count = ${expected.length}`,
        `static const char *const ${list}[] = { ${expected.map(cString).join(", ")} };\n`,
        true,
      );
    }
    if (validatorExpects)
      return new StaticContext(
        variable,
        `BINDGEN_VALIDATOR${isElement ? "_ELEMENT" : ""}, .name = ${cString(name)}, .text = ${cString(validatorExpects)}`,
      );
    return new StaticContext(variable, `BINDGEN_NAMED, .name = ${cString(name)}`);
  }
  reference(): string {
    this.#isUsed = true;
    return `&${this.#variable}`;
  }
  get definition(): string {
    return this.#isUsed
      ? `${this.#before}static const BindgenContext ${this.#variable} = { .kind = ${this.#fields} };\n`
      : "";
  }
}

const kindConditions: Readonly<Record<Extract<ValueKind, string>, (value: string) => string>> = {
  undefined: value => `${value} == LK_UNDEFINED`,
  null: value => `${value} == LK_NULL`,
  boolean: value => `bindgen_is_boolean(${value})`,
  number: value => `bindgen_is_number(${value})`,
  bigint: value => `bindgen_is_bigint(${value})`,
  string: value => `bindgen_is_string(${value})`,
  symbol: value => `bindgen_is_symbol(${value})`,
  stringObject: value => `bindgen_is_string_object(${value})`,
  array: value => `bindgen_is_array(${value})`,
  arrayBuffer: value => `bindgen_is_array_buffer(${value})`,
  arrayBufferView: value => `bindgen_is_array_buffer_view(${value})`,
  callable: value => `bindgen_is_callable(${value})`,
};

const classNameOfKind = (cpp: string) => {
  const [, name] = /^Bun::Bindgen::Generated::JS(\w+)$/.exec(cpp) ?? [];
  assert(name, `no test is known for an instance of ${cpp}`);
  return name;
};

function kindCondition(kind: ValueKind, value: string): string {
  if (typeof kind === "string") return kindConditions[kind](value);
  if (kind instanceof ClassType) return `bindgen_is_instance(${value}, &${classVariable(kind)})`;
  if (kind.cpp === "JSC::DateInstance") return `bindgen_is_date(${value})`;
  return `bindgen_is_instance(${value}, &bindgen_class_${classNameOfKind(kind.cpp)})`;
}

function anyKindCondition(kinds: readonly ValueKind[], value: string): string {
  const isNullish = kinds.includes("undefined") && kinds.includes("null");
  const rest = kinds.filter(kind => !isNullish || (kind !== "undefined" && kind !== "null"));
  return [...(isNullish ? [`bindgen_is_nullish(${value})`] : []), ...rest.map(kind => kindCondition(kind, value))].join(
    " || ",
  );
}

/** The distinct values of `byKind`, "other"'s last, each with the condition for it. The kinds are told apart in the order in which C++ does. */
function outcomesByKind<T>(value: string, byKind: ReadonlyMap<ValueKind | "other", T>) {
  const other = byKind.get("other")!;
  const kindsOf = new Map<T, ValueKind[]>();
  for (const [kind, outcome] of byKind) {
    if (kind === "other" || outcome === other) continue;
    kindsOf.set(outcome, [...(kindsOf.get(outcome) ?? []), kind]);
  }
  return {
    outcomes: [...kindsOf].map(([outcome, kinds]) => ({ outcome, condition: anyKindCondition(kinds, value) })),
    other,
  };
}

/** A condition that is true of the values that `type` takes among others. */
function takesCondition(type: Type, value: string): string {
  if (refusesNonObjects(type)) return `bindgen_is_object(${value})`;
  if (type.refuses) return `bindgen_is_unshared_buffer_source(${value})`;
  assert(type.valueKinds !== "any");
  return anyKindCondition(type.valueKinds, value);
}

interface HumanName {
  text: string;
  isDisjunction?: boolean;
  hasPreposition?: boolean;
}

const nested = ({ text, isDisjunction }: HumanName) => (isDisjunction ? `<${text}>` : text);

/** `IDLHumanReadableName`. null: it has none. */
function humanName(type: Type): HumanName | null {
  if (type instanceof BoolType) return { text: "boolean" };
  if (type instanceof RangeType || (type instanceof IntegerType && type.conversion.includes("Clamp"))) return null;
  if (type instanceof IntegerType) return { text: "integer" };
  if (type instanceof DoubleType)
    return type.idlType === "Bun::Bindgen::IDLStrictDoubleOrDate"
      ? { text: "number or Date", isDisjunction: true }
      : { text: "number" };
  if (
    type instanceof StringType ||
    type instanceof StringViewType ||
    type instanceof Utf8Type ||
    type instanceof LocalStringType
  )
    return { text: "string" };
  if (type instanceof EnumerationType) return { text: humanReadableEnumeration(type).replaceAll('\\"', '"') };
  if (type instanceof DictionaryType || type instanceof ClassType) return { text: type.name };
  if (type instanceof InstanceType) return { text: type.class.name };
  if (type instanceof BufferSourceType) return { text: "ArrayBuffer or ArrayBufferView" };
  if (type instanceof RefType) return { text: type.adopt === "adopt" ? "ArrayBuffer" : "Blob" };
  if (type === callableType) return { text: "function" };
  if (type === objectType) return { text: "object" };
  if (type === jsArrayType) return { text: "array" };
  if (type instanceof AnyType) return { text: "any value" };
  if (type instanceof UnitType) return { text: type.unit };
  if (type instanceof UnionType) return humanNameOfAlternatives(type);
  if (type instanceof ArrayType) {
    const element = humanName(type.element);
    return element && { text: `array of ${nested(element)}`, hasPreposition: true };
  }
  if (type instanceof DefaultType || type instanceof WithValueType) return humanName(type.inner);
  if (type instanceof OptionalType) {
    if (type.modifier === "otherAsNull") return null;
    const inner = humanName(type.inner);
    if (type.modifier === "ifPassed" || !inner) return inner;
    const separator = inner.hasPreposition ? ", or " : " or ";
    const absent = type.modifier === "optional" ? "undefined" : "null";
    return { text: `${nested(inner)}${separator}${absent}`, isDisjunction: true };
  }
  return null;
}

/** null last. */
function humanNameOfAlternatives({ alternatives }: UnionType): HumanName | null {
  const names = alternatives
    .toSorted((a, b) => Number(a.type instanceof UnitType) - Number(b.type instanceof UnitType))
    .map(({ type }) => humanName(type));
  if (names.some(name => name === null)) return null;
  if (names.length === 1) return names[0];
  const texts = names.map(name => nested(name!));
  const text = texts.length === 2 ? texts.join(" or ") : `${texts.slice(0, -1).join(", ")}, or ${texts.at(-1)}`;
  return { text, isDisjunction: true };
}

const integerModes: Readonly<Record<string, string>> = { Strict: "BINDGEN_STRICT", Loose: "BINDGEN_LOOSE" };
const doubleModes: Readonly<Record<string, string>> = {
  "Bun::Bindgen::IDLStrictDouble": "BINDGEN_STRICT",
  "Bun::Bindgen::IDLStrictDoubleOrDate": "BINDGEN_STRICT | BINDGEN_ALLOW_DATE",
  "Bun::Bindgen::IDLStrictFiniteDouble": "BINDGEN_STRICT | BINDGEN_FINITE",
  "WebCore::IDLUnrestrictedDouble": "BINDGEN_LOOSE",
  "WebCore::IDLDouble": "BINDGEN_LOOSE | BINDGEN_FINITE",
  "Bun::Bindgen::IDLLooseDoubleOrBigInt": "BINDGEN_LOOSE | BINDGEN_ALLOW_BIGINT",
};
const stringModes: Readonly<Record<string, string>> = {
  "Bun::Bindgen::IDLStrictString": "BINDGEN_STRICT",
  "Bun::Bindgen::IDLStrictStringOrStringObject": "BINDGEN_STRICT | BINDGEN_ALLOW_STRING_OBJECT",
  "WebCore::IDLDOMString": "BINDGEN_LOOSE",
  "WebCore::IDLUSVString": "BINDGEN_USV",
  "Bun::Bindgen::IDLStringView<false>": "BINDGEN_STRICT",
  "Bun::Bindgen::IDLStringView<true>": "BINDGEN_STRICT | BINDGEN_ALLOW_STRING_OBJECT",
  "Bun::Bindgen::IDLStrictUTF8String": "BINDGEN_STRICT | BINDGEN_ALLOW_STRING_OBJECT",
  "Bun::Bindgen::IDLLooseUTF8String": "BINDGEN_LOOSE",
  "Bun::Bindgen::IDLRawString": "BINDGEN_STRICT",
  "Bun::Bindgen::IDLRawLooseString": "BINDGEN_LOOSE",
  "Bun::Bindgen::IDLRawUSVString": "BINDGEN_USV",
  "Bun::Bindgen::IDLRawAtomString": "BINDGEN_ATOM",
};

function modeOf(modes: Readonly<Record<string, string>>, idlType: string): string {
  const [, refused] = /^Bun::Bindgen::IDLRefusingSymbolAsNode<(.+)>$/.exec(idlType) ?? [];
  if (refused) return `${modeOf(modes, refused)} | BINDGEN_REFUSE_SYMBOL_AS_NODE`;
  assert(modes[idlType], `no conversion is known for ${idlType}`);
  return modes[idlType];
}
const isStrict = (mode: string) => mode.startsWith("BINDGEN_STRICT");

function integerMode(type: IntegerType): string {
  const mode =
    integerModes[type.conversion] ??
    (type.conversion.startsWith("WebCore::IDLClampAdaptor") ? "BINDGEN_CLAMP" : "BINDGEN_WRAP");
  return type.allowsBigInt ? `${mode} | BINDGEN_ALLOW_BIGINT` : mode;
}

function bytesFlags({ options }: BytesType): string {
  const { from, otherwise, refuse } = options;
  return [
    ...(from.includes("string") ? ["BINDGEN_FROM_STRING"] : []),
    ...(from.includes("buffer") ? ["BINDGEN_FROM_BUFFER"] : []),
    ...(from.includes("blob") ? ["BINDGEN_FROM_BLOB"] : []),
    ...(otherwise === "toString" ? ["BINDGEN_TO_STRING_OTHERWISE"] : []),
    ...(refuse.includes("undefined") ? ["BINDGEN_REFUSE_UNDEFINED"] : []),
    ...(refuse.includes("null") ? ["BINDGEN_REFUSE_NULL"] : []),
    ...(refuse.includes("stringObject") ? ["BINDGEN_REFUSE_STRING_OBJECT"] : []),
  ].join(" | ");
}

/** A name that only its file has, which no other file of the same translation unit takes. */
const staticName = (origin: Origin, name: string) => `bindgen_${origin.namespace}_${name}`;

const classVariable = (type: ClassType) => `bindgen_class_${type.name}`;
const enumerationVariable = (type: EnumerationType) => `bindgen_enumeration_${type.name}`;
const converterName = (type: DictionaryType | UnionType) => `bindgen_convert_${type.name}`;
const releaserName = (type: DictionaryType | UnionType) => `bindgen_release_${type.name}`;

/** An address, of what `target` names. */
const addressOf = (target: string) =>
  /^\(\*(\w+)\)$/.test(target) ? target.slice(2, -1) : /^\*\w+$/.test(target) ? target.slice(1) : `&${target}`;

/** Whether what it is converted to has to be released, if converting a later one fails. */
function isOwned(type: Type): boolean {
  if (type instanceof StringType || type instanceof RefType) return true;
  if (type instanceof BytesType) return !type.isView;
  if (type instanceof ArrayType) return true;
  if (type instanceof ClassType || type instanceof InstanceType) return false;
  return type.dependencies.some(isOwned);
}

/** Functions for the elements of arrays, which the file that converts one has. */
class ElementFunctions {
  readonly #texts = new Map<string, string>();
  readonly #origin: Origin;
  constructor(origin: Origin) {
    this.#origin = origin;
  }
  get text(): string {
    return [...this.#texts.values()].join("");
  }
  #name(prefix: string, body: string, declare: (name: string) => string): string {
    let name = [...this.#texts].find(([key]) => key === `${prefix} ${body}`)?.[1].match(/\w+(?=\()/)?.[0];
    if (name) return name;
    name = staticName(this.#origin, `${prefix}_${this.#texts.size}`);
    this.#texts.set(`${prefix} ${body}`, declare(name));
    return name;
  }
  convert(element: Type): string {
    const type = convertedType(element);
    const body = convertInto(element, "(*element)", "value", givenContext, "", "return false;", this);
    return this.#name(
      `convert_element_${mangle(type)}`,
      body,
      name => `
${definitionsFor([element])}static bool ${name}(JSContext *ctx, LkValue value, const BindgenContext *context, void *result)
{
    ${type.replace(/ \*$/, " *")}${type.endsWith("*") ? "" : " "}*element = result;
${indent(body, 4)}
    return true;
}
`,
    );
  }
  release(element: Type): string {
    if (!isOwned(element)) return "NULL";
    const type = convertedType(element);
    const body = releaseStatement(element, "(*released)", this);
    return this.#name(
      `release_element_${mangle(type)}`,
      body,
      name => `
static void ${name}(void *element)
{
    ${type}${type.endsWith("*") ? "" : " "}*released = element;
${indent(body, 4)}
}
`,
    );
  }
}

/** Statements that convert `value` into `target`, which is all zeros, and run `failure` if that throws. What failed holds nothing. */
function convertInto(
  type: Type,
  target: string,
  value: string,
  context: Context,
  name: string,
  failure: string,
  elements: ElementFunctions,
): string {
  const attempt = (call: string) => `if (!${call})\n    ${failure}`;
  const to = (fn: string, ...rest: string[]) => attempt(`bindgen_to_${fn}(${["ctx", value, ...rest].join(", ")})`);
  const address = addressOf(target);
  const recurse = (inner: Type, into: string) => convertInto(inner, into, value, context, name, failure, elements);

  if (type instanceof WithValueType) return recurse(type.inner, target);
  if (type instanceof DefaultType)
    return `if (${type.onNull ? `bindgen_is_nullish(${value})` : `${value} == LK_UNDEFINED`}) {
${indent(assign(type.inner, target, type.value), 4)}
} else {
${indent(recurse(type.inner, target), 4)}
}`;
  if (type instanceof OptionalType) {
    const { inner, modifier } = type;
    const isPresent = {
      optional: () => `${value} != LK_UNDEFINED`,
      nullable: () => `!bindgen_is_nullish(${value})`,
      falsyAsNull: () => `bindgen_truthy(${value})`,
      emptyStringAsNull: () => `!bindgen_is_nullish(${value}) && !bindgen_is_empty_string(${value})`,
      otherAsNull: () => takesCondition(inner, value),
      ifPassed: () => `${value} != LK_EMPTY`,
    }[modifier]();
    const body = holdsTag(type)
      ? `${recurse(inner, `${target}.data.some`)}\n${target}.tag = 1;`
      : recurse(inner, target);
    return `if (${isPresent}) {\n${indent(body, 4)}\n}`;
  }
  if (type instanceof BoolType)
    return type.conversionThrows ? to("bool", context.reference(), address) : `${target} = bindgen_truthy(${value});`;
  if (type instanceof RangeType) {
    const [min, max] = type.range;
    const call =
      type.modifier === "validateInteger"
        ? `bindgen_validate_integer(ctx, ${value}, ${cString(name)}, ${min}, ${max}, &number)`
        : `bindgen_enforce_range(ctx, ${value}, ${min}, ${max}, &number)`;
    return `{
    double number;
    if (!${call})
        ${failure}
    ${target} = (${convertedType(type)})number;
}`;
  }
  if (type instanceof IntegerType) {
    const mode = integerMode(type);
    const reports = !/WRAP|CLAMP/.test(mode);
    const width = type.rustName === "usize" ? "u64" : type.rustName;
    return to(width, reports ? context.reference() : "NULL", mode, address);
  }
  if (type instanceof DoubleType) {
    const mode = modeOf(doubleModes, type.idlType);
    return to("double", isStrict(mode) ? context.reference() : "NULL", mode, address);
  }
  if (type instanceof BytesType) {
    const fn = type.isView ? "bytes" : "string_or_bytes";
    return to(fn, context.reference(), bytesFlags(type), cString(type.expectation), address);
  }
  if (
    type instanceof StringType ||
    type instanceof StringViewType ||
    type instanceof Utf8Type ||
    type instanceof LocalStringType
  ) {
    const mode = modeOf(stringModes, type.idlType);
    const fn =
      type instanceof StringViewType
        ? "string_view"
        : type instanceof Utf8Type
          ? "utf8"
          : type instanceof LocalStringType
            ? "local_string"
            : "string";
    return to(fn, isStrict(mode) ? context.reference() : "NULL", mode, address);
  }
  if (type instanceof BufferSourceType)
    return to("buffer_source", context.reference(), String(type.refuses === null), address);
  if (type === objectType) return to("object", context.reference(), address);
  if (type === jsArrayType) return to("js_array", context.reference(), address);
  if (type === callableType) return to("callable", context.reference(), address);
  if (type instanceof AnyType) return `${target} = ${value};`;
  if (type instanceof ClassType)
    return to(type.refCounted ? "wrapped" : "instance", context.reference(), `&${classVariable(type)}`, address);
  if (type instanceof InstanceType)
    return to("instance", context.reference(), `&${classVariable(type.class)}`, address);
  if (type instanceof RefType)
    return type.adopt === "adopt"
      ? to("array_buffer", context.reference(), address)
      : to("blob", context.reference(), "&bindgen_class_Blob", address);
  if (type instanceof NativePromiseContextType) return `${target} = Bun__NativePromiseContext__take(${value});`;
  if (type instanceof PromisePtrType) return `${target} = bindgen_to_promise_pointer(${value});`;
  if (type instanceof EnumerationType)
    return to("enumeration", context.reference(), `&${enumerationVariable(type)}`, address);
  if (type instanceof DictionaryType)
    return attempt(
      `${converterName(type)}(ctx, ${value}, ${context.namesDictionary ? context.reference() : "NULL"}, ${address})`,
    );
  if (type instanceof UnionType)
    return attempt(`${converterName(type)}(ctx, ${value}, ${context.reference()}, ${address})`);
  if (type instanceof ArrayType) {
    const element = humanName(type.element);
    const expected = element ? `an array of ${element.text}` : "an array";
    return to(
      "vector",
      context.reference(),
      cString(expected),
      `sizeof(${convertedType(type.element)})`,
      elements.convert(type.element),
      elements.release(type.element),
      address,
    );
  }
  throw new TypeError(`${type.tsType} is not converted`);
}

/** Statements that give `target`, which is all zeros, a default written in the schema. */
function assign(type: Type, target: string, value: unknown): string {
  if (type instanceof DefaultType) return assign(type.inner, target, value);
  if (type instanceof OptionalType) {
    if (value == null) return "";
    return holdsTag(type)
      ? `${assign(type.inner, `${target}.data.some`, value)}\n${target}.tag = 1;`
      : assign(type.inner, target, value);
  }
  if (type instanceof PrimitiveType) return `${target} = ${String(value)};`;
  if (type instanceof Utf8Type) {
    const text = value as string;
    return `${target} = (BindgenBytes){ (const uint8_t *)${cString(text)}, ${text.length} };`;
  }
  if (type instanceof StringType) return `${target} = bindgen_string_literal(${cString(value as string)});`;
  if (type instanceof AnyType) return `${target} = LK_UNDEFINED;`;
  if (type instanceof EnumerationType)
    return `${target} = ${type.spellings.findIndex(spellings => spellings.includes(value as string))};`;
  if (type instanceof UnionType) {
    const index = type.alternatives.findIndex(
      ({ type }) => type instanceof UnitType && type.valueKinds.includes(value === null ? "null" : "undefined"),
    );
    if (index >= 0) return `${target}.tag = ${index};`;
    const any = type.alternatives.findIndex(({ type }) => type instanceof AnyType);
    return `${target}.data.${type.alternatives[any].name} = LK_UNDEFINED;\n${target}.tag = ${any};`;
  }
  if (type instanceof DictionaryType) {
    const given = value as Record<string, unknown>;
    return type.members
      .map(member => {
        const fallback = member.type instanceof DefaultType ? member.type.value : undefined;
        const field = Object.hasOwn(given, member.name) ? given[member.name] : fallback;
        return assign(member.type, `${target}.${member.fieldName}`, field);
      })
      .filter(text => text.length > 0)
      .join("\n");
  }
  throw new TypeError(`${type.tsType} cannot have a default`);
}

/** Statements that release what `target` holds, if anything. */
function releaseStatement(type: Type, target: string, elements: ElementFunctions): string {
  if (!isOwned(type)) return "";
  if (type instanceof DefaultType || type instanceof WithValueType)
    return releaseStatement(type.inner, target, elements);
  if (type instanceof OptionalType) {
    if (!holdsTag(type)) return releaseStatement(type.inner, target, elements);
    return `if (${target}.tag)\n${indent(releaseStatement(type.inner, `${target}.data.some`, elements), 4)}`;
  }
  if (type instanceof StringType || type instanceof BytesType) return `bindgen_release_string(${target});`;
  if (type instanceof RefType) return `bindgen_release_${type.adopt === "adopt" ? "array_buffer" : "blob"}(${target});`;
  if (type instanceof ArrayType)
    return `bindgen_release_vector(${addressOf(target)}, sizeof(${convertedType(type.element)}), ${elements.release(type.element)});`;
  if (type instanceof DictionaryType || type instanceof UnionType)
    return `${releaserName(type)}(${addressOf(target)});`;
  throw new TypeError(`${type.tsType} is not released`);
}

/** Statements for once every argument is converted. */
function readLast(type: Type, target: string, value: string, failure: string): string[] {
  if (type instanceof OptionalType || type instanceof WithValueType)
    return readLast(type.inner, target, value, failure);
  if (!(type instanceof BytesType) || !type.isView) return [];
  const { shared, held } = type.options;
  if (shared === "copied") {
    const fn = held === "borrowed" ? "bindgen_read_bytes_copying_shared" : "bindgen_copy_bytes_if_shared";
    return [`if (!${fn}(ctx, ${value}, &${target}))\n    ${failure}`];
  }
  return held === "borrowed" ? [`bindgen_read_bytes(${value}, &${target});`] : [];
}

const isAccepted = (type: NamedType): type is DictionaryType | UnionType =>
  (type instanceof DictionaryType || type instanceof UnionType) && type.accepted;

function declarationsOfConverted(type: DictionaryType | UnionType): string {
  const struct = `Extern${type.name}`;
  const { size, align } = type.layout();
  const members =
    type instanceof UnionType
      ? `    union {
${type.alternatives.map(a => `        ${declare(convertedType(a.type), a.name)};`).join("\n")}
    } data;
    uint8_t tag;`
      : type.members.map(member => `    ${declare(convertedType(member.type), member.fieldName)};`).join("\n");
  return `
${definitionsFor(type.dependencies)}typedef struct ${struct} {
${members}
} ${struct};
_Static_assert(sizeof(${struct}) == ${size} && _Alignof(${struct}) == ${align}, "the layout of ${struct} in Rust");
bool ${converterName(type)}(JSContext *ctx, LkValue value, const BindgenContext *context, ${struct} *result);
${isOwned(type) ? `void ${releaserName(type)}(${struct} *value);\n` : ""}`;
}

const declare = (type: string, name: string) => `${type}${type.endsWith("*") ? "" : " "}${name}`;

function sourceForEnumeration(type: EnumerationType): string {
  if (!type.accepted) return "";
  const rows = type.spellings.flatMap((spellings, i) => spellings.map(text => `{ ${cString(text)}, ${i} }`));
  const spellings = staticName(type.origin!, `${type.name}_spellings`);
  return `
static const BindgenSpelling ${spellings}[] = { ${rows.join(", ")} };
const BindgenEnumeration ${enumerationVariable(type)} = { ${cString(humanName(type)!.text)}, ${spellings}, ${rows.length} };
`;
}

/** What a failed conversion ends with. `result` was all zeros, and is again. */
const failedConversion = (type: DictionaryType | UnionType) =>
  isOwned(type)
    ? `failed:\n    ${releaserName(type)}(result);\n    *result = (Extern${type.name}){ 0 };\n    return false;`
    : "";

function sourceForDictionary(type: DictionaryType, elements: ElementFunctions): string {
  const failure = isOwned(type) ? "goto failed;" : "return false;";
  let nameIndex = type.firstMemberNameIndex;
  const members = type.members.map((member, i) => {
    const reads = member.names.map(name =>
      member.isPrivate
        ? `bindgen_private_member(ctx, object, LK_PRIVATE_${name})`
        : `bindgen_${type.webIDL ? "webidl_" : ""}member(ctx, object, ${nameIndex++})`,
    );
    const qualified = type.reportedAs ? `${type.reportedAs}.${member.name}` : member.name;
    const context =
      type.webIDL && !member.expected
        ? new StaticContext(`context${i}`, "BINDGEN_WEBIDL_MEMBER")
        : StaticContext.of(`context${i}`, qualified, member.expected);
    const failed = `if (member == LK_EMPTY)\n    ${failure}`;
    const lines = [
      `LkValue member = ${reads[0]};\n${failed}`,
      ...reads.slice(1).map(read => `if (member == LK_UNDEFINED) {\n    member = ${read};\n${indent(failed, 4)}\n}`),
    ];
    if (!member.type.takesUndefined)
      lines.push(
        `if (member == LK_UNDEFINED) {\n    bindgen_throw_required(ctx, ${context.reference()}, member);\n    ${failure}\n}`,
      );
    lines.push(
      convertInto(member.type, `result->${member.fieldName}`, "member", context, qualified, failure, elements),
    );
    return `    {\n${indent(`${context.definition}${lines.join("\n")}`, 8)}\n    }`;
  });
  const flags = [
    ...(type.allowArray ? [] : ["BINDGEN_REFUSE_ARRAY"]),
    ...(type.nonObjectAsEmpty ? ["BINDGEN_NON_OBJECT_AS_EMPTY"] : []),
    ...(type.nonObjectAsEmpty === "typeof" ? ["BINDGEN_FUNCTION_AS_EMPTY"] : []),
    ...(type.webIDL ? ["BINDGEN_WEB_IDL_DICTIONARY"] : []),
  ];
  const empty = type.nonObjectAsEmpty
    ? `    if (object == LK_UNDEFINED) {
${indent(assign(type, "(*result)", {}), 8)}
        return true;
    }
`
    : "";
  return `
bool ${converterName(type)}(JSContext *ctx, LkValue value, const BindgenContext *context, Extern${type.name} *result)
{
    LkValue object = bindgen_dictionary_object(ctx, value, context, ${cString(type.reportedAs || type.name)}, ${flags.join(" | ") || "0"});
    if (object == LK_EMPTY)
        return false;
${empty}${members.join("\n")}
    return true;
${failedConversion(type)}
}
${releaser(type, elements)}${
    type.fromJS
      ? `
bool Bun__Bindgen__${type.name}__fromJS(JSContext *ctx, LkValue value, Extern${type.name} *result)
{
    *result = (Extern${type.name}){ 0 };
    return ${converterName(type)}(ctx, value, NULL, result);
}
`
      : ""
  }`;
}

function releaser(type: DictionaryType | UnionType, elements: ElementFunctions): string {
  if (!isOwned(type)) return "";
  const body =
    type instanceof UnionType
      ? `switch (value->tag) {
${type.alternatives
  .map((a, i) => ({ i, text: releaseStatement(a.type, `value->data.${a.name}`, elements) }))
  .filter(({ text }) => text)
  .map(({ i, text }) => `case ${i}:\n${indent(text, 4)}\n    break;`)
  .join("\n")}
}`
      : type.members
          .map(member => releaseStatement(member.type, `value->${member.fieldName}`, elements))
          .filter(text => text)
          .join("\n");
  return `
void ${releaserName(type)}(Extern${type.name} *value)
{
${indent(body, 4)}
}
`;
}

/** A union names the alternative before it converts, so that what is released is what it holds. */
function sourceForUnion(type: UnionType, elements: ElementFunctions): string {
  const failure = isOwned(type) ? "goto failed;" : "return false;";
  const take = (candidates: readonly number[]): string =>
    candidates
      .map(i => {
        const { name, type: alternative } = type.alternatives[i];
        if (alternative instanceof UnitType) return `result->tag = ${i};\nreturn true;`;
        const convert = `result->tag = ${i};\n${convertInto(alternative, `result->data.${name}`, "value", givenContext, "", failure, elements)}\nreturn true;`;
        const mayRefuse = alternative.refuses && !(refusesNonObjects(alternative) && i === candidates.at(-1));
        return mayRefuse ? `if (${takesCondition(alternative, "value")}) {\n${indent(convert, 4)}\n}` : convert;
      })
      .join("\n");
  const mayMatchNone = (candidates: readonly number[]) => {
    const last = type.alternatives[candidates.at(-1) ?? -1]?.type;
    return !last || (!!last.refuses && !refusesNonObjects(last));
  };
  const { outcomes, other } = outcomesByKind("value", type.alternativesByKind);
  const branches = outcomes.map(({ outcome, condition }) =>
    outcome.length === 0
      ? `if (${condition})\n    goto none;`
      : `if (${condition}) {\n${indent(take(outcome), 4)}${mayMatchNone(outcome) ? "\n    goto none;" : ""}\n}`,
  );
  const reachesNone = [...outcomes.map(({ outcome }) => outcome), other].some(mayMatchNone);
  const needsLabel = outcomes.some(({ outcome }) => mayMatchNone(outcome));
  const expected = humanNameOfAlternatives(type);
  const none = expected
    ? `bindgen_throw_no_match(ctx, context, value, ${cString(expected.text)});`
    : `bindgen_throw_unsupported(ctx, context, value);`;
  return `
bool ${converterName(type)}(JSContext *ctx, LkValue value, const BindgenContext *context, Extern${type.name} *result)
{
${indent([...branches, ...(other.length > 0 ? [take(other)] : [])].join("\n"), 4)}
${reachesNone ? `${needsLabel ? "none:\n" : ""}    ${none}\n    return false;` : ""}
${failedConversion(type)}
}
${releaser(type, elements)}`;
}

const hostFunctionSymbol = (fn: FunctionDefinition) =>
  fn.exportName ?? `bindgen_${fn.origin!.namespace}_${hostFunctionName(fn)}`;
/** What makes the object of a namespace, and what gives the constructor of a class: `LkValue f(JSContext *)`. */
export const namespaceCreator = (namespace: NamespaceDefinition) =>
  `bindgen_${namespace.functions[0].origin!.namespace}_${namespaceCreatorName(namespace)}`;

const hostFunctionPrototype = (name: string) => `LkValue ${name}(JSContext *ctx, LkCallFrame *frame)`;

const parameterType = (type: Type) => `${externType(type)}${isPassedByPointer(type) ? " *" : ""}`;

const externDeclaration = (symbol: string, signature: Signature, leading: readonly string[], returns = "LkValue") =>
  `BINDGEN_HOST_CALL ${declare(returns, symbol)}(${[
    "JSContext *",
    ...leading,
    ...signature.args.map(({ type }) => (type instanceof RestType ? "const LkValue *, size_t" : parameterType(type))),
  ].join(", ")});\n`;

interface Call {
  symbol: string;
  leading?: readonly string[];
  /** Statements that end with `call`. Default: they return it. */
  finish?: (call: string) => string[];
  /** The arguments are the parameters `parameter0`.., not those of the frame. */
  fromParameters?: boolean;
  /** What is returned if it throws. */
  failure?: string;
  /** Statements that can run JavaScript, given what to run if they fail. */
  afterConversions?: (failure: string) => string[];
  removal?: Removal;
  /** The caller has written the check of `removal` itself, to have it before what it does in front of the body. */
  isChecked?: boolean;
}

/** The feature that a call into Rust is behind, if `--trim` can leave it out. */
interface Removal {
  feature: number;
}

function removalOf(feature: string | undefined): Removal | undefined {
  if (feature === undefined) return undefined;
  return { feature: featureNamed(removableFeatures(), feature).index };
}

/** Throws `ERR_FEATURE_REMOVED` if the feature is not in the executable. It comes before anything that runs JavaScript. */
function checkStatements(removal: Removal | undefined, failure = "return LK_EMPTY;"): string[] {
  return removal ? [`if (!bindgen_includes(ctx, ${removal.feature}))\n    ${failure}`] : [];
}

/** Tells the link that the call of `symbol` behind it is behind the check. */
function recordStatements(removal: Removal | undefined, symbol: string): string[] {
  return removal ? [`BINDGEN_RECORD_REMOVABLE(${removal.feature}, BINDGEN_STUB_THROW, ${symbol});`] : [];
}

const statementsText = (statements: readonly string[]) =>
  statements.map(statement => `${indent(statement, 4)}\n`).join("");

/** Both, for a call that nothing has to be converted for. */
const guardText = (removal: Removal | undefined, symbol: string) =>
  statementsText([...checkStatements(removal), ...recordStatements(removal, symbol)]);

function removalOfMember(type: ClassType, declared?: Signature, ofModule?: string): Removal | undefined {
  return removalOf(declared?.removable ?? type.removable ?? ofModule);
}

/** Statements that convert the arguments and call the function. */
function callBody(signature: Signature, call: Call, elements: ElementFunctions): string {
  const {
    symbol,
    leading = [],
    finish = text => [`return ${text};`],
    fromParameters,
    failure = "return LK_EMPTY;",
  } = call;
  const { args } = signature;
  const owned = args.map(({ type }) => isOwned(type));
  const fails = owned.some(Boolean) ? "goto failed;" : failure;
  const declarations: string[] = [];
  const lines = call.isChecked ? [] : checkStatements(call.removal, failure);
  const last: string[] = [];
  args.forEach(({ type }, i) => {
    if (type instanceof VariadicType) return;
    const passed = fromParameters
      ? `parameter${i}`
      : `${isIfPassed(type) ? "bindgen_argument_or_empty" : "bindgen_argument"}(frame, ${i})`;
    if (type instanceof RestType) {
      if (type.element.cppPrepare("") === null) {
        declarations.push(`BindgenArguments argument${i} = bindgen_arguments_from(frame, ${i});`);
        return;
      }
      declarations.push(`BindgenArguments argument${i};`);
      lines.push(`if (!bindgen_strings_of_string_objects(ctx, frame, ${i}, &argument${i}))\n    ${fails}`);
      return;
    }
    declarations.push(`LkValue argument${i} = ${passed};`, `${declare(convertedType(type), `converted${i}`)} = { 0 };`);
    if (type.cppPrepare("") !== null)
      lines.push(
        `argument${i} = bindgen_string_of_string_object(ctx, argument${i});\nif (argument${i} == LK_EMPTY)\n    ${fails}`,
      );
  });
  for (const i of signature.conversionOrder) {
    const { name, type, expected, validatorExpects } = args[i];
    if (type instanceof VariadicType) continue;
    const context = StaticContext.of(`context${i}`, name, expected, validatorExpects, type instanceof RestType);
    let text = "";
    if (type instanceof RestType) {
      if (!(type.element instanceof LocalStringType)) continue;
      text = `if (!bindgen_require_strings(ctx, argument${i}, ${context.reference()}))\n    ${fails}`;
    } else {
      text = convertInto(type, `converted${i}`, `argument${i}`, context, name, fails, elements);
      last.push(...readLast(type, `converted${i}`, `argument${i}`, fails));
    }
    lines.push(`${context.definition}${text}`);
  }
  if (call.afterConversions) lines.push(...call.afterConversions(fails));
  if (signature.checksTermination) lines.push(`if (!bindgen_check_termination(ctx))\n    ${fails}`);
  lines.push(...last);
  const passed = args.map(({ type }, i) => {
    if (type instanceof VariadicType) return `bindgen_arguments_from(frame, ${i})`;
    if (type instanceof RestType) return `argument${i}.data, argument${i}.length`;
    if (!type.passesValue) return isPassedByPointer(type) ? `&converted${i}` : `converted${i}`;
    lines.push(`${externType(type)} passed${i} = { converted${i}, argument${i} };`);
    return isPassedByPointer(type) ? `&passed${i}` : `passed${i}`;
  });
  lines.push(...recordStatements(call.removal, symbol));
  lines.push(...finish(`${symbol}(${["ctx", ...leading, ...passed].join(", ")})`));
  if (owned.some(Boolean)) {
    const releases = args.flatMap(({ type }, i) => releaseStatement(type, `converted${i}`, elements) || []);
    lines.push(`failed:\n${releases.join("\n")}\n${failure}`);
  }
  return indent([...declarations, ...lines].join("\n"), 4);
}

/** `requiredArguments`. As in Node, the message names every one of them, however many the call has. */
function throwIfArgumentsMissing(signature: Signature): string {
  const names = signature.args.slice(0, signature.requiredArguments).map(arg => `"${arg.name}"`);
  if (names.length === 0) return "";
  const message = signature.webIDL
    ? "Not enough arguments"
    : `The ${new Intl.ListFormat("en").format(names)} argument${names.length > 1 ? "s" : ""} must be specified`;
  return `    if (frame->argc < ${names.length})
        return bindgen_throw_missing_arguments(ctx, ${cString(message)});
`;
}

/** Defines the host function `name`. `takeThis` declares `self`, which is then the thunks' first argument. */
function hostFunction(
  name: string,
  linkage: string,
  fn: FunctionDefinition,
  body: (signature: Signature) => string,
  takeThis: string,
  local = name,
): string {
  if (fn.signatures[0].rejects) {
    const throwing = `${local}_or_throw`;
    return `${hostFunctionBody(throwing, "static ", fn, body, takeThis)}
${linkage}${hostFunctionPrototype(name)}
{
    return ${fn.signatures[0].webIDL ? "bindgen_reject_unless_stopped" : "bindgen_reject_if_thrown"}(ctx, ${throwing}(ctx, frame));
}
`;
  }
  return hostFunctionBody(name, linkage, fn, body, takeThis, local);
}

function hostFunctionBody(
  name: string,
  linkage: string,
  fn: FunctionDefinition,
  body: (signature: Signature) => string,
  takeThis: string,
  local = name,
): string {
  const begin = `${linkage}${hostFunctionPrototype(name)}\n{\n${takeThis}${throwIfArgumentsMissing(fn.signatures[0])}`;
  if (fn.signatures.length === 1) return `${begin}${body(fn.signatures[0])}\n}\n`;
  const [parameter, passed] = takeThis ? [", LkValue self", ", self"] : ["", ""];
  const overloads = fn.signatures.map(
    signature => `static LkValue ${local}${overloadSuffix(fn, signature)}(JSContext *ctx, LkCallFrame *frame${parameter})
{
${body(signature)}
}
`,
  );
  const dispatchTo = (dispatch: OverloadDispatch): string => {
    if (dispatch instanceof Signature) return `return ${local}${overloadSuffix(fn, dispatch)}(ctx, frame${passed});`;
    const branch = (condition: string, next: OverloadDispatch) => {
      const text = indent(dispatchTo(next), 4);
      return `if (${condition})${next instanceof Signature ? `\n${text}` : ` {\n${text}\n}`}`;
    };
    if ("passed" in dispatch)
      return `${branch(`frame->argc <= ${dispatch.argument}`, dispatch.notPassed)}\n${dispatchTo(dispatch.passed)}`;
    const argument = `argument${dispatch.argument}`;
    const { outcomes, other } = outcomesByKind(argument, dispatch.byKind);
    return [
      `LkValue ${argument} = bindgen_argument(frame, ${dispatch.argument});`,
      ...outcomes.map(({ outcome, condition }) => branch(condition, outcome)),
      dispatchTo(other),
    ].join("\n");
  };
  return `${overloads.join("")}${begin}${indent(dispatchTo(fn.dispatch), 4)}\n}\n`;
}

const jsToNativeSymbol = (stem: string, name: string) => `js2native_bindgen_${stem}_${name}`;

function sourceForFunction(fn: FunctionDefinition, elements: ElementFunctions, ofModule?: string): string {
  const { stem } = fn.origin!;
  const [first] = fn.signatures;
  const removal = removalOf(first.removable ?? ofModule);
  const definitions = definitionsFor(fn.signatures.flatMap(signature => signature.args.map(arg => arg.type)));
  if (fn.isValue) {
    const [signature] = fn.signatures;
    const symbol = thunkSymbol(fn, signature);
    return `
${definitions}${externDeclaration(symbol, signature, [])}BINDGEN_HOST_CALL LkValue ${jsToNativeSymbol(stem, fn.name)}(JSContext *ctx)
{
${callBody(signature, { symbol, removal }, elements)}
}
`;
  }
  const thisValue = "frame->new_target != LK_UNDEFINED ? frame->new_target : frame->this_value";
  const leading = [...(fn.passThis ? [thisValue] : []), ...(fn.passCallee ? ["frame->callee"] : [])];
  const name = hostFunctionSymbol(fn);
  const declarations = fn.signatures.map(signature =>
    externDeclaration(
      thunkSymbol(fn, signature),
      signature,
      leading.map(() => "LkValue"),
    ),
  );
  const functionName = fn.namedAsBound ? `bound ${fn.jsName}` : fn.jsName;
  return `
${definitions}${declarations.join("")}${hostFunction(
    name,
    "",
    fn,
    signature => callBody(signature, { symbol: thunkSymbol(fn, signature), leading, removal }, elements),
    "",
    name.startsWith("bindgen_") ? name : staticName(fn.origin!, name),
  )}
BINDGEN_HOST_CALL LkValue ${jsToNativeSymbol(stem, fn.name)}(JSContext *ctx)
{
    return bindgen_create_function(ctx, ${cString(functionName)}, ${fn.length}, ${name});
}
`;
}

interface Row {
  name: string;
  kind: "FUNCTION" | "ACCESSOR" | "ACCESSOR_IGNORING_ASSIGNMENT" | "CONSTANT" | "LIVE_DATA" | "BUILTIN" | "ALIAS";
  key?: "SYMBOL" | "INSPECT" | "PRIVATE";
  writable?: boolean;
  enumerable?: boolean;
  configurable?: boolean;
  length?: number;
  privateName?: string;
  function?: string;
  constant?: number;
  setter?: string;
  text?: string;
}

function rowText(row: Row): string {
  const flags = [
    ...(row.writable ? ["JS_PROP_WRITABLE"] : []),
    ...(row.enumerable ? ["JS_PROP_ENUMERABLE"] : []),
    ...(row.configurable ? ["JS_PROP_CONFIGURABLE"] : []),
  ];
  const fields = [
    `.name = ${cString(row.name)}`,
    `.kind = BINDGEN_${row.kind}`,
    ...(row.key ? [`.key = BINDGEN_KEY_${row.key}`] : []),
    ...(flags.length > 0 ? [`.flags = ${flags.join(" | ")}`] : []),
    ...(row.length ? [`.length = ${row.length}`] : []),
    ...(row.privateName ? [`.private_name = LK_PRIVATE_${row.privateName}`] : []),
    ...(row.function ? [`.function = ${row.function}`] : []),
    ...(row.constant === undefined ? [] : [`.constant = ${row.constant}`]),
    ...(row.setter ? [`.setter = ${row.setter}`] : []),
    ...(row.text === undefined ? [] : [`.text = ${cString(row.text)}`]),
  ];
  return `    { ${fields.join(", ")} },`;
}

const table = (name: string, rows: readonly Row[]) =>
  rows.length > 0 ? `static const BindgenProperty ${name}[] = {\n${rows.map(rowText).join("\n")}\n};\n` : "";

const methodName = (type: ClassType, fn: FunctionDefinition) =>
  staticName(type.origin!, methodHostFunctionName(type, fn));

const getterName = (type: ClassType, getter: { name: string; isStatic?: boolean }) =>
  staticName(type.origin!, getterHostFunctionName(type, getter));

const setterName = (type: ClassType, getter: { name: string; isStatic?: boolean }) =>
  getterName(type, getter).replace("Getter_", "Setter_");

const keyOf = (name: string): Pick<Row, "name" | "key"> => {
  if (name === "@@inspectCustom") return { name: "inspectCustom", key: "INSPECT" };
  const symbol = wellKnownSymbol(name);
  return symbol ? { name: symbol, key: "SYMBOL" } : { name };
};

/** The properties that the schema declares, in its order. A symbol's come after the others, as in C++. */
function rowsOf(type: ClassType, members: readonly ClassMember[]): Row[] {
  const rows: Row[] = [];
  const functionFlags = ({ writable, enumerable, configurable }: Partial<Method>) => ({
    writable: writable ?? type.writable,
    enumerable: enumerable ?? type.enumerable,
    configurable: configurable ?? type.configurable,
  });
  const hidden = { writable: true, configurable: true };
  const functionRow = (fn: FunctionDefinition): Row => {
    const method = fn.signatures[0] as Method;
    const row = { kind: "FUNCTION", length: fn.length, function: methodName(type, fn) } as const;
    if (method.privateSymbol)
      return { ...row, name: fn.name, key: "PRIVATE", privateName: method.privateSymbol, text: fn.name };
    if (!wellKnownSymbol(fn.name)) return { ...row, name: fn.name, ...functionFlags(method) };
    return { ...row, ...keyOf(fn.name), ...hidden, text: method.functionName ?? `[${symbolDescription(fn.name)}]` };
  };
  const isKeyedByString = (member: ClassMember) =>
    !wellKnownSymbol(member.name) &&
    !(member instanceof FunctionDefinition && (member.signatures[0] as Method).privateSymbol);
  for (const member of members) {
    if (member instanceof Alias || !isKeyedByString(member)) continue;
    if (member instanceof FunctionDefinition) {
      rows.push(functionRow(member));
    } else if (member instanceof Builtin) {
      rows.push({
        name: member.name,
        kind: "BUILTIN",
        ...hidden,
        enumerable: true,
        text: memberIdentifier(member.name),
      });
    } else if (member instanceof Constant) {
      rows.push({
        name: member.name,
        kind: "CONSTANT",
        enumerable: member.enumerable ?? type.enumerable,
        configurable: isConstantConfigurable(type, member),
        writable: member.writable,
        constant: member.value,
      });
    } else if (member instanceof ImportedFunction) {
      const { configurable, writable, definition } = member;
      rows.push({
        name: member.name,
        kind: "FUNCTION",
        ...functionFlags({ configurable, writable }),
        length: definition.length,
        function: hostFunctionSymbol(definition),
      });
    } else {
      rows.push(getterRow(type, member));
    }
  }
  const fns = members.filter(member => member instanceof FunctionDefinition);
  rows.push(...fns.filter(fn => (fn.signatures[0] as Method).privateSymbol).map(functionRow));
  for (const alias of members.filter(member => member instanceof Alias)) {
    const fn = type.functions.find(fn => fn.name === alias.target)!;
    const flags = wellKnownSymbol(alias.name) ? hidden : functionFlags(fn.signatures[0] as Method);
    rows.push({ ...keyOf(alias.name), kind: "ALIAS", ...flags, text: alias.target });
  }
  rows.push(...fns.filter(fn => wellKnownSymbol(fn.name)).map(functionRow));
  for (const builtin of members.filter(member => member instanceof Builtin && wellKnownSymbol(member.name)))
    rows.push({ ...keyOf(builtin.name), kind: "BUILTIN", ...hidden, text: memberIdentifier(builtin.name) });
  return rows;
}

function getterRow(type: ClassType, getter: Getter | InternalFieldAccessor): Row {
  const isGetter = getter instanceof Getter;
  const isAssignable = getter.hasSetter || (isGetter && (getter.writable || getter.hasLenientSetter));
  const ignoresAssignment = isGetter && getter.ignoresAssignment === true;
  return {
    name: getter.name,
    kind:
      isGetter && getter.looksLikeData ? "LIVE_DATA" : ignoresAssignment ? "ACCESSOR_IGNORING_ASSIGNMENT" : "ACCESSOR",
    enumerable: getter.enumerable ?? type.enumerable,
    configurable: (isGetter ? getter.configurable : undefined) ?? type.configurable,
    function: getterName(type, getter),
    setter: isAssignable ? setterName(type, getter) : undefined,
  };
}

const lkReturn = "    return LK_EMPTY;";

function methodSource(
  type: ClassType,
  declared: FunctionDefinition,
  elements: ElementFunctions,
  ofModule?: string,
): string {
  const removal = removalOfMember(type, declared.signatures[0], ofModule);
  const throughCaller = isCalledByProtoCaller(type, declared);
  const { standInForThis, receiver, invalidThis } = declared.signatures[0] as Method;
  const isStatic = isStaticFunction(declared);
  const self = `&${classVariable(type)}`;
  const standIn = standInForThis && standInSymbolName(type, standInForThis);
  const callerSignature = { args: protoCallerArguments } as unknown as Signature;
  const declarations = declared.signatures.map(method =>
    externDeclaration(
      methodSymbolName(type, method as Method),
      throughCaller ? callerSignature : method,
      isStatic ? [] : ["LkValue"],
    ),
  );
  const refuse = {
    undefined: "return LK_UNDEFINED;",
    throwAsNode: `return bindgen_throw_invalid_this_as_node(ctx, ${self});`,
    throwAsMember: `return bindgen_throw_invalid_this_as_webidl(ctx, ${self}, ${cString(declared.name)});`,
    throwAsReceiver: `return bindgen_throw_incompatible_receiver(ctx, ${cString(declared.name)});`,
    throw: type.webIDL
      ? `return bindgen_throw_invalid_this_as_webidl(ctx, ${self}, ${cString(declared.name)});`
      : `return bindgen_throw_invalid_this(ctx, frame, ${self});`,
    accept: "",
  }[invalidThis];
  const takeThis = isStatic
    ? ""
    : receiver === "value"
      ? "    LkValue self = frame->this_value;\n"
      : declared === type.callInstance
        ? "    LkValue self = frame->callee;\n"
        : `    LkValue self = bindgen_receiver(frame, ${self});
${standIn ? `    if (self == LK_EMPTY)\n        self = ${standIn}(ctx, frame->this_value);\n` : ""}    if (self == LK_EMPTY)
        ${refuse}
`;
  const body = (method: Signature) => {
    const symbol = methodSymbolName(type, method as Method);
    if (throughCaller)
      return `${guardText(removal, symbol)}    return ${symbol}(ctx, self, frame->callee, bindgen_arguments_from(frame, 0));`;
    return callBody(method, { symbol, leading: isStatic ? [] : ["self"], removal }, elements);
  };
  return `
${definitionsFor(declared.signatures.flatMap(signature => signature.args.map(arg => arg.type)))}${declarations.join("")}${
    standIn ? `BINDGEN_HOST_CALL LkValue ${standIn}(JSContext *, LkValue);\n` : ""
  }${hostFunction(methodName(type, declared), "static ", declared, body, takeThis)}`;
}

function accessorReceiver(type: ClassType, getter: Getter, access: "getter" | "setter"): string {
  if (getter.receiver === "value") return "    LkValue self = frame->this_value;\n";
  const self = `&${classVariable(type)}`;
  const name = cString(getter.name);
  const refuse =
    getter.invalidThis === "undefined"
      ? "return LK_UNDEFINED;"
      : getter.invalidThis === "throwAsNode"
        ? `return bindgen_throw_invalid_this_as_node(ctx, ${self});`
        : getter.invalidThis === "throwAsMember"
          ? `return bindgen_throw_invalid_this_as_webidl(ctx, ${self}, ${name});`
          : getter.invalidThis === undefined
            ? `return bindgen_throw_invalid_${access}_this(ctx, ${self}, ${name});`
            : type.webIDL
              ? `return bindgen_throw_invalid_this_as_webidl(ctx, ${self}, ${name});`
              : `return bindgen_throw_invalid_this(ctx, frame, ${self});`;
  return `    LkValue self = bindgen_receiver(frame, ${self});
    if (self == LK_EMPTY)
        ${refuse}
`;
}

function getterSource(type: ClassType, getter: Getter, elements: ElementFunctions, ofModule?: string): string {
  const removal = removalOfMember(type, undefined, ofModule);
  const get = getterSymbolName(type, getter);
  const guard = guardText(removal, get);
  const field = getter.internalField && fieldOffset(type, getter.internalField);
  const compute = !getter.internalField
    ? `${guard}    return ${get}(ctx, self);`
    : `    LkValue cached = bindgen_field(self, ${field});
    if (cached != LK_EMPTY)
        return cached;
${guard}    LkValue result = ${get}(ctx, self);
    if (result != LK_EMPTY)
        bindgen_set_field(self, ${field}, result);
    return result;`;
  const read = getter.isStatic
    ? `BINDGEN_HOST_CALL LkValue ${get}(JSContext *, LkValue, const void *);
static ${hostFunctionPrototype(getterName(type, getter))}
{
${guard}    return ${get}(ctx, frame->this_value, NULL);
}
`
    : `BINDGEN_HOST_CALL LkValue ${get}(JSContext *, LkValue);
static ${hostFunctionPrototype(getterName(type, getter))}
{
${accessorReceiver(type, getter, "getter")}${compute}
}
`;
  return `\n${read}${setterSource(type, getter, elements, removal)}`;
}

function setterSource(type: ClassType, getter: Getter, elements: ElementFunctions, removal?: Removal): string {
  const name = `static ${hostFunctionPrototype(setterName(type, getter))}`;
  if (getter.writable)
    return `${name}
{
    return bindgen_put_field(ctx, frame, &${classVariable(type)}, ${cString(getter.name)}, ${fieldOffset(type, getter.internalField!)});
}
`;
  if (getter.hasLenientSetter)
    return `${name}
{
    return LK_UNDEFINED;
}
`;
  if (!getter.hasSetter) return "";
  const symbol = setterSymbolName(type, getter);
  const context = StaticContext.of("context", `${type.name}.${getter.name}`, undefined);
  const owned = isOwned(getter.type);
  const failure = owned ? "goto failed;" : "return LK_EMPTY;";
  const check = statementsText(checkStatements(removal));
  const record = statementsText(recordStatements(removal, symbol));
  const convert = convertInto(getter.type, "converted", "assigned", context, getter.name, failure, elements);
  const release = owned
    ? `\nfailed:\n${indent(releaseStatement(getter.type, "converted", elements), 4)}\n${lkReturn}`
    : "";
  return `${definitionsFor([getter.type])}BINDGEN_HOST_CALL bool ${symbol}(${["JSContext *", ...(getter.isStatic ? [] : ["LkValue"]), externType(getter.type)].join(", ")});
${name}
{
${getter.isStatic ? "" : accessorReceiver(type, getter, "setter")}${check}    LkValue assigned = bindgen_argument(frame, 0);
    ${declare(convertedType(getter.type), "converted")} = { 0 };
${indent(`${context.definition}${convert}`, 4)}
${record}    return ${symbol}(${["ctx", ...(getter.isStatic ? [] : ["self"]), "converted"].join(", ")}) ? LK_UNDEFINED : LK_EMPTY;${release}
}
`;
}

/** Of a field of the class or of its base. */
function fieldOffset(type: ClassType, field: string): number {
  const index = type.internalFields.indexOf(field);
  if (index >= 0) return offsetOfInternalField(type, index);
  assert(type.base, `${type.name} has no internal field ${field}`);
  return fieldOffset(type.base, field);
}

function internalFieldAccessorSource(type: ClassType, accessor: InternalFieldAccessor): string {
  const holdsString = type.internalFieldClasses.get(accessor.internalField)?.typeOfJSValue instanceof LocalStringType;
  const ifEmpty = holdsString ? "bindgen_empty_string(ctx)" : accessor.ifEmpty === null ? "LK_NULL" : "LK_UNDEFINED";
  const args = `ctx, frame, &${classVariable(type)}, ${cString(accessor.name)}, ${fieldOffset(type, accessor.internalField)}`;
  return `
static ${hostFunctionPrototype(getterName(type, accessor))}
{
    return bindgen_get_field(${args}, ${ifEmpty});
}
${
  accessor.hasSetter
    ? `static ${hostFunctionPrototype(setterName(type, accessor))}
{
    return bindgen_put_field(${args});
}
`
    : ""
}`;
}

/** Bun wrote these constructors by hand: a call without `new` throws what a class of JavaScript throws. */
const calledAsClass = new Set(["WebView"]);

function constructorSource(type: ClassType, elements: ElementFunctions, ofModule?: string): string {
  const { construct } = type;
  if (!construct) return "";
  const removal = removalOfMember(type, construct.signatures[0], ofModule);
  const self = `&${classVariable(type)}`;
  const name = staticName(type.origin!, `construct${type.name}`);
  const called = type.call
    ? `return ${methodName(type, type.call)}(ctx, frame);`
    : type.webIDL && type.illegalConstructor
      ? `return bindgen_throw_illegal_constructor(ctx, ${self});`
      : calledAsClass.has(type.name)
        ? `return bindgen_throw_called_as_class(ctx, ${self});`
        : `return bindgen_throw_called_without_new(ctx, ${self});`;
  const takeThis = `    if (frame->new_target == LK_UNDEFINED)\n        ${called}\n`;
  if (type.illegalConstructor)
    return `
static ${hostFunctionPrototype(name)}
{
${takeThis}    return bindgen_throw_illegal_constructor(ctx, ${self});
}
`;
  const returnsPointer = type.refCounted && !type.passStructure;
  const onDemand = type.structureOnDemand;
  const declarations = construct.signatures.map(signature =>
    externDeclaration(
      constructSymbolName(type, signature),
      signature,
      returnsPointer ? [] : onDemand ? ["LkCallFrame *"] : ["LkValue"],
      returnsPointer ? "void *" : "LkValue",
    ),
  );
  const takePrototype = `LkValue prototype = bindgen_prototype_for_new_target(ctx, frame, ${self});`;
  const body = (signature: Signature) => {
    const symbol = constructSymbolName(type, signature);
    if (onDemand) return callBody(signature, { symbol, leading: ["frame"], removal }, elements);
    if (type.webIDL)
      return `    LkValue prototype;
${callBody(
  signature,
  {
    symbol,
    removal,
    leading: ["prototype"],
    afterConversions: failure => [
      `prototype = bindgen_prototype_for_new_target(ctx, frame, ${self});\nif (prototype == LK_EMPTY)\n    ${failure}`,
    ],
  },
  elements,
)}`;
    const finish = (call: string) => [
      `void *wrapped = ${call};`,
      `return wrapped ? bindgen_create(ctx, ${self}, prototype, wrapped) : LK_EMPTY;`,
    ];
    const call = returnsPointer ? { symbol, finish } : { symbol, leading: ["prototype"] };
    return `${statementsText(checkStatements(removal))}    ${takePrototype}
    if (prototype == LK_EMPTY)
    ${lkReturn}
${callBody(signature, { ...call, removal, isChecked: true }, elements)}`;
  };
  const text = hostFunctionBody(name, "static ", construct, body, "");
  const open = `static ${hostFunctionPrototype(name)}\n{\n`;
  return `
${definitionsFor(construct.signatures.flatMap(signature => signature.args.map(arg => arg.type)))}${declarations.join("")}${text.replace(open, `${open}${takeThis}`)}`;
}

function ownClocksSource(type: ClassType): string {
  if (type.ownClocks.length === 0) return "";
  const id = (clock: Method) => staticName(type.origin!, `js${type.name}InstanceFunction_${clock.name}`);
  const clocks = staticName(type.origin!, `${type.name}_clocks`);
  const rows = type.ownClocks.map((clock): Row => ({
    name: clock.name,
    kind: "FUNCTION",
    writable: true,
    enumerable: true,
    configurable: true,
    function: id(clock),
  }));
  return `${type.ownClocks
    .map(
      clock => `
${externDeclaration(methodSymbolName(type, clock), clock, [], "double")}static ${hostFunctionPrototype(id(clock))}
{
    return bindgen_double(${methodSymbolName(type, clock)}(ctx));
}
`,
    )
    .join("")}${table(clocks, rows)}
void ${symbolName(type, "putOwnClocks")}(JSContext *ctx, LkValue object)
{
    bindgen_put_functions(ctx, object, ${clocks}, ${rows.length});
}
`;
}

/** `calledFromCpp` of a method that JavaScript can call too: it converts its arguments as a call from JavaScript does. */
const calledFromCName = (type: ClassType, method: Method) => `bindgen_${type.name}_${method.name}`;
const calledFromCPrototype = (type: ClassType, method: Method) =>
  `LkValue ${calledFromCName(type, method)}(${["JSContext *ctx", "LkValue self", ...method.args.map((_, i) => `LkValue parameter${i}`)].join(", ")})`;
function calledFromCSource(type: ClassType, method: Method, elements: ElementFunctions, ofModule?: string): string {
  const removal = removalOfMember(type, method, ofModule);
  const call = { symbol: methodSymbolName(type, method), leading: ["self"], fromParameters: true, removal };
  return `
${calledFromCPrototype(type, method)}
{
${callBody(method, call, elements)}
}
`;
}

const jsTypes = {
  "JSC::ObjectType": "BINDGEN_TYPE_OBJECT",
  "WebCore::JSDOMWrapperType": "BINDGEN_TYPE_DOM_WRAPPER",
  "WebCore::JSEventType": "BINDGEN_TYPE_EVENT",
  "WebCore::JSAsJSONType": "BINDGEN_TYPE_AS_JSON",
};

/** `.finalize` of a class that can be removed: nothing makes an instance then, so it has nothing to do. */
function guardedFinalizeSource(type: ClassType, removal: Removal): string {
  const symbol = classSymbolName(type, "finalize");
  return `static void ${staticName(type.origin!, `${type.name}_finalize`)}(void *payload)
{
    if (Bun__RemovableFeature__isRemoved(${removal.feature}))
        return;
    BINDGEN_RECORD_REMOVABLE(${removal.feature}, BINDGEN_STUB_IGNORE, ${symbol});
    ${symbol}(payload);
}
`;
}

function classSource(type: ClassType, elements: ElementFunctions, ofModule?: string): string {
  const { name } = type;
  const removalOfClass = type.hasOwnStruct ? removalOfMember(type, undefined, ofModule) : undefined;
  const self = classVariable(type);
  const prototypeRows = rowsOf(type, type.protoMembers);
  const constructorRows = rowsOf(type, type.staticMembers);
  const ownRows = type.ownGetters.map(getter => getterRow(type, getter));
  const sizes = (["memoryCost", "estimatedSize"] as const).filter(key => type[key]);
  const flags = [
    ...(type.refCounted ? ["BINDGEN_REF_COUNTED"] : []),
    ...(type.webIDL ? ["BINDGEN_WEB_IDL"] : []),
    ...(type.construct ? ["BINDGEN_HAS_CONSTRUCTOR"] : []),
    ...(type.forBind ? ["BINDGEN_FOR_BIND"] : []),
    ...(type.immutablePrototype ? ["BINDGEN_IMMUTABLE_PROTOTYPE"] : []),
    ...(type.noConstructorProperty ? ["BINDGEN_NO_CONSTRUCTOR_PROPERTY"] : []),
    ...(type.inheritsToStringTag ? ["BINDGEN_INHERITS_TO_STRING_TAG"] : []),
  ];
  const prototypeBase =
    type.forBind || type.callInstance ? "FUNCTION" : (type.prototypeBase?.toUpperCase() ?? "OBJECT");
  const structSize = symbolName(type.structOwner, "structSize");
  const hasStructSize = type.refCounted || type.structOwner.structSize === undefined;
  const tableName = (id: string) => staticName(type.origin!, `${name}_${id}`);
  const properties = (field: string, id: string, rows: readonly Row[]) =>
    rows.length > 0 ? [`.${field}_properties = ${tableName(id)}`, `.${field}_count = ${rows.length}`] : [];
  const errorCodeIfCalled = errorCode(type.errorCodeIfCalled ?? "ERR_ILLEGAL_CONSTRUCTOR");
  const fields = [
    `.name = ${cString(name)}`,
    `.class_name = ${cString(type.className)}`,
    ...(type.constructorName ? [`.constructor_name = ${cString(type.constructorName)}`] : []),
    ...(type.base ? [`.base = &${classVariable(type.base)}`] : []),
    `.index = ${type.classIndex}`,
    ...(flags.length > 0 ? [`.flags = ${flags.join(" | ")}`] : []),
    `.prototype_base = BINDGEN_BASE_${prototypeBase}`,
    `.type = ${jsTypes[type.jsType]}`,
    ...(type.internalFields.length > 0
      ? [
          `.fields_offset = ${offsetOfInternalField(type, 0)}`,
          `.field_count = ${type.internalFields.length}`,
          `.field_names = ${tableName("field_names")}`,
        ]
      : []),
    `.payload_offset = ${offsetOfPayload(type)}`,
    `.cell_size = ${type.addsFieldsOnly ? offsetOfInternalField(type, type.internalFields.length) : offsetAfterStruct(type)}`,
    ...(hasStructSize ? [`.struct_size = &${structSize}`] : []),
    ...(type.hasOwnStruct
      ? [
          `.finalize = ${removalOfClass ? staticName(type.origin!, `${name}_finalize`) : classSymbolName(type, "finalize")}`,
        ]
      : []),
    ...(type.memoryCost ? [`.memory_cost = ${symbolName(type, "memoryCost")}`] : []),
    ...(type.estimatedSize ? [`.estimated_size = ${symbolName(type, "estimatedSize")}`] : []),
    ...(type.construct
      ? [`.construct = ${staticName(type.origin!, `construct${name}`)}`, `.construct_length = ${type.construct.length}`]
      : []),
    ...(type.callInstance ? [`.call_instance = ${methodName(type, type.callInstance)}`] : []),
    ...properties("prototype", "prototype", prototypeRows),
    ...properties("constructor", "constructor", constructorRows),
    ...properties("own", "own", ownRows),
    `.error_code_if_called = ${errorCodeIfCalled}`,
  ];
  const isRead = type.sharedThis || type.internalFields.length > 0 || type.calledFromRust.length > 0;
  return `
${hasStructSize ? `extern const size_t ${structSize};\n` : ""}${type.hasOwnStruct ? `void ${classSymbolName(type, "finalize")}(void *);\n` : ""}${sizes
    .map(key => `size_t ${symbolName(type, key)}(const void *);\n`)
    .join("")}${removalOfClass ? guardedFinalizeSource(type, removalOfClass) : ""}${type.nativeFunctions
    .map(fn => methodSource(type, fn, elements, ofModule))
    .join("")}${constructorSource(type, elements, ofModule)}${[...type.getters, ...type.staticGetters]
    .map(getter => getterSource(type, getter, elements, ofModule))
    .join(
      "",
    )}${type.internalFieldAccessors.map(accessor => internalFieldAccessorSource(type, accessor)).join("")}${ownClocksSource(type)}
${
  type.internalFields.length > 0
    ? `static const char *const ${tableName("field_names")}[] = { ${type.internalFields.map(cString).join(", ")} };\n`
    : ""
}${table(tableName("prototype"), prototypeRows)}${table(tableName("constructor"), constructorRows)}${table(tableName("own"), ownRows)}const BindgenClass ${self} = {
${fields.map(field => `    ${field},`).join("\n")}
};
${type.methods
  .filter(method => method.calledFromCpp && method.isProperty)
  .map(method => calledFromCSource(type, method, elements, ofModule))
  .join("")}${
    type.refCounted
      ? `
LkValue ${symbolName(type, "create")}(JSContext *ctx, void *wrapped)
{
    return bindgen_create(ctx, &${self}, LK_EMPTY, wrapped);
}
${
  type.passStructure
    ? `
LkValue ${symbolName(type, "createWithStructure")}(JSContext *ctx, LkValue prototype, void *wrapped)
{
    return bindgen_create(ctx, &${self}, prototype, wrapped);
}
`
    : ""
}`
      : `
LkValue ${symbolName(type, "create")}(JSContext *ctx, LkValue prototype)
{
    return bindgen_create(ctx, &${self}, prototype, NULL);
}
`
  }${
    type.structureOnDemand
      ? `
LkValue ${symbolName(type, "structureForNewTarget")}(JSContext *ctx, LkCallFrame *frame)
{
    return bindgen_prototype_for_new_target(ctx, frame, &${self});
}
`
      : ""
  }${
    isRead
      ? `
void *${symbolName(type, "fromJS")}(LkValue value)
{
    return bindgen_payload(value, &${self});
}
`
      : ""
  }${
    type.sharedThis
      ? `
void *${symbolName(type, "fromJSDirect")}(LkValue value)
{
    return bindgen_direct_payload(value, &${self});
}
`
      : ""
  }${
    classesNamedByResults.has(type)
      ? `
bool ${symbolName(type, "isInstance")}(LkValue value)
{
    return bindgen_is_instance(value, &${self});
}
`
      : ""
  }${
    type.originalIterator
      ? `
bool ${symbolName(type, "hasOriginalIterator")}(LkValue object)
{
    return bindgen_is_iterated_by(object, ${methodName(type, type.originalIterator)});
}
`
      : ""
  }${
    type.construct
      ? `
LkValue ${constructorGetterName(type)}(JSContext *ctx)
{
    return bindgen_constructor(ctx, &${self});
}

BINDGEN_HOST_CALL LkValue ${jsToNativeSymbol(type.origin!.stem, name)}(JSContext *ctx)
{
    return bindgen_constructor(ctx, &${self});
}
`
      : ""
  }`;
}

function namespaceSource(namespace: NamespaceDefinition): string {
  const rows = namespace.functions.map((fn): Row => ({
    name: fn.name,
    kind: "FUNCTION",
    writable: !namespace.readOnly,
    enumerable: true,
    configurable: !namespace.readOnly,
    length: fn.length,
    function: hostFunctionSymbol(fn),
  }));
  const { stem } = namespace.functions[0].origin!;
  const functions = staticName(namespace.functions[0].origin!, `${namespace.name}_functions`);
  const call = namespace.call ? `&${functions}[${namespace.functions.indexOf(namespace.call)}]` : "NULL";
  const creator = namespaceCreator(namespace);
  return `
${table(functions, rows)}LkValue ${creator}(JSContext *ctx)
{
    return bindgen_create_namespace(ctx, ${functions}, ${rows.length}, ${cString(namespace.name)}, ${call});
}

BINDGEN_HOST_CALL LkValue ${jsToNativeSymbol(stem, namespace.name)}(JSContext *ctx)
{
    return ${creator}(ctx);
}
`;
}

const memberFunctionType = (type: Type) => (type instanceof UnitType ? "void" : convertedType(type));

/** The functions of a class that Rust defines for C, and those that C defines for Rust. */
function memberFunctionPrototypes(type: ClassType): string {
  const fromC = type.methods
    .filter(method => method.calledFromCpp)
    .map(method => {
      if (method.isProperty) return `${calledFromCPrototype(type, method)};\n`;
      const returns =
        method.returns instanceof PrimitiveType || method.returns instanceof ByteSpanType
          ? memberFunctionType(method.returns)
          : "LkValue";
      return externDeclaration(
        memberFunctionSymbolName(type, method.name),
        method,
        method.receiver === "static" ? [] : ["LkValue"],
        returns,
      );
    });
  const toC = type.calledFromRust.map((member: CalledFromRustFunction) => {
    const returns = member.returnsValue ? "LkValue" : member.throws ? "bool" : "void";
    const parameters = [
      ...(member.takesGlobalObject ? ["JSContext *ctx"] : []),
      "LkValue self",
      ...member.args.map(({ name, type }) => declare(convertedType(type), name)),
    ];
    return `${returns} ${memberFunctionSymbolName(type, member.name)}(${parameters.join(", ")});\n`;
  });
  return [...fromC, ...toC].join("");
}

const nativeTypes = {
  unit: ["void"],
  any: ["LkValue"],
  global: ["JSContext *"],
  string: ["const BunString *"],
  task: ["void *"],
  bytes: ["const uint8_t *", "size_t"],
  self: ["const void *"],
  selfOrNull: ["const void *"],
} as const;

/** The functions of a `b.native`: how its references are counted, what Rust defines for C and what C defines for Rust. */
function nativePrototypes(type: NativeClassDefinition): string {
  const typesOf = (of: Type): readonly string[] => {
    const kind = nativeKindOf(of)!;
    return kind === "primitive" ? [convertedType(of)] : nativeTypes[kind];
  };
  const prototype = (fn: NativeFunction, receiver: readonly string[]) =>
    `${declare(typesOf(fn.returns)[0], nativeSymbolName(type, fn.name))}(${
      [
        ...(fn.capability === "none" ? [] : ["JSContext *"]),
        ...receiver,
        ...fn.args.flatMap(arg => typesOf(arg.type)),
      ].join(", ") || "void"
    });\n`;
  return [
    "\n",
    ...nativeCounting(type).map(
      it => `${it.isTest ? "bool" : "void"} ${nativeSymbolName(type, it.name)}(const void *);\n`,
    ),
    ...type.calledFromCpp.map(fn => prototype(fn, fn.isStatic ? [] : ["const void *"])),
    ...type.calledFromRust.map(fn => prototype(fn, [])),
  ].join("");
}

const guardOf = (file: SchemaFile) => `LOKMA_GENERATED_${file.origin.stem.toUpperCase().replace(/\W/g, "_")}_H`;

/** The files that declare a type which `types` name, but for `file` itself. */
function headersFor(file: SchemaFile, types: Iterable<Type>): string {
  const headers = new Set<string>();
  const seen = new Set<Type>();
  const visit = (type: Type) => {
    if (seen.has(type)) return;
    seen.add(type);
    const named = type instanceof InstanceType ? type.class : type;
    if ("origin" in named && named.origin) headers.add((named as NamedType).origin!.namespace);
    if (type instanceof RefType && type.adopt !== "adopt") headers.add("Blob");
    if (type instanceof UnionType)
      for (const kind of type.alternativesByKind.keys()) if (kind instanceof ClassType) visit(kind);
    for (const dependency of type.dependencies) visit(dependency);
  };
  for (const type of types) visit(type);
  headers.delete(file.origin.namespace);
  return [...headers].map(namespace => `#include "Generated${namespace}.h"\n`).join("");
}

const isClass = (type: NamedType): type is ClassType => type instanceof ClassType;

export function cHeader(file: SchemaFile): string {
  const classes = file.types.filter(isClass);
  const converted = file.types.filter(isAccepted);
  const enumerations = file.types.filter(type => type instanceof EnumerationType && type.accepted);
  const functions = file.functions.filter(fn => !fn.isValue);
  const named = [
    ...converted.flatMap(type => type.dependencies),
    ...classes.flatMap(type => (type.base ? [type.base] : [])),
  ].filter(type => !(type instanceof InstanceType || type instanceof ClassType) || type.dependencies.length > 0);
  return `${banner(file.origin)}#ifndef ${guardOf(file)}
#define ${guardOf(file)}

${includes}${headersFor(file, named)}
${classes.map(type => `extern const BindgenClass ${classVariable(type)};\n`).join("")}${enumerations
    .map(type => `extern const BindgenEnumeration ${enumerationVariable(type as EnumerationType)};\n`)
    .join("")}${converted.map(declarationsOfConverted).join("")}${functions
    .map(fn => `${hostFunctionPrototype(hostFunctionSymbol(fn))};\n`)
    .join(
      "",
    )}${file.namespaces.map(namespace => `LkValue ${namespaceCreator(namespace)}(JSContext *ctx);\n`).join("")}${classes
    .filter(type => type.construct)
    .map(type => `LkValue ${constructorGetterName(type)}(JSContext *ctx);\n`)
    .join("")}${classes.map(memberFunctionPrototypes).join("")}${file.natives.map(nativePrototypes).join("")}
#endif
`;
}

export function cSource(file: SchemaFile): string {
  const elements = new ElementFunctions(file.origin);
  const ofModule = file.moduleDefinition?.removable;
  const classes = file.types.filter(isClass);
  const used = [
    ...file.types,
    ...file.types.flatMap(type => type.dependencies),
    ...file.functions.flatMap(fn => fn.signatures.flatMap(signature => signature.args.map(arg => arg.type))),
    ...classes.flatMap(type => type.signatureTypes),
  ];
  const imported = classes.flatMap(type =>
    type.importedFunctions.map(({ definition }) => definition.origin!.namespace),
  );
  const headers = new Set(
    [
      ...headersFor(file, used).split("\n").filter(Boolean),
      ...imported.map(name => `#include "Generated${name}.h"`),
    ].filter(header => header !== `#include "Generated${file.origin.namespace}.h"`),
  );
  const parts = [
    ...file.types.map(type => {
      if (type instanceof EnumerationType) return sourceForEnumeration(type);
      if (type instanceof ClassType) return "";
      if (!isAccepted(type)) return "";
      return type instanceof UnionType ? sourceForUnion(type, elements) : sourceForDictionary(type, elements);
    }),
    ...classes.map(type => classSource(type, elements, ofModule)),
    ...file.functions.map(fn => sourceForFunction(fn, elements, ofModule)),
    ...file.namespaces.map(namespaceSource),
  ].join("");
  const usesPrivateNames = /\bLK_PRIVATE_/.test(parts);
  return `${banner(file.origin)}#include "Generated${file.origin.namespace}.h"
${usesPrivateNames ? `#include "builtins.h"\n` : ""}${[...headers].map(header => `${header}\n`).join("")}${elements.text}${parts}`;
}

export function cTables(tables: Tables): string {
  const names = tables.classes.map(constructorGetterName);
  assert(new Set(names).size === names.length, "two classes have one name, which their constructor getter in C has");
  const array = (type: string, name: string, items: readonly string[]) =>
    `${type} ${name}[] = {\n${(items.length > 0 ? items : ["0"]).map(item => `    ${item},\n`).join("")}};\n`;
  return `${banner(null)}${includes}
${array("const char *const", "Bun__Bindgen__memberNames", tables.memberNames.map(cString))}
${array("const char *const", "Bun__Bindgen__enumerationValues", tables.enumerationValues.map(cString))}
${tables.classes.map(type => `extern const BindgenClass ${classVariable(type)};\n`).join("")}
static ${array(
    "const BindgenClass *const",
    "bindgen_generated_classes",
    tables.classes.map(type => `&${classVariable(type)}`),
  )}
const BindgenTables bindgen_tables = {
    .classes = bindgen_generated_classes,
    .class_count = ${tables.classes.length},
    .member_name_count = ${tables.memberNames.length},
    .invalid_arg_type = ${errorCode("ERR_INVALID_ARG_TYPE")},
    .out_of_range = ${errorCode("ERR_OUT_OF_RANGE")},
    .missing_args = ${errorCode("ERR_MISSING_ARGS")},
    .invalid_this = ${errorCode("ERR_INVALID_THIS")},
    .illegal_constructor = ${errorCode("ERR_ILLEGAL_CONSTRUCTOR")},
    .construct_call_invalid = ${errorCode("ERR_CONSTRUCT_CALL_INVALID")},
};
`;
}
