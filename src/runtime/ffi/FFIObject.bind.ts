import * as b from "../../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::ffi::ffi_object_draft", removable: "Ffi" });

/** With four arguments the last is the deallocator. */
const view = {
  args: {
    ptr: b.any,
    byteOffset: b.any.ifPassed,
    byteLength: b.any.ifPassed,
    deallocatorContext: b.any.ifPassed,
    deallocator: b.any.ifPassed,
  },
  returns: b.any,
  feature: "Ffi",
  capability: "js",
  throws: true,
} as const;

export const toBuffer = b.fn({ ...view, export: "Bun__FFIObject__toBuffer" });
export const toArrayBuffer = b.fn({ ...view, export: "Bun__FFIObject__toArrayBuffer" });

const read = {
  args: { ptr: b.any, byteOffset: b.any },
  returns: b.f64,
  feature: "Ffi",
  capability: "heap",
  throws: true,
} as const;

const reader = (name: string) => ({
  ...read,
  export: `Bun__FFIObject__read${name[0].toUpperCase()}${name.slice(1)}`,
  rustPath: `crate::ffi::ffi_object_draft::reader::${name}`,
});

export const readU8 = b.fn(reader("u8"));
export const readU16 = b.fn(reader("u16"));
export const readU32 = b.fn(reader("u32"));
export const readPtr = b.fn(reader("ptr"));
export const readI8 = b.fn(reader("i8"));
export const readI16 = b.fn(reader("i16"));
export const readI32 = b.fn(reader("i32"));
export const readIntptr = b.fn(reader("intptr"));
export const readF32 = b.fn(reader("f32"));
export const readF64 = b.fn(reader("f64"));
export const readU64 = b.fn({ ...reader("u64"), returns: b.u64.asBigInt });
export const readI64 = b.fn({ ...reader("i64"), returns: b.any.returning("bigint"), capability: "js" });
