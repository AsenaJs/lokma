/**
 * Turns what the bundler makes of src/js into JavaScript that any engine reads. JavaScriptCore has a private syntax for
 * these files (`@name`), quickjs-ng has none:
 *
 * | src/js                                    | here                                                           |
 * | ----------------------------------------- | -------------------------------------------------------------- |
 * | `object.$name`                            | `object[$$name]`, a private symbol                             |
 * | `fn.$call(self, a)`                       | `$call(fn, self, a)`                                           |
 * | `$isCallable(x)`, `$undefined`            | an expression: `typeof x=="function"`, `void 0`                |
 * | `$isPromise(x)`, `$Array`                 | a function or a value of src/quickjs/glue/builtins.c           |
 * | `$makeErrorWithCode(1, x)`                | a function of another unit in src/quickjs/glue                 |
 * | `$Buffer`, `$requireMap`                  | `$natives.Buffer`, which native code makes at the first read   |
 * | `$createFIFO`                             | `$builtin(3)`, a function of src/js/builtins                   |
 * | `require("node:path")`                    | `$require(180)`                                                |
 * | `f.prototype = value`                     | `$assignPrototype(f, value)`, for the same reason as the next  |
 * | `Object.defineProperty(f, "prototype", d)` | `$definePrototype(f, d)`: functions of src/js have none before |
 *
 * Whatever still begins with `$` is a parameter of the function around the text. src/quickjs/builtins.h lists what such
 * a parameter can be.
 *
 * A text that names `process` gets it from the global object when it is evaluated: a script that declares
 * `let process` hides the global property from every later lookup of the bare name.
 */
import { readFileSync } from "node:fs";
import { join } from "node:path";
import ts from "typescript";
import { globalsToPrefix } from "./replacements.ts";

const prefix = "__intrinsic__";
const headerFile = join(import.meta.dirname, "../quickjs/builtins.h");

