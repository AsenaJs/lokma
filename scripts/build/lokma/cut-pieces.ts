/**
 * Splits the built-in modules into pieces that can stay or go alone: functions, methods, variables, and the statements
 * that only prepare one of them. `src/lokma/cut` puts the text of a module together again from the pieces that a program
 * reaches, and the engine compiles it.
 *
 * It reads the table of texts that `src/codegen/bundle-modules.ts` writes. A module whose shape is not known, and every
 * built-in function, is one piece. A statement whose effect is not known always stays.
 */
import { readFileSync } from "node:fs";
import ts from "typescript";
import { BuildError } from "../error.ts";

/** A number that the text of a built-in module has in place of a name: `$require(12)`, `$lazy(3)`, `$builtin(7)`. */
export interface NumberedUse {
  of: "require" | "lazy" | "builtin";
  id: number;
}

/** What a stretch of text can lead to. */
export interface Uses {
  /** Everything in the text that looks like an identifier. */
  words: string[];
  /** The names among them that a piece of the same module declares. */
  own: string[];
  numbered: NumberedUse[];
}

export interface Member extends Uses {
  text: string;
  /** The name under which the module exports it. A member of a class has none. */
  exported?: string;
  name: string;
}

export interface Piece extends Uses {
  /** The text, or with `members` what stands before them. */
  text: string;
  declares: string[];
  /** It stays because running it can do something that no name leads to. */
  always: boolean;
  /** It stays when a piece stays that declares one of these. */
  prepares: string[];
  /** Variables of the module that a static block or a static field of the class gives a value. */
  sets?: string[];
  members?: Member[];
  /** What stands between two members, and behind the last one. */
  separator?: string;
  end?: string;
  /** The names in a call of `hideFromStack`, which takes those that are left. */
  hides?: string[];
}

export interface Builtin {
  kind: "module" | "function";
  id: number;
  name: string;
  text: string;
  open: string;
  close: string;
  pieces: Piece[];
}

const identifiers = /[A-Za-z_$][A-Za-z0-9_$]*/g;
const pureCalls =
  /^(\$require|\$lazy|\$builtin|\$?Symbol(\.for|For)?|SymbolFor|\$?(Safe)?(Weak)?(Map|Set|Ref)|\$?RegExp|\$?Object\.(freeze|create|keys)|Object(Freeze|Create|Keys)|\$?Array|\$?Array\.from|\$toClass|uncurryThis|hideFromStack|\$natives[\w.]*|\$?BigInt|\$?Error|\$?Uint8Array|Buffer\.(alloc|from)|\$?FinalizationRegistry|\$call|\$apply|\$getByIdDirect|\$?Promise|makeSafe)$/;
const preparingCalls =
  /^(ObjectDefineProperty|ObjectDefineProperties|ObjectSetPrototypeOf|\$?Object\.(defineProperty|defineProperties|setPrototypeOf|assign)|\$assignPrototype|\$toClass|inherits|\$inherits)$/;
/** What can be written once for each name that is taken from it. A native binding makes new objects each time it is asked. */
const isSameEachTime = /^(\$require\(\d+\)|[A-Za-z_$][\w$]*)(\.[A-Za-z_$][\w$]*)*$/;
/** The engine and `await` ask for them without a name in any text. */
const membersThatStay = new Set(["constructor", "then"]);

const wordsOf = (text: string) => [...new Set(text.match(identifiers) ?? [])];

function numberedUsesOf(text: string): NumberedUse[] {
  return [...text.matchAll(/\$(require|lazy|builtin)\((\d+)\)/g)].map(match => ({
    of: match[1] as NumberedUse["of"],
    id: Number(match[2]),
  }));
}

const isNamed = (
  property: ts.ObjectLiteralElementLike,
): property is ts.ObjectLiteralElementLike & { name: ts.Identifier | ts.StringLiteral } =>
  property.name !== undefined && (ts.isIdentifier(property.name) || ts.isStringLiteral(property.name));

