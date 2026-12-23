import * as b from "../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::node_sqlite", removable: "Sqlite" });

/** `backup()` of `node:sqlite`, which `lk_native_module_NodeSqlite` puts in the module. */
export const backup = b.fn({
  args: { args: b.any.variadic },
  returns: b.any,
  capability: "js",
  throws: true,
  export: "Bun__NodeSqlite__backup",
  feature: "Sqlite",
});

const js = { capability: "js", throws: true } as const;
const gives = { ...js, returns: b.any } as const;
const takesOne = { args: { value: b.any }, length: 1 } as const;
const takesNamed = { args: { options: b.any }, passThis: true, ...gives } as const;
const readsOwn = { invalidThis: "undefined", ...js } as const;
const rowsOf = { args: { args: b.any.variadic }, passThis: true, ...gives } as const;
const dispose = { rustName: "dispose", name: "anonymous", ...js } as const;
const illegal = { returns: b.any, capability: "heap", throws: true } as const;

export const DatabaseSync = b.class({
  rustPath: "crate::node_sqlite::database::DatabaseSync",
  configurable: true,
  internalFields: ["callbacks", "authorizer", "limits"],
  construct: {
    args: { path: b.any, options: b.any.ifPassed },
    length: 1,
    passStructure: true,
    ...js,
  },
  call: illegal,
  own: {
    isOpen: { getter: b.bool, invalidThis: "undefined" },
    isTransaction: { getter: b.any, ...readsOwn },
    limits: { getter: b.any, passThis: true, ...readsOwn },
  },
  proto: {
    open: { rustName: "do_open", ...js },
    close: { rustName: "do_close", ...js },
    exec: { ...takesOne, ...js },
    prepare: { args: { sql: b.any, options: b.any }, length: 1, passThis: true, ...gives },
    location: { args: { name: b.any }, length: 0, ...gives },
    enableLoadExtension: { ...takesOne, ...js },
    enableDefensive: { ...takesOne, ...js },
    loadExtension: { args: { path: b.any, entryPoint: b.any }, length: 1, ...js },
    function: { args: { args: b.any.variadic }, length: 2, passThis: true, ...js },
    aggregate: { args: { name: b.any, options: b.any }, length: 2, passThis: true, ...js },
    createSession: { args: { options: b.any.ifPassed }, length: 0, passThis: true, ...gives },
    applyChangeset: { args: { changeset: b.any, options: b.any }, length: 1, ...gives },
    setAuthorizer: { ...takesOne, passThis: true, ...js },
    serialize: { args: { name: b.any }, length: 0, ...gives },
    deserialize: { args: { buffer: b.any, options: b.any }, length: 1, ...js },
    createTagStore: { args: { capacity: b.any }, length: 0, passThis: true, ...gives },
    "@@dispose": dispose,
  },
});

const flag = { ...takesOne, ...js } as const;

export const StatementSync = b.class({
  rustPath: "crate::node_sqlite::statement::StatementSync",
  configurable: true,
  estimatedSize: true,
  internalFields: ["database"],
  construct: "illegal",
  call: illegal,
  own: {
    sourceSQL: { getter: b.any, invalidThis: "undefined", ...js },
    expandedSQL: { getter: b.any, invalidThis: "undefined", ...js },
  },
  proto: {
    run: rowsOf,
    get: rowsOf,
    all: rowsOf,
    iterate: rowsOf,
    columns: gives,
    close: { rustName: "do_close", ...js },
    setReadBigInts: flag,
    setReturnArrays: flag,
    setAllowBareNamedParameters: flag,
    setAllowUnknownNamedParameters: flag,
    "@@dispose": dispose,
  },
});

export const StatementSyncIterator = b.class({
  rustPath: "crate::node_sqlite::statement::StatementSyncIterator",
  configurable: true,
  internalFields: ["statement"],
  construct: "illegal",
  call: illegal,
  proto: {
    next: { passThis: true, enumerable: false, ...gives },
    return: { passThis: true, enumerable: false, rustName: "finish", ...gives },
  },
});

export const Session = b.class({
  rustPath: "crate::node_sqlite::session::Session",
  configurable: true,
  internalFields: ["database"],
  construct: "illegal",
  call: illegal,
  proto: {
    changeset: gives,
    patchset: gives,
    close: { rustName: "do_close", ...js },
    "@@dispose": dispose,
  },
});

export const SQLTagStore = b.class({
  rustPath: "crate::node_sqlite::tag_store::SQLTagStore",
  configurable: true,
  internalFields: ["database", "statements"],
  construct: "illegal",
  call: illegal,
  own: {
    capacity: { getter: b.f64, invalidThis: "undefined" },
    db: { getter: b.any, passThis: true, ...readsOwn },
    size: { getter: b.f64, invalidThis: "undefined" },
  },
  proto: {
    run: rowsOf,
    get: rowsOf,
    all: rowsOf,
    iterate: rowsOf,
    clear: { passThis: true, ...js },
  },
});