function namesInMacro(header: string, macro: string): string[] {
  const start = header.indexOf(`#define ${macro}(X)`);
  if (start < 0) throw new Error(`${headerFile} has no ${macro}`);
  const lines = header.slice(start).split("\n");
  const names: string[] = [];
  for (const line of lines.slice(1)) {
    const name = /^\s*X\((\w+)/.exec(line)?.[1];
    if (name === undefined) break;
    names.push(name);
    if (!line.endsWith("\\")) break;
  }
  return names;
}

const header = readFileSync(headerFile, "utf8");
const privateNames = new Set(namesInMacro(header, "LK_PRIVATE_NAMES"));
const bindings = new Set([...namesInMacro(header, "LK_ENGINE_BINDINGS"), ...namesInMacro(header, "LK_HOST_BINDINGS")]);

/** Values that native code makes when a text reads them for the first time. */
const nativeValues = new Set([
  ...globalsToPrefix.filter(name => !bindings.has(name)),
  "processBindingConstants",
  "requireMap",
]);

const constants: Record<string, string> = {
  undefined: "void 0",
  Infinity: "(1/0)",
  proxyFieldTarget: "0",
  proxyFieldHandler: "1",
};

const errors: Record<string, string> = { throwTypeError: "TypeError", throwRangeError: "RangeError" };

export interface PlainText {
  /** A function expression. */
  text: string;
  /** What its parameters are, as C writes it: `LK_BINDING_isArray`. */
  uses: string[];
}

export interface FunctionShape {
  /** What `fn.name` is. */
  name: string;
  /** Whether `new` can be applied to it. */
  isConstructor: boolean;
}

function intrinsicName(node: ts.Node | undefined): string | undefined {
  return node && ts.isIdentifier(node) && node.text.startsWith(prefix) ? node.text.slice(prefix.length) : undefined;
}

/** Whether an operator can follow the text of `node`. */
function isOperand(node: ts.Expression): boolean {
  return (
    ts.isIdentifier(node) ||
    ts.isPropertyAccessExpression(node) ||
    ts.isElementAccessExpression(node) ||
    ts.isCallExpression(node) ||
    ts.isParenthesizedExpression(node) ||
    node.kind === ts.SyntaxKind.ThisKeyword
  );
}

function isMemberName(node: ts.Identifier): boolean {
  const { parent } = node;
  if (ts.isBindingElement(parent)) return parent.propertyName === node;
  return (
    (ts.isPropertyAssignment(parent) ||
      ts.isPropertyDeclaration(parent) ||
      ts.isMethodDeclaration(parent) ||
      ts.isGetAccessor(parent) ||
      ts.isSetAccessor(parent)) &&
    parent.name === node
  );
}

class Rewriter {
  readonly #file: ts.SourceFile;
  readonly #functionIds: ReadonlyMap<string, number>;
  readonly #parameters = new Map<string, string>();
  readonly #ownNames = new Set<string>();
  /** Private names that the text declares as variables: `const { $data } = object`. */
  readonly #variables = new Set<string>();
  #readsProcess = false;

  constructor(name: string, text: string, functionIds: ReadonlyMap<string, number>) {
    this.#file = ts.createSourceFile(name, text, ts.ScriptTarget.ESNext, true, ts.ScriptKind.JS);
    this.#functionIds = functionIds;
    const { parseDiagnostics } = this.#file as unknown as { parseDiagnostics: ts.DiagnosticWithLocation[] };
    const [first] = parseDiagnostics;
    if (first) this.#fail(first.start, ts.flattenDiagnosticMessageText(first.messageText, "\n"));
    this.#findVariables(this.#file);
  }

  #findVariables(node: ts.Node): void {
    if (ts.isVariableDeclaration(node) || ts.isBindingElement(node) || ts.isParameter(node)) {
      const name = intrinsicName(node.name);
      if (name !== undefined) this.#variables.add(name);
    }
    ts.forEachChild(node, child => this.#findVariables(child));
  }

  get statements(): readonly ts.Statement[] {
    return this.#file.statements;
  }

  /** Around `body`, which was made by this rewriter. */
  wrap(body: string): PlainText {
    for (const parameter of this.#parameters.keys()) {
      if (this.#ownNames.has(parameter)) this.#fail(0, `${parameter} is a name of the bundler and of the text itself`);
    }
    const process = this.#readsProcess && !this.#declaresAtTop("process") ? "var process=this.process;" : "";
    return {
      text: `(function(${[...this.#parameters.keys()].join(",")}){"use strict";${process}${body}})`,
      uses: [...this.#parameters.values()],
    };
  }

  #declaresAtTop(name: string): boolean {
    return this.statements.some(statement =>
      ts.isVariableStatement(statement)
        ? statement.declarationList.declarations.some(
            declaration => ts.isIdentifier(declaration.name) && declaration.name.text === name,
          )
        : ts.isFunctionDeclaration(statement) && statement.name?.text === name,
    );
  }

  textOf = (node: ts.Node): string => this.#rewritten(node) ?? this.#withChildrenRewritten(node);

  #fail(position: number, message: string): never {
    const { line, character } = this.#file.getLineAndCharacterOfPosition(position);
    const around = this.#file.text.slice(Math.max(0, position - 60), position + 60);
    throw new Error(`${message} (${line + 1}:${character + 1} of the bundled text)\n${around}`);
  }

  #withChildrenRewritten(node: ts.Node): string {
    const { text } = this.#file;
    let result = "";
    let at = node.getStart(this.#file);
    ts.forEachChild(node, child => {
      const start = child.getStart(this.#file);
      const before = text.slice(at, start);
      const replacement = this.textOf(child);
      result += before;
      if (/[\w$]$/.test(result) && /^[\w$]/.test(replacement)) result += " ";
      result += replacement;
      at = child.end;
    });
    return result + text.slice(at, node.end);
  }

  #binding(name: string): string {
    this.#parameters.set(`$${name}`, `LK_BINDING_${name}`);
    return `$${name}`;
  }

  #privateSymbol(name: string, node: ts.Node): string {
    if (!privateNames.has(name)) {
      this.#fail(node.getStart(this.#file), `$${name} is not in LK_PRIVATE_NAMES of src/quickjs/builtins.h`);
    }
    this.#parameters.set(`$$${name}`, `LK_USES_PRIVATE_NAME | LK_PRIVATE_${name}`);
    return `$$${name}`;
  }

  #global(name: string, node: ts.Node): string {
    if (this.#variables.has(name)) {
      this.#ownNames.add(`$${name}`);
      return `$${name}`;
    }
    if (Object.hasOwn(constants, name)) return constants[name]!;
    const id = this.#functionIds.get(name);
    if (id !== undefined) {
      const call = `${this.#binding("builtin")}(${id})`;
      return ts.isNewExpression(node.parent) ? `(${call})` : call;
    }
    if (nativeValues.has(name)) return `${this.#binding("natives")}.${name}`;
    if (!bindings.has(name)) {
      this.#fail(
        node.getStart(this.#file),
        `$${name} is neither in LK_ENGINE_BINDINGS nor in LK_HOST_BINDINGS of src/quickjs/builtins.h`,
      );
    }
    return this.#binding(name);
  }

  #operand(node: ts.Expression): string {
    return isOperand(node) ? this.textOf(node) : `(${this.textOf(node)})`;
  }

  #arguments(node: ts.CallExpression): string {
    return node.arguments.map(this.textOf).join(",");
  }

  #argumentsWithPrivateName(node: ts.CallExpression): string {
    const [object, name, ...rest] = node.arguments;
    if (!object || !name || !ts.isStringLiteral(name)) {
      this.#fail(node.getStart(this.#file), "the second argument has to be the private name in quotes");
    }
    return [this.textOf(object), this.#privateSymbol(name.text, name), ...rest.map(this.textOf)].join(",");
  }

  #moduleId(node: ts.Node): string | undefined {
    if (!ts.isCallExpression(node)) return undefined;
    const callee = intrinsicName(node.expression);
    if (callee === "createInternalModuleById") return node.arguments[0]!.getText(this.#file);
    if (callee !== "getInternalField") return undefined;
    const [registry, id] = node.arguments;
    return intrinsicName(registry) === "internalModuleRegistry" ? id!.getText(this.#file) : undefined;
  }

  #newError(call: ts.CallExpression, type: string): string {
    return `new ${this.#binding(type)}(${this.#arguments(call)})`;
  }

  #thrown(node: ts.Expression | undefined): string | undefined {
    if (!node || !ts.isCallExpression(node)) return undefined;
    const name = intrinsicName(node.expression);
    if (name === undefined || !Object.hasOwn(errors, name)) return undefined;
    return `throw ${this.#newError(node, errors[name]!)};`;
  }

  /** `Object.defineProperty(fn, "prototype", descriptor)`, or with the function in a variable `defineProperty`. */
  #definesPrototype(node: ts.CallExpression): boolean {
    const { expression: callee, arguments: list } = node;
    const name = ts.isPropertyAccessExpression(callee) ? callee.name : callee;
    return (
      ts.isIdentifier(name) &&
      /defineProperty$/i.test(name.text) &&
      list.length === 3 &&
      ts.isStringLiteral(list[1]!) &&
      list[1].text === "prototype"
    );
  }

  /** `fn?.$call(self, value)`. The helper gets the arguments in any case, so reading them must do nothing. */
  #optionalCall(node: ts.CallExpression, callee: ts.PropertyAccessExpression, name: string): string {
    const isSimple = node.arguments.every(
      argument =>
        ts.isIdentifier(argument) || ts.isLiteralExpression(argument) || argument.kind === ts.SyntaxKind.ThisKeyword,
    );
    const { parent } = node;
    const goesOn =
      (ts.isPropertyAccessExpression(parent) || ts.isElementAccessExpression(parent) || ts.isCallExpression(parent)) &&
      parent.expression === node;
    if (name !== "call" || !callee.questionDotToken || !isSimple || goesOn) {
      this.#fail(node.getStart(this.#file), "of the optional calls only fn?.$call(self, value) has a form for quickjs");
    }
    return `${this.#binding("callIfPresent")}(${[callee.expression, ...node.arguments].map(this.textOf).join(",")})`;
  }

  #call(node: ts.CallExpression): string | undefined {
    const { expression: callee } = node;
    if (this.#definesPrototype(node)) {
      const [target, , descriptor] = node.arguments.map(this.textOf);
      return `${this.#binding("definePrototype")}(${target},${descriptor})`;
    }
    if (ts.isPropertyAccessExpression(callee)) {
      const name = intrinsicName(callee.name);
      if (name !== "call" && name !== "apply") return undefined;
      if (node.flags & ts.NodeFlags.OptionalChain) return this.#optionalCall(node, callee, name);
      return `${this.#binding(name)}(${[callee.expression, ...node.arguments].map(this.textOf).join(",")})`;
    }
    const name = intrinsicName(callee);
    if (name === undefined) return undefined;
    const moduleId = this.#moduleId(node);
    if (moduleId !== undefined) return `${this.#binding("require")}(${moduleId})`;
    const [first] = node.arguments;
    switch (name) {
      case "bundleError":
        return this.#fail(node.getStart(this.#file), this.#arguments(node));
      case "isCallable":
        return `(typeof ${this.#operand(first!)}=="function")`;
      case "isUndefinedOrNull":
        return `(${this.#operand(first!)}==null)`;
      case "isObject": {
        if (!ts.isIdentifier(first!) || intrinsicName(first) !== undefined) return undefined;
        const value = first.text;
        this.#ownNames.add(value);
        return `(typeof ${value}=="object"?${value}!==null:typeof ${value}=="function")`;
      }
      case "makeTypeError":
        return this.#newError(node, "TypeError");
      case "newArrayWithSize":
        return `new ${this.#binding("Array")}(${this.#arguments(node)})`;
      case "argument":
        if (!ts.isNumericLiteral(first!)) this.#fail(node.getStart(this.#file), "$argument takes a number");
        return `(arguments.length>${first.text}?arguments[${first.text}]:void 0)`;
      case "argumentCount":
        return "arguments.length";
      case "getByIdDirectPrivate":
        return `${this.#binding("getByIdDirect")}(${this.#argumentsWithPrivateName(node)})`;
      case "putByIdDirectPrivate":
        return `${this.#binding("putByValDirect")}(${this.#argumentsWithPrivateName(node)})`;
    }
    return undefined;
  }

  /** Nothing: the node stays, but for what is in it. */
  #rewritten(node: ts.Node): string | undefined {
    if (ts.isIdentifier(node)) {
      if (node.text.startsWith("__no_intrinsic__")) return node.text.slice("__no_intrinsic__".length);
      const name = intrinsicName(node);
      if (name === undefined) {
        this.#ownNames.add(node.text);
        const isPropertyName = ts.isPropertyAccessExpression(node.parent) && node.parent.name === node;
        if (node.text === "process" && !isPropertyName && !isMemberName(node)) this.#readsProcess = true;
        return undefined;
      }
      return isMemberName(node) ? `[${this.#privateSymbol(name, node)}]` : this.#global(name, node);
    }
    if (ts.isPropertyAccessExpression(node)) {
      const name = intrinsicName(node.name);
      if (name === undefined) return undefined;
      return `${this.textOf(node.expression)}${node.questionDotToken ? "?." : ""}[${this.#privateSymbol(name, node.name)}]`;
    }
    if (ts.isBindingElement(node) && !node.propertyName && !node.dotDotDotToken) {
      const name = intrinsicName(node.name);
      if (name === undefined || !ts.isObjectBindingPattern(node.parent)) return undefined;
      const initializer = node.initializer ? `=${this.textOf(node.initializer)}` : "";
      return `[${this.#privateSymbol(name, node)}]:${this.#global(name, node)}${initializer}`;
    }
    if (ts.isShorthandPropertyAssignment(node)) {
      const name = intrinsicName(node.name);
      return name === undefined ? undefined : `[${this.#privateSymbol(name, node)}]:${this.#global(name, node)}`;
    }
    if (ts.isCallExpression(node)) return this.#call(node);
    if (ts.isBinaryExpression(node) && node.operatorToken.kind === ts.SyntaxKind.BarBarToken) {
      const id = this.#moduleId(node.left);
      return id !== undefined && id === this.#moduleId(node.right) ? `${this.#binding("require")}(${id})` : undefined;
    }
    if (
      ts.isBinaryExpression(node) &&
      node.operatorToken.kind === ts.SyntaxKind.EqualsToken &&
      ts.isPropertyAccessExpression(node.left) &&
      node.left.name.text === "prototype"
    ) {
      return `${this.#binding("assignPrototype")}(${this.textOf(node.left.expression)},${this.textOf(node.right)})`;
    }
    if (ts.isExpressionStatement(node)) {
      return this.#exported(node.expression) ?? this.#thrown(node.expression);
    }
    if (ts.isReturnStatement(node)) return this.#thrown(node.expression);
    return undefined;
  }

  /**
   * bundle-modules.ts writes `$$EXPORT$$(value).$$EXPORT_END$$;` where the module ends. If the module has named exports,
   * the bundler puts one `export { … }` behind it, and they are the value.
   */
  #exported(node: ts.Expression): string | undefined {
    if (!ts.isPropertyAccessExpression(node) || node.name.text !== "$$EXPORT_END$$") return undefined;
    const named = this.statements.filter(ts.isExportDeclaration).flatMap(({ exportClause }) => {
      if (!exportClause || !ts.isNamedExports(exportClause)) return [];
      return exportClause.elements.map(({ name, propertyName }) =>
        propertyName ? `${name.text}:${propertyName.text}` : name.text,
      );
    });
    if (named.length > 0) return `return{${named.join(",")}};`;
    const call = node.expression as ts.CallExpression;
    return `return ${call.arguments.map(this.textOf).join(",")};`;
  }
}

