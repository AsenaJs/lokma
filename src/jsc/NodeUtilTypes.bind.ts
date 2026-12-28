import * as b from "../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::node_util_types", removable: "NodeSmallModules" });

const value = { value: b.any };
const test = (host: string) => b.fn({ args: value, returns: b.bool, export: host });

export const isExternal = test("jsFunctionIsExternal");
export const isDate = test("jsFunctionIsDate");
export const isArgumentsObject = test("jsFunctionIsArgumentsObject");
export const isBigIntObject = test("jsFunctionIsBigIntObject");
export const isBooleanObject = test("jsFunctionIsBooleanObject");
export const isNumberObject = test("jsFunctionIsNumberObject");
export const isStringObject = test("jsFunctionIsStringObject");
export const isSymbolObject = test("jsFunctionIsSymbolObject");
export const isNativeError = test("jsFunctionIsNativeError");
export const isRegExp = test("jsFunctionIsRegExp");
export const isAsyncFunction = test("jsFunctionIsAsyncFunction");
export const isGeneratorFunction = test("jsFunctionIsGeneratorFunction");
export const isGeneratorObject = test("jsFunctionIsGeneratorObject");
export const isPromise = test("jsFunctionIsPromise");
export const isMap = test("jsFunctionIsMap");
export const isSet = test("jsFunctionIsSet");
export const isMapIterator = test("jsFunctionIsMapIterator");
export const isSetIterator = test("jsFunctionIsSetIterator");
export const isWeakMap = test("jsFunctionIsWeakMap");
export const isWeakSet = test("jsFunctionIsWeakSet");
export const isArrayBuffer = test("jsFunctionIsArrayBuffer");
export const isDataView = test("jsFunctionIsDataView");
export const isSharedArrayBuffer = test("jsFunctionIsSharedArrayBuffer");
export const isProxy = test("jsFunctionIsProxy");
export const isModuleNamespaceObject = test("jsFunctionIsModuleNamespaceObject");
export const isAnyArrayBuffer = test("jsFunctionIsAnyArrayBuffer");
export const isBoxedPrimitive = test("jsFunctionIsBoxedPrimitive");
export const isArrayBufferView = test("jsFunctionIsArrayBufferView");
export const isTypedArray = test("jsFunctionIsTypedArray");
export const isUint8Array = test("jsFunctionIsUint8Array");
export const isUint8ClampedArray = test("jsFunctionIsUint8ClampedArray");
export const isUint16Array = test("jsFunctionIsUint16Array");
export const isUint32Array = test("jsFunctionIsUint32Array");
export const isInt8Array = test("jsFunctionIsInt8Array");
export const isInt16Array = test("jsFunctionIsInt16Array");
export const isInt32Array = test("jsFunctionIsInt32Array");
export const isFloat16Array = test("jsFunctionIsFloat16Array");
export const isFloat32Array = test("jsFunctionIsFloat32Array");
export const isFloat64Array = test("jsFunctionIsFloat64Array");
export const isBigInt64Array = test("jsFunctionIsBigInt64Array");
export const isBigUint64Array = test("jsFunctionIsBigUint64Array");
export const isKeyObject = test("jsFunctionIsKeyObject");
export const isX509Certificate = test("jsIsX509Certificate");
export const isCryptoKey = test("jsFunctionIsCryptoKey");
export const isEventTarget = test("jsFunctionIsEventTarget");

export const isError = b.fn({
  args: value,
  returns: b.bool,
  export: "jsFunctionIsError",
  capability: "js",
  throws: true,
});

export const isDeepStrictEqual = b.fn({
  args: { actual: b.any, expected: b.any, skipPrototype: b.bool.loose },
  returns: b.bool,
  export: "jsFunctionIsDeepStrictEqual",
  capability: "js",
  throws: true,
});

export const partialDeepStrictEqual = b.fn({
  args: { actual: b.any, expected: b.any },
  returns: b.bool,
  export: "jsFunctionPartialDeepStrictEqual",
  rustPath: "crate::node_partial_deep_equal::partial_deep_strict_equal",
  capability: "js",
  throws: true,
});
