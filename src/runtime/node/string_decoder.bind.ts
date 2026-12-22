import * as b from "../../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::node::string_decoder" });

const method = {
  args: { values: b.any.variadic },
  returns: b.any,
  capability: "js",
  throws: true,
  passThis: true,
} as const;

export const write = b.fn({ ...method, export: "jsStringDecoderPrototypeFunction_write" });
export const end = b.fn({ ...method, export: "jsStringDecoderPrototypeFunction_end" });
export const text = b.fn({ ...method, export: "jsStringDecoderPrototypeFunction_text" });