function checked(text: PlainText): PlainText {
  const at = text.text.indexOf(prefix);
  if (at >= 0) throw new Error(`a private name is left in the text: ${text.text.slice(at - 60, at + 60)}`);
  return text;
}

/** `bundled` is what the bundler made of the module, `prelude` the debugging helpers of a debug build. */
export function plainModule(
  name: string,
  bundled: string,
  prelude: string,
  functionIds: ReadonlyMap<string, number>,
): PlainText {
  const rewriter = new Rewriter(name, bundled, functionIds);
  const body = rewriter.statements
    .filter(statement => !ts.isExportDeclaration(statement))
    .map(rewriter.textOf)
    .join("\n");
  return checked(rewriter.wrap(prelude + body));
}

/** `bundled` is what the bundler made of `$$capture_start$$(function () {}).$$capture_end$$`. */
export function plainFunction(
  name: string,
  bundled: string,
  prelude: string,
  functionIds: ReadonlyMap<string, number>,
  shape: FunctionShape,
): PlainText {
  const rewriter = new Rewriter(name, bundled, functionIds);
  let captured: ts.FunctionExpression | undefined;
  const find = (node: ts.Node): void => {
    if (ts.isCallExpression(node) && ts.isIdentifier(node.expression) && node.expression.text === "$$capture_start$$") {
      const [argument] = node.arguments;
      if (argument && ts.isFunctionExpression(argument)) captured = argument;
      return;
    }
    ts.forEachChild(node, find);
  };
  rewriter.statements.forEach(find);
  if (!captured) throw new Error(`the bundler left no function of ${name}`);
  const parameters = captured.parameters.map(rewriter.textOf).join(",");
  const body = rewriter.textOf(captured.body);
  const rest = `(${parameters}){${prelude}${body.slice(1)}`;
  if (shape.isConstructor) return checked(rewriter.wrap(`return function ${shape.name}${rest}`));
  const isIdentifier = /^[A-Za-z_]\w*$/.test(shape.name);
  const key = isIdentifier ? shape.name : JSON.stringify(shape.name);
  const isAsync = captured.modifiers?.some(modifier => modifier.kind === ts.SyntaxKind.AsyncKeyword);
  const read = isIdentifier ? `.${shape.name}` : `[${key}]`;
  return checked(rewriter.wrap(`return{${isAsync ? "async " : ""}${key}${rest}}${read}`));
}