const isListOfNames = (node: ts.Expression | undefined): node is ts.ObjectLiteralExpression =>
  node !== undefined && ts.isObjectLiteralExpression(node) && node.properties.every(isNamed);

function namesIn(name: ts.BindingName): string[] {
  if (ts.isIdentifier(name)) return [name.text];
  return name.elements.flatMap(element => (ts.isOmittedExpression(element) ? [] : namesIn(element.name)));
}

const isStatic = (member: ts.PropertyDeclaration) =>
  member.modifiers?.some(modifier => modifier.kind === ts.SyntaxKind.StaticKeyword) === true;

/** Whether making the class does nothing but make values: what it extends, its computed names and its static parts. */
function isPureClass(node: ts.ClassExpression, file: ts.SourceFile): boolean {
  const extendsPure = (node.heritageClauses ?? []).every(clause =>
    clause.types.every(type => isPure(type.expression, file)),
  );
  return (
    extendsPure &&
    node.members.every(
      member =>
        !ts.isClassStaticBlockDeclaration(member) &&
        isPureName(member.name, file) &&
        (!ts.isPropertyDeclaration(member) || !isStatic(member) || isPure(member.initializer, file)),
    )
  );
}

function isPureName(name: ts.PropertyName | undefined, file: ts.SourceFile): boolean {
  return name === undefined || !ts.isComputedPropertyName(name) || isPure(name.expression, file);
}

/** The variables that something in the node gives a value: by an assignment, `++`, `--`, or as what a loop walks. */
function assignedIn(node: ts.Node): string[] {
  const names: string[] = [];
  const target = (to: ts.Node): void => {
    if (ts.isIdentifier(to)) names.push(to.text);
    else if (ts.isParenthesizedExpression(to) || ts.isSpreadElement(to) || ts.isSpreadAssignment(to))
      target(to.expression);
    else if (ts.isBinaryExpression(to)) target(to.left);
    else if (ts.isArrayLiteralExpression(to)) to.elements.forEach(target);
    else if (ts.isObjectLiteralExpression(to)) to.properties.forEach(target);
    else if (ts.isShorthandPropertyAssignment(to)) target(to.name);
    else if (ts.isPropertyAssignment(to)) target(to.initializer);
  };
  const visit = (inner: ts.Node): void => {
    if (ts.isBinaryExpression(inner)) {
      const { kind } = inner.operatorToken;
      if (kind >= ts.SyntaxKind.FirstAssignment && kind <= ts.SyntaxKind.LastAssignment) target(inner.left);
    } else if (ts.isPrefixUnaryExpression(inner) || ts.isPostfixUnaryExpression(inner)) {
      if (inner.operator === ts.SyntaxKind.PlusPlusToken || inner.operator === ts.SyntaxKind.MinusMinusToken)
        target(inner.operand);
    } else if (ts.isForOfStatement(inner) || ts.isForInStatement(inner)) {
      if (!ts.isVariableDeclarationList(inner.initializer)) target(inner.initializer);
    }
    ts.forEachChild(inner, visit);
  };
  visit(node);
  return names;
}

