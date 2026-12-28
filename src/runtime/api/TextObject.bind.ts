import * as b from "../../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::api::text_object" });

/** A member that is `undefined`, `null` or `""` leaves its default. */
export const StringWidthOptions = b.dictionary(
  { countAnsiEscapeCodes: b.any, ambiguousIsNarrow: b.any, perCodePoint: b.any },
  { allowArray: true, fromJS: true },
);

export const SliceAnsiOptions = b.dictionary(
  { ellipsis: b.any, ambiguousIsNarrow: b.any },
  { webIDL: true, fromJS: true },
);

export const WrapAnsiOptions = b.dictionary(
  { hard: b.any, wordWrap: b.any, trim: b.any, ambiguousIsNarrow: b.any },
  { webIDL: true, fromJS: true },
);

/** The global `atob`. */
export const atob = b.fn({
  removable: "Base64Globals",
  args: { input: b.string.loose.local.ifPassed },
  returns: b.string.local,
  capability: "heap",
  throws: true,
});

export const escapeHTML = b.fn({
  removable: "EscapeHtml",
  args: { input: b.string.loose.local },
  returns: b.string.local,
  capability: "heap",
  throws: true,
});

export const sliceAnsi = b.fn({
  removable: "Ansi",
  args: { input: b.string.loose.local, start: b.any, end: b.any, ellipsisOrOptions: b.any, ambiguousIsNarrow: b.any },
  returns: b.string.local,
  capability: "js",
  throws: true,
});

export const stringWidth = b.fn({
  removable: "StringWidth",
  args: { input: b.string.loose.local.optional, options: b.any },
  returns: b.f64,
  capability: "js",
  throws: true,
});

export const stripANSI = b.fn({
  args: { input: b.string.loose.local },
  returns: b.string.local,
  capability: "heap",
  throws: true,
});

export const wrapAnsi = b.fn({
  removable: "Ansi",
  args: { input: b.string.loose.local, columns: b.any, options: b.any },
  returns: b.string.local,
  capability: "js",
  throws: true,
});
