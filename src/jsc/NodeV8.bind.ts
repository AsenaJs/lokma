import * as b from "../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::node_v8" });

/** Whether the engine stores the string with one byte per character. */
export const isStringOneByteRepresentation = b.fn({
  args: { content: b.string.view },
  expected: { content: ["string"] },
  returns: b.bool,
});
