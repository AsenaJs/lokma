import * as b from "../../codegen/bindgen-lib.ts";
import * as table from "../../codegen/builtins/lib.ts";
import { Blob } from "./Blob.bind.ts";

export default b.module({ rustPath: "crate::webcore::s3_file" });

const member = {
  returns: b.any,
  capability: "js",
  throws: true,
  invalidThis: "accept",
  writable: false,
  configurable: true,
  length: 1,
} as const;

/** What `Bun.file` makes of an "s3://" path, and an `S3Client` of a key. */
export const S3File = b.class({
  extends: Blob,
  rustTraits: ["crate::webcore::s3_file::S3FileMembers"],
  types: [table.viewType("bun.S3File")],
  lockedMembers: ["prototype"],
  proto: {
    /** `presign(undefined)` signs with the `acl` and `storageClass` of the store, `presign()` without. */
    presign: {
      ...member,
      rustName: "s3_presign",
      args: { options: b.any.ifPassed },
      returns: b.any.returning("string"),
    },
    stat: { ...member, rustName: "s3_stat", returns: b.any.returning("Promise") },
    bucket: {
      getter: b.any.returning("string", "undefined"),
      capability: "heap",
      throws: true,
      configurable: true,
    },
  },
});
