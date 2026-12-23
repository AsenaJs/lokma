/** A function and a class of a removable feature, for `../bindgen.c`. `prepare.ts` gives the file the name that the generator takes. */
import * as b from "../../../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::removable", removable: "Shell" });

export const measure = b.fn({ args: { text: b.string.loose.utf8, times: b.i32.loose }, returns: b.i32 });

export const Removable = b.class({
  rustPath: "crate::removable::Removable",
  construct: { args: { start: b.i32.loose } },
  proto: {
    add: { args: { amount: b.i32.loose }, returns: b.i32 },
    count: { getter: b.i32.loose, setter: true },
  },
});
