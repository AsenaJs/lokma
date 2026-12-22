/**
 * Runs a file of `cases` in the bun that runs this: `bun stock.js <generated directory> <file>`. `load("node:path")` is
 * that bun's own module. A module that no program can load, `load("internal:primordials")`, is the text that quickjs-ng
 * gets, evaluated here: the two engines have to agree about it.
 */
const { readFileSync } = require("node:fs");
const { join } = require("node:path");
const vm = require("node:vm");

const [generated, file] = process.argv.slice(2);
const texts = readFileSync(join(generated, "codegen", "lokma_builtin_texts.c"), "utf8");
const nativeRows = readFileSync(join(generated, "codegen", "lokma_builtin_natives.c"), "utf8");
const names = [...texts.matchAll(/^ {4}\{ "([^"]+)", (\d+), \d+, module_\d+,/gm)].map(match => match[1]);
const nativeModules = [...nativeRows.matchAll(/^ {4}\{ "([^"]+)", lk_native_module_\w+ \},$/gm)].map(match => match[1]);
const natives = [...nativeRows.matchAll(/^ {4}\{ "([^"]+)", (\w+), (\w+), \d+ \},$/gm)].map(
  ([, name, create, call]) => ({
    name,
    symbol: create === "0" ? call : create,
    isFunction: create === "0",
  }),
);

const standins = vm.runInThisContext(readFileSync(join(generated, "standins.js"), "utf8"));
const symbols = new Map();
const evaluated = new Map();
const isInternal = name => name.startsWith("internal:");

const operations = {
  apply: (fn, self, list) => Reflect.apply(fn, self, list ?? []),
  asyncContext: [undefined],
  call: (fn, self, ...list) => Reflect.apply(fn, self, list),
  getByIdDirect: (object, name) => (Object.hasOwn(object, name) ? object[name] : undefined),
  getInternalField: (object, index) => object[index],
  isArray: Array.isArray,
  isJSArray: Array.isArray,
  isMap: value => value instanceof Map,
  isObject: value => Object(value) === value,
  isPromise: value => value instanceof Promise,
  isSet: value => value instanceof Set,
  isTypedArrayView: value => ArrayBuffer.isView(value) && !(value instanceof DataView),
  lazy(id) {
    const { name, symbol, isFunction } = natives[id];
    const value = standins[symbol] ?? standins.missing(symbol);
    return isFunction ? Object.defineProperty((...list) => value(...list), "name", { value: name }) : value;
  },
  min: Math.min,
  natives: globalThis,
  makeErrorWithCode: standins.jsFunctionMakeErrorWithCode,
  putByValDirect: (object, name, value) =>
    Object.defineProperty(object, name, { value, writable: true, enumerable: true, configurable: true }),
  require: id => load(names[id] ?? nativeModules[id - names.length]),
};

function aliased(name) {
  if (symbols.has(name)) return symbols.get(name);
  const symbol = Symbol(name);
  symbols.set(name, symbol);
  const holders = [Map, Set, WeakMap, WeakSet, Promise, String, Array, Function].map(({ prototype }) => prototype);
  for (const holder of [...holders, Object, Promise]) {
    const descriptor = Object.getOwnPropertyDescriptor(holder, name);
    if (descriptor) Object.defineProperty(holder, symbol, { ...descriptor, enumerable: false });
  }
  return symbol;
}

function load(name) {
  if (!isInternal(name)) return require(name);
  if (!evaluated.has(name)) {
    const path = join(generated, "js", `${name.replace(":", "/")}.js`);
    const wrapper = vm.runInThisContext(readFileSync(path, "utf8"), { filename: name });
    const [, parameters] = /^\(function\(([^)]*)\)/.exec(wrapper.toString().replace(/^/, "("));
    const values = parameters
      .split(",")
      .filter(Boolean)
      .map(parameter => {
        if (parameter.startsWith("$$")) return aliased(parameter.slice(2));
        const value = operations[parameter.slice(1)] ?? globalThis[parameter.slice(1)];
        if (value === undefined) throw new Error(`stock.js has no ${parameter}, which ${name} uses`);
        return value;
      });
    evaluated.set(name, wrapper.apply(globalThis, values));
  }
  return evaluated.get(name);
}

globalThis.load = load;
globalThis.print = text => process.stdout.write(`${text}\n`);
vm.runInThisContext(readFileSync(file, "utf8"), { filename: file });
