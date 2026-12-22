import * as b from "../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::node_tty" });

export const isatty = b.fn({ args: { fd: b.i32.wrap.ifPassed }, returns: b.bool, export: "jsFunctionTty_isatty" });

const anyArguments = { args: { args: b.any.variadic }, capability: "js", throws: true } as const;
const errno = { returns: b.i32, ...anyArguments } as const;
const isKnown = { returns: b.bool, ...anyArguments } as const;

export const setRawMode = b.fn({ export: "jsTTYSetMode", ...errno });
export const getWindowSize = b.fn({
  args: { fd: b.i32.wrap.ifPassed, size: b.any.ifPassed },
  returns: b.bool,
  capability: "js",
  throws: true,
  export: "Process_functionInternalGetWindowSize",
});

export const createBunTTYFunctions = b.value({ returns: b.any, capability: "js", throws: true });

export const TTYWrap = b.class({
  rustPath: "crate::node_tty::TTYWrap",
  className: "LibuvStreamWrap",
  jsType: "JSC::ObjectType",
  construct: { args: { fd: b.i32.wrap.ifPassed }, length: 1, passStructure: true, capability: "js", throws: true },
  call: { returns: b.any, capability: "heap", throws: true },
  proto: {
    getWindowSize: { length: 1, invalidThis: "accept", ...isKnown },
    setRawMode: { invalidThis: "accept", ...errno },
  },
});