/** Whether evaluating the expression does nothing but make a value. */
function isPure(node: ts.Expression | undefined, file: ts.SourceFile): boolean {
  const pure = (inner: ts.Expression | undefined) => isPure(inner, file);
  if (node === undefined) return true;
  if (ts.isParenthesizedExpression(node) || ts.isTypeOfExpression(node) || ts.isVoidExpression(node))
    return pure(node.expression);
  if (
    ts.isFunctionExpression(node) ||
    ts.isArrowFunction(node) ||
    ts.isIdentifier(node) ||
    ts.isLiteralExpression(node) ||
    node.kind === ts.SyntaxKind.TrueKeyword ||
    node.kind === ts.SyntaxKind.FalseKeyword ||
    node.kind === ts.SyntaxKind.NullKeyword ||
    node.kind === ts.SyntaxKind.ThisKeyword
  )
    return true;
  if (ts.isClassExpression(node)) return isPureClass(node, file);
  if (ts.isPropertyAccessExpression(node)) return pure(node.expression);
  if (ts.isElementAccessExpression(node)) return pure(node.expression) && pure(node.argumentExpression);
  if (ts.isPrefixUnaryExpression(node))
    return (
      node.operator !== ts.SyntaxKind.PlusPlusToken &&
      node.operator !== ts.SyntaxKind.MinusMinusToken &&
      pure(node.operand)
    );
  if (ts.isBinaryExpression(node)) {
    const { kind } = node.operatorToken;
    const isAssignment = kind >= ts.SyntaxKind.FirstAssignment && kind <= ts.SyntaxKind.LastAssignment;
    return !isAssignment && pure(node.left) && pure(node.right);
  }
  if (ts.isConditionalExpression(node)) return pure(node.condition) && pure(node.whenTrue) && pure(node.whenFalse);
  if (ts.isArrayLiteralExpression(node)) return node.elements.every(pure);
  if (ts.isObjectLiteralExpression(node))
    return node.properties.every(
      property =>
        ts.isShorthandPropertyAssignment(property) ||
        (isPureName(property.name, file) &&
          (ts.isMethodDeclaration(property) ||
            ts.isAccessor(property) ||
            (ts.isPropertyAssignment(property) && pure(property.initializer)))),
    );
  if (ts.isTemplateExpression(node)) return node.templateSpans.every(span => pure(span.expression));
  if (ts.isCallExpression(node) || ts.isNewExpression(node))
    return pureCalls.test(node.expression.getText(file)) && (node.arguments ?? []).every(pure);
  return false;
}

/** `(function(...){ ...; return X})`, the shape that bundle-modules.ts gives a module. */
function bodyOf(file: ts.SourceFile): { statements: ts.NodeArray<ts.Statement>; last: ts.ReturnStatement } | undefined {
  const [statement] = file.statements;
  if (statement === undefined || !ts.isExpressionStatement(statement)) return undefined;
  if (!ts.isParenthesizedExpression(statement.expression)) return undefined;
  const wrapper = statement.expression.expression;
  if (!ts.isFunctionExpression(wrapper)) return undefined;
  const { statements } = wrapper.body;
  const last = statements.at(-1);
  return last !== undefined && ts.isReturnStatement(last) ? { statements, last } : undefined;
}

class Splitter {
  readonly #file: ts.SourceFile;
  readonly #own = new Set<string>();
  /** `const XPrototype = X.prototype`: what prepares the one prepares the other. */
  readonly #prototypeOf = new Map<string, string>();
  readonly pieces: Piece[] = [];

