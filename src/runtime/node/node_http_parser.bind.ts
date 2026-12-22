import * as b from "../../codegen/bindgen-lib.ts";
import * as table from "../../codegen/builtins/lib.ts";

const runsCallbacks = { returns: b.any, passThis: true, capability: "js", throws: true, length: 0 } as const;

/** https://github.com/nodejs/node/blob/v26.12.1/src/node_http_parser.cc */
export const HTTPParser = b.class({
  rustPath: "crate::node::node_http_parser::HTTPParser",
  configurable: true,
  construct: {},
  call: {},
  internalFields: {
    connections: b.instance(() => ConnectionsList),
    /** The view that `execute()` is reading. */
    input: b.any,
  },
  proto: {
    close: {},
    free: { rustName: "ignore" },
    remove: { passThis: true, capability: "js", throws: true },
    execute: { ...runsCallbacks, args: { input: b.any } },
    finish: runsCallbacks,
    initialize: {
      args: {
        type: b.i32.wrap.withValue,
        resource: b.any,
        maxHeaderSize: b.f64.otherAsNull,
        lenientFlags: b.f64.otherAsNull,
        connections: b.any,
      },
      passThis: true,
      capability: "js",
      throws: true,
      length: 0,
    },
    pause: {},
    resume: {},
    consume: { rustName: "ignore" },
    unconsume: { rustName: "ignore" },
    getCurrentBuffer: { returns: b.any, passThis: true, capability: "js", throws: true },
    duration: { returns: b.f64.optional },
    headersCompleted: { returns: b.bool.optional },
  },
});

const map = b.cell("JSC::JSMap", "JavaScriptCore/JSMap.h", "bindgen::JsLocal<'a, bun_jsc::JSMap>");
const list = {
  returns: b.any.returning("Array"),
  passThis: true,
  capability: "js",
  throws: true,
  invalidThis: "undefined",
} as const;

/** https://github.com/nodejs/node/blob/v26.12.1/src/node_http_parser.cc: `ConnectionsList` */
export const ConnectionsList = b.class({
  rustPath: "crate::node::node_http_parser::ConnectionsList",
  types: [table.exactType("$Bindgen.ConnectionsList")],
  configurable: true,
  construct: { passStructure: true, capability: "heap", length: 2 },
  call: {},
  /** `Map`s whose keys are parsers, in the order that they were listed in. */
  internalFields: { allConnections: map, activeConnections: map },
  proto: {
    all: list,
    idle: list,
    active: list,
    expired: { ...list, args: { headersTimeout: b.u32.wrap, requestTimeout: b.u32.wrap } },
  },
});
