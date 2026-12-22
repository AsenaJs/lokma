/**
 * What native code gives to the modules of src/js, by the name of its symbol in C, as far as the files of `cases` need
 * it. The value of this script is the table. run.ts puts `errorCodes` in front: the codes of src/jsc/bindings/ErrorCode.ts.
 */
(() => {
  "use strict";

  globalThis.Bun ??= { enableANSIColors: false, env: {} };
  if (globalThis.natives) natives.Buffer = { isBuffer: () => false };
  const ticks = [];
  globalThis.process ??= { nextTick: (callback, ...values) => void ticks.push(() => callback(...values)) };
  globalThis.runTicks = () => {
    const isWaiting = ticks.length > 0;
    while (ticks.length > 0) ticks.shift()();
    return isWaiting;
  };

  const brand = (prototype, name) => {
    const { get, value } = Object.getOwnPropertyDescriptor(prototype, name);
    const read = get ?? value;
    return object => {
      try {
        read.call(object);
        return true;
      } catch {
        return false;
      }
    };
  };
  const isObject = value => Object(value) === value;
  const tag = value => Object.prototype.toString.call(value);
  const typedArrayName = Object.getOwnPropertyDescriptor(
    Object.getPrototypeOf(Uint8Array.prototype),
    Symbol.toStringTag,
  ).get;
  const isWeak = (prototype, value) => {
    try {
      prototype.has.call(value, {});
      return true;
    } catch {
      return false;
    }
  };
  const boxed = {
    isNumberObject: brand(Number.prototype, "valueOf"),
    isStringObject: brand(String.prototype, "valueOf"),
    isBooleanObject: brand(Boolean.prototype, "valueOf"),
    isBigIntObject: brand(BigInt.prototype, "valueOf"),
    isSymbolObject: brand(Symbol.prototype, "valueOf"),
  };
  for (const [name, check] of Object.entries(boxed)) boxed[name] = value => isObject(value) && check(value);
  const isArrayBuffer = brand(ArrayBuffer.prototype, "byteLength");
  const isSharedArrayBuffer = brand(SharedArrayBuffer.prototype, "byteLength");
  const isMapIterator = value => tag(value) === "[object Map Iterator]";
  const isSetIterator = value => tag(value) === "[object Set Iterator]";
  const isPromise = value => {
    if (!isObject(value)) return false;
    try {
      Promise.prototype.then.call(value);
      return true;
    } catch {
      return false;
    }
  };

  const types = {
    ...boxed,
    isBoxedPrimitive: value => Object.values(boxed).some(check => check(value)),
    isAnyArrayBuffer: value => isArrayBuffer(value) || isSharedArrayBuffer(value),
    isArrayBuffer,
    isSharedArrayBuffer,
    isArgumentsObject: value => tag(value) === "[object Arguments]",
    isDataView: value => ArrayBuffer.isView(value) && typedArrayName.call(value) === undefined,
    isTypedArray: value => typedArrayName.call(value) !== undefined,
    isUint8Array: value => typedArrayName.call(value) === "Uint8Array",
    isExternal: () => false,
    isModuleNamespaceObject: value => tag(value) === "[object Module]",
    isNativeError: value => isObject(value) && Error.prototype.isPrototypeOf(value),
    isDate: brand(Date.prototype, "getTime"),
    isRegExp: value => isObject(value) && value !== RegExp.prototype && brand(RegExp.prototype, "global")(value),
    isMap: brand(Map.prototype, "size"),
    isSet: brand(Set.prototype, "size"),
    isWeakMap: value => isWeak(WeakMap.prototype, value),
    isWeakSet: value => isWeak(WeakSet.prototype, value),
    isPromise,
    isProxy: () => false,
    isEventTarget: () => false,
  };

  function received(value) {
    if (value == null) return ` Received ${value}`;
    if (typeof value === "function") return ` Received function ${value.name}`;
    if (typeof value === "object") {
      if (value.constructor?.name) return ` Received an instance of ${value.constructor.name}`;
      return ` Received ${shown(value)}`;
    }
    const text = typeof value === "string" ? `'${value.slice(0, 25)}${value.length > 25 ? "..." : ""}'` : String(value);
    return ` Received type ${typeof value} (${text}${typeof value === "bigint" ? "n" : ""})`;
  }
  const shown = value => {
    if (typeof value === "string") return `'${value}'`;
    if (Array.isArray(value)) return `[ ${value.map(shown).join(", ")} ]`.replace("[  ]", "[]");
    return isObject(value) ? "[Object: null prototype] {}" : String(value);
  };
  const grouped = text => {
    const [, sign, digits] = /^(-?)(\d+)$/.exec(text) ?? [];
    return digits === undefined ? text : sign + digits.replace(/\B(?=(\d{3})+$)/g, "_");
  };
  const primitives = ["string", "function", "number", "object", "Function", "Object", "boolean", "bigint", "symbol"];
  const listed = (items, word) =>
    items.length < 3 ? items.join(` ${word} `) : `${items.slice(0, -1).join(", ")}, ${word} ${items.at(-1)}`;

  function expectedTypes(expected) {
    const all = [expected].flat();
    const kinds = all.filter(name => primitives.includes(name)).map(name => name.toLowerCase());
    const classes = all.filter(name => !primitives.includes(name));
    const parts = [];
    if (kinds.length) parts.push(`${kinds.length > 1 ? "one of type" : "of type"} ${listed(kinds, "or")}`);
    if (classes.length) parts.push(`an instance of ${listed(classes, "or")}`);
    return parts.join(" or ");
  }

  const messages = {
    ERR_INVALID_ARG_TYPE: (name, expected, value) => {
      const subject = name.endsWith(" argument")
        ? `The ${name}`
        : `The "${name}" ${name.includes(".") ? "property" : "argument"}`;
      return `${subject} must be ${expectedTypes(expected)}.${received(value)}`;
    },
    ERR_INVALID_ARG_VALUE: (name, value, reason = "is invalid") =>
      `The ${name.includes(".") ? "property" : "argument"} '${name}' ${reason}. Received ${shown(value)}`,
    ERR_OUT_OF_RANGE: (name, range, value) =>
      `The value of "${name}" is out of range. It must be ${range}. Received ${
        typeof value === "number" && Math.abs(value) > 2 ** 32 ? grouped(String(value)) : String(value)
      }`,
    ERR_UNHANDLED_ERROR: value => `Unhandled error.${value === undefined ? "" : ` (${value})`}`,
  };

  function jsFunctionMakeErrorWithCode(number, ...values) {
    const [code, constructor] = errorCodes[number];
    const message = messages[code] ? messages[code](...values) : String(values[0]);
    const error = new globalThis[constructor](message);
    Object.defineProperty(error, "code", { value: code, writable: true, enumerable: true, configurable: true });
    return error;
  }
  const codeNumbers = new Map(errorCodes.map(([code], number) => [code, number]).reverse());
  const make = (code, ...values) => jsFunctionMakeErrorWithCode(codeNumbers.get(code), ...values);

  function validateNumber(value, name, min, max) {
    if (typeof value !== "number") throw make("ERR_INVALID_ARG_TYPE", name, "number", value);
    if (
      (min != null && value < min) ||
      (max != null && value > max) ||
      ((min != null || max != null) && value !== value)
    ) {
      const range = [min != null && `>= ${min}`, max != null && `<= ${max}`].filter(Boolean).join(" && ");
      throw make("ERR_OUT_OF_RANGE", name, range, value);
    }
  }
  function validateInteger(value, name, min = Number.MIN_SAFE_INTEGER, max = Number.MAX_SAFE_INTEGER) {
    if (typeof value !== "number") throw make("ERR_INVALID_ARG_TYPE", name, "number", value);
    if (!Number.isInteger(value)) throw make("ERR_OUT_OF_RANGE", name, "an integer", value);
    if (value < min || value > max) throw make("ERR_OUT_OF_RANGE", name, `>= ${min} && <= ${max}`, value);
  }
  function validateObject(value, name, options = 0) {
    const isFine =
      (value === null ? options & 1 : true) &&
      (Array.isArray(value) ? options & 2 : true) &&
      (typeof value === "function" ? options & 4 : typeof value === "object");
    if (!isFine) throw make("ERR_INVALID_ARG_TYPE", name, "object", value);
  }
  function validateAbortSignal(value, name) {
    if (value !== undefined && (!isObject(value) || !("aborted" in value))) {
      throw make("ERR_INVALID_ARG_TYPE", name, "AbortSignal", value);
    }
  }

  const missing = name => {
    const absent = () => {
      throw new Error(`${name} has no stand-in`);
    };
    return absent;
  };
  const isIndex = key => typeof key === "string" && String(key >>> 0) === key && key !== "4294967295";
  const pathFunctions = {};
  for (const kind of ["Posix", "Win32"]) {
    for (const name of [
      "basename",
      "dirname",
      "extname",
      "format",
      "isAbsolute",
      "join",
      "normalize",
      "parse",
      "relative",
      "resolve",
      "toNamespacedPath",
    ]) {
      pathFunctions[`js2native_bindgen_node_path_${name}${kind}`] = missing(`${name}${kind}`);
    }
  }

  return {
    missing,
    ...pathFunctions,
    jsFunctionMakeErrorWithCode,
    jsFunctionMakeAbortError(message = "The operation was aborted", options) {
      const error = new Error(message, options);
      error.name = "AbortError";
      error.code = "ABORT_ERR";
      return error;
    },
    js2native_bindgen_node_validators_validateNumber: validateNumber,
    js2native_bindgen_node_validators_validateInteger: validateInteger,
    js2native_bindgen_node_validators_validateObject: validateObject,
    js2native_bindgen_node_validators_validateAbortSignal: validateAbortSignal,
    js2native_bindgen_EventTarget_getEventListeners: () => undefined,
    js2native_bindgen_node_util_binding_extractedSplitNewLinesFastPathStringsOnly: value =>
      /^[\x00-\xff]*$/.test(value) ? value.split(/(?<=\n)/) : undefined,
    jsFunctionIsMapIterator: isMapIterator,
    jsFunctionIsSetIterator: isSetIterator,
    js2native_bindgen_TextObject_stringWidth: text => [...text].length,
    jsFunctionGetOwnNonIndexProperties: (value, filter) =>
      Reflect.ownKeys(value).filter(
        key => !isIndex(key) && (filter !== 2 || Object.prototype.propertyIsEnumerable.call(value, key)),
      ),
    jsFunctionModuleGraphOfFrame: () => undefined,
    jsFunctionModuleGraphFrameOfFrame: () => undefined,
    jsFunctionIsFrameOfStoppedModuleGraph: () => false,
    jsFunctionReportUncaughtException(error) {
      throw error;
    },
    lk_native_module_NodeUtilTypes: types,
    lk_native_module_NodeModule: { builtinModules: ["events", "path", "util"] },
    lk_native_module_NodeBuffer: { INSPECT_MAX_BYTES: 50 },
  };
})();
