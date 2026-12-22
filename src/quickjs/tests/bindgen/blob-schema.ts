/// What `b.blob` takes, in the place of `src/runtime/webcore/Blob.bind.ts`. The build would take a file with such a name: `prepare.ts` gives it one.
import * as b from "../../../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::blob" });

export const Blob = b.class({
  rustPath: "crate::blob::Blob",
  refCounted: true,
  construct: { args: { parts: b.any } },
  static: {
    file: { returns: b.any, capability: "heap" },
    SMALLEST: { constant: 1 },
    LARGEST: { constant: 9, writable: true },
  },
  proto: { slice: { args: { start: b.u32, end: b.u32 }, returns: b.any, capability: "heap" } },
});