  constructor(file: ts.SourceFile, statements: ts.NodeArray<ts.Statement>) {
    this.#file = file;
    for (const statement of statements) {
      if ((ts.isFunctionDeclaration(statement) || ts.isClassDeclaration(statement)) && statement.name)
        this.#own.add(statement.name.text);
      if (!ts.isVariableStatement(statement)) continue;
      for (const { name, initializer } of statement.declarationList.declarations) {
        for (const own of namesIn(name)) this.#own.add(own);
        const of = initializer && /^([A-Za-z_$][\w$]*)\.prototype$/.exec(this.#text(initializer))?.[1];
        if (of && ts.isIdentifier(name)) this.#prototypeOf.set(name.text, of);
      }
    }
  }

  #text(node: ts.Node): string {
    return node.getText(this.#file);
  }

  #uses(text: string, declares: string[] = []): Uses {
    const words = wordsOf(text);
    return {
      words,
      own: words.filter(word => this.#own.has(word) && !declares.includes(word)),
      numbered: numberedUsesOf(text),
    };
  }

  #add(text: string, more: Partial<Piece> = {}): void {
    const declares = more.declares ?? [];
    if (more.members?.length === 0) {
      const { members: _, separator: __, end = "", ...rest } = more;
      return this.#add(text + end, rest);
    }
    this.pieces.push({ ...this.#uses(text, declares), text, declares, always: false, prepares: [], ...more });
  }

  /** An object with the exports, whose members stay or go one by one. */
  addExports(before: string, list: ts.ObjectLiteralExpression): void {
    const members = list.properties.filter(isNamed).map(property => {
      const text = this.#text(property);
      return { ...this.#uses(text), text, name: property.name.text, exported: property.name.text };
    });
    this.#add(before + "{", { always: true, words: [], own: [], numbered: [], members, separator: ",", end: "};" });
  }

  addStatement(statement: ts.Statement): void {
    if (ts.isExpressionStatement(statement) && ts.isStringLiteral(statement.expression)) return;
    if (ts.isFunctionDeclaration(statement) && statement.name)
      this.#add(this.#text(statement), { declares: [statement.name.text] });
    else if (ts.isClassDeclaration(statement) && statement.name) this.#addClass(statement, statement.name.text);
    else if (ts.isVariableStatement(statement)) this.#addVariables(statement.declarationList);
    else if (ts.isExpressionStatement(statement)) this.#addExpression(statement);
    else this.#add(this.#text(statement), { always: true });
  }

  #addClass(statement: ts.ClassDeclaration, name: string): void {
    const canGo = (member: ts.ClassElement): member is ts.MethodDeclaration | ts.AccessorDeclaration =>
      (ts.isMethodDeclaration(member) || ts.isAccessor(member)) &&
      ts.isIdentifier(member.name) &&
      !membersThatStay.has(member.name.text);
    const head = this.#file.text.slice(statement.getStart(this.#file), statement.members.pos);
    const kept = statement.members
      .filter(member => !canGo(member))
      .map(member => {
        const text = this.#text(member);
        return ts.isPropertyDeclaration(member) && !text.endsWith(";") ? text + ";" : text;
      });
    const members = statement.members.filter(canGo).map(member => {
      const text = this.#text(member);
      return { ...this.#uses(text), text, name: (member.name as ts.Identifier).text };
    });
    const sets = statement.members
      .filter(
        member => ts.isClassStaticBlockDeclaration(member) || (ts.isPropertyDeclaration(member) && isStatic(member)),
      )
      .flatMap(assignedIn)
      .filter(set => this.#own.has(set));
    this.#add([head, ...kept].join("\n") + "\n", {
      declares: [name],
      sets: [...new Set(sets)],
      members,
      separator: "\n",
      end: "}",
    });
  }

  #addVariables(list: ts.VariableDeclarationList): void {
    const keyword = list.flags & ts.NodeFlags.Const ? "const " : list.flags & ts.NodeFlags.Let ? "let " : "var ";
    for (const declaration of list.declarations) {
      const { name, initializer } = declaration;
      const text = this.#text(declaration);
      const names = namesIn(name);
      const canGo = isPure(initializer, this.#file);
      if (names.length === 1 && names[0] === "$") this.#add(`var ${text};`, { declares: ["$"], always: true });
      else if (
        ts.isObjectBindingPattern(name) &&
        names.length > 1 &&
        canGo &&
        name.elements.every(element => element.dotDotDotToken === undefined)
      ) {
        let from = this.#text(initializer!);
        if (!isSameEachTime.test(from)) {
          const shared = `takenFrom${this.pieces.length}`;
          this.#own.add(shared);
          this.#add(`const ${shared}=${from};`, { declares: [shared] });
          from = shared;
        }
        for (const element of name.elements)
          this.#add(`${keyword}{${this.#text(element)}}=${from};`, {
            declares: namesIn(element.name),
          });
      } else this.#add(`${keyword}${text};`, { declares: names, always: !canGo });
    }
  }

