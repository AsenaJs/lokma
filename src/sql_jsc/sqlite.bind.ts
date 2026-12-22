import * as b from "../codegen/bindgen-lib.ts";

const js = { capability: "js", throws: true } as const;

export const SQLDatabase = b.class({
  rustPath: "crate::sqlite::database::Database",
  construct: "illegal",
  estimatedSize: true,
  internalFields: ["callbacks", "insertHook", "updateHook", "deleteHook", "wrapper"],
});

const bindings = { ...js, args: { bindings: b.any }, returns: b.any, length: 1 } as const;

export const SQLStatement = b.class({
  rustPath: "crate::sqlite::statement::Statement",
  construct: "illegal",
  estimatedSize: true,
  configurable: true,
  internalFields: ["database", "userPrototype", "columnNameTransform"],
  proto: {
    run: { ...js, args: { changes: b.any, bindings: b.any }, length: 1 },
    get: { ...bindings, passThis: true },
    all: { ...bindings, passThis: true },
    iterate: { ...bindings, passThis: true },
    iterateNext: { ...js, args: { runCount: b.any }, returns: b.any, passThis: true, length: 1 },
    iterateEnd: { ...js, args: { runCount: b.any }, length: 1 },
    runCount: { getter: b.i32, ...js },
    as: { ...js, args: { classObject: b.any }, passThis: true, rustName: "as_class", length: 1 },
    values: bindings,
    raw: bindings,
    finalize: { ...js, rustName: "finalize_statement" },
    toString: { ...js, returns: b.any, rustName: "expanded_sql" },
    columns: { getter: b.any, ...js },
    columnsCount: { getter: b.i32, ...js },
    paramsCount: { getter: b.i32, ...js },
    isFinalized: { getter: b.bool },
    readonly: { getter: b.bool, ...js },
    columnTypes: { getter: b.any, ...js },
    declaredTypes: { getter: b.any, ...js },
    safeIntegers: { getter: b.bool.loose, setter: true, ...js },
    setColumnNameTransform: {
      ...js,
      args: { transform: b.any },
      passThis: true,
      privateSymbol: "setColumnNameTransform",
      length: 1,
    },
    runTail: { ...js, args: { sql: b.any }, returns: b.any, privateSymbol: "runTail", length: 1 },
  },
});

const handle = { handle: b.any } as const;

export const SQL = b.namespace({
  open: {
    ...js,
    args: { path: b.any, flags: b.any.ifPassed },
    returns: b.any,
    length: 2,
    rustPath: "crate::sqlite::database::open",
  },
  close: {
    ...js,
    args: { ...handle, force: b.bool.loose },
    length: 1,
    rustPath: "crate::sqlite::database::close",
  },
  prepare: {
    ...js,
    args: { ...handle, sql: b.any, bindings: b.any, prepareFlags: b.any, internalFlags: b.any },
    returns: b.any,
    length: 2,
    rustPath: "crate::sqlite::database::prepare",
  },
  run: {
    ...js,
    args: { ...handle, internalFlags: b.any, changes: b.any, sql: b.any, bindings: b.any },
    length: 3,
    rustPath: "crate::sqlite::database::run",
  },
  isInTransaction: {
    ...js,
    args: handle,
    returns: b.bool,
    length: 1,
    rustPath: "crate::sqlite::database::is_in_transaction",
  },
  loadExtension: {
    ...js,
    args: { ...handle, extension: b.any, entryPoint: b.any },
    length: 2,
    rustPath: "crate::sqlite::database::load_extension",
  },
  setCustomSQLite: {
    ...js,
    args: { path: b.any },
    returns: b.bool,
    length: 1,
    rustPath: "crate::sqlite::database::set_custom_sqlite",
  },
  serialize: {
    ...js,
    args: { ...handle, name: b.any },
    returns: b.any,
    length: 1,
    rustPath: "crate::sqlite::database::serialize",
  },
  deserialize: {
    ...js,
    args: { serialized: b.any, deserializeFlags: b.any },
    returns: b.any,
    length: 2,
    rustPath: "crate::sqlite::database::deserialize",
  },
  fcntl: {
    ...js,
    args: { ...handle, name: b.any, op: b.any, argument: b.any },
    returns: b.any,
    length: 2,
    rustPath: "crate::sqlite::database::file_control",
  },
  handleNumber: {
    ...js,
    args: handle,
    returns: b.any,
    length: 1,
    rustPath: "crate::sqlite::database::handle_number",
  },
  defineFunction: {
    ...js,
    args: {
      ...handle,
      name: b.any,
      argumentCount: b.any,
      flags: b.any,
      safeIntegers: b.any,
      functionOrStart: b.any,
      step: b.any.ifPassed,
      inverse: b.any.ifPassed,
      finish: b.any.ifPassed,
    },
    length: 6,
    rustPath: "crate::sqlite::database::define_function",
  },
  updateHook: {
    ...js,
    args: { ...handle, operation: b.any },
    returns: b.any,
    length: 2,
    rustPath: "crate::sqlite::database::update_hook",
  },
  setUpdateHook: {
    ...js,
    args: { ...handle, operation: b.any, hook: b.any, wrapper: b.any, internalFlags: b.any },
    length: 5,
    rustPath: "crate::sqlite::database::set_update_hook",
  },
});