  #addExpression(statement: ts.ExpressionStatement): void {
    const { expression } = statement;
    const text = this.#text(statement);
    if (ts.isBinaryExpression(expression) && expression.operatorToken.kind === ts.SyntaxKind.EqualsToken) {
      const left = this.#text(expression.left);
      if (left === "$" && isListOfNames(expression.right)) return this.addExports("$=", expression.right);
      const target = /^([A-Za-z_$][\w$]*)(\.prototype)?\.[\w$]+$/.exec(left)?.[1];
      if (target !== undefined && target !== "$" && this.#own.has(target) && isPure(expression.right, this.#file))
        return this.#add(text, { prepares: this.#preparedBy(target) });
    }
    if (ts.isCallExpression(expression)) {
      const callee = this.#text(expression.expression);
      if (callee === "hideFromStack" && expression.arguments.every(ts.isIdentifier))
        return this.#add("", { hides: expression.arguments.map(argument => this.#text(argument)) });
      const [first] = expression.arguments;
      const target = first && /^([A-Za-z_$][\w$]*)(\.prototype)?$/.exec(this.#text(first))?.[1];
      if (preparingCalls.test(callee) && target && this.#own.has(target))
        return this.#add(text, { prepares: this.#preparedBy(target) });
    }
    this.#add(text, { always: true });
  }

  #preparedBy(target: string): string[] {
    const of = this.#prototypeOf.get(target);
    return of === undefined ? [target] : [target, of];
  }
}

function split(kind: Builtin["kind"], id: number, name: string, text: string): Builtin {
  const whole: Builtin = {
    kind,
    id,
    name,
    text,
    open: "",
    close: "",
    pieces: [
      { text, declares: [], always: true, prepares: [], words: wordsOf(text), own: [], numbered: numberedUsesOf(text) },
    ],
  };
  if (kind === "function") return whole;
  const file = ts.createSourceFile("module.js", text, ts.ScriptTarget.Latest, true, ts.ScriptKind.JS);
  const body = bodyOf(file);
  if (body === undefined) return whole;
  const { statements, last } = body;
  const given = last.expression;
  const list = isListOfNames(given) ? given : undefined;
  if (list === undefined && given?.getText(file) !== "$") return whole;
  const splitter = new Splitter(file, statements);
  for (const statement of statements) if (statement !== last) splitter.addStatement(statement);
  if (list !== undefined) splitter.addExports("return ", list);
  const [first] = statements;
  const isStrict = first !== undefined && ts.isExpressionStatement(first) && ts.isStringLiteral(first.expression);
  return {
    kind,
    id,
    name,
    text,
    open: text.slice(0, statements.pos) + (isStrict ? '"use strict";' : ""),
    close: (list !== undefined ? "" : last.getText(file)) + "})",
    pieces: splitter.pieces,
  };
}

const escapes: Record<string, string> = { n: "\n", t: "\t", r: "\r" };

function unescape(literal: string): string {
  return literal.replace(/\\([0-7]{3}|.)/g, (_, escaped: string) =>
    escaped.length === 3 ? String.fromCharCode(parseInt(escaped, 8)) : (escapes[escaped] ?? escaped),
  );
}

/** Reads `lokma_builtin_texts.c`. */
export function readBuiltins(path: string): Builtin[] {
  const source = readFileSync(path, "latin1");
  const texts = new Map<string, string>();
  for (const [, variable, body] of source.matchAll(/static const char (\w+)\[\] =\n((?:".*"\n?)+);/g)) {
    const lines = body!.trim().split("\n");
    texts.set(variable!, unescape(lines.map(line => line.slice(1, -1)).join("")));
  }
  const builtins: Builtin[] = [];
  for (const [, name, id, length, variable, kind] of source.matchAll(
    /\{ "([^"]+)", (\d+), (\d+), ((module|function)_\d+), /g,
  )) {
    const text = texts.get(variable!);
    if (text?.length !== Number(length))
      throw new BuildError(`${path}: the text of ${name} does not have ${length} bytes`);
    builtins.push(split(kind as Builtin["kind"], Number(id), name!, text));
  }
  if (builtins.length === 0) throw new BuildError(`${path} has no built-in modules`);
  return builtins;
}
