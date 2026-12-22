const validators = load("internal:validators");

const attempt = (name, ...values) => {
  let text;
  try {
    text = `returned ${validators[name](...values)}`;
  } catch (error) {
    text = `${error.name} ${error.code} ${error.message}`;
  }
  print(`${name}: ${text}`);
};

print(Object.keys(validators).join());
print(
  Object.entries(validators)
    .filter(([, value]) => typeof value === "number")
    .join("|"),
);

for (const value of [
  "text",
  "",
  5,
  5n,
  null,
  undefined,
  {},
  [],
  Symbol("s"),
  true,
  function named() {},
  class Named {},
  Object.create(null),
  new Map(),
]) {
  attempt("validateString", value, "value");
  attempt("validateFunction", value, "options.callback");
  attempt("validateBoolean", value, "flag");
}
attempt("validateStringWithoutNullBytes", "a\0b", "path");
attempt("validateStringWithoutNullBytes", "ab", "path");
attempt("validateStringWithoutNullBytes", 5, "path");
attempt("throwIfNullBytesInFileName", "a\0b");
attempt("throwIfNullBytesInFileName", "ab");
attempt("getValidatedFsPath", "a/b");
attempt("getValidatedFsPath", "a\0b", "file");

for (const token of ["accept", "x-y", "a b", "", "é", "a:b", "!#$%&'*+-.^_`|~"]) attempt("checkIsHttpToken", token);

const link = "</styles.css>; rel=preload; as=style";
attempt("validateLinkHeaderValue", link);
attempt("validateLinkHeaderValue", [link, '</a.js>; rel="preload"']);
attempt("validateLinkHeaderValue", []);
attempt("validateLinkHeaderValue", "styles.css");
attempt("validateLinkHeaderValue", `${link}\n`);
attempt("validateLinkHeaderValue", 5);
attempt("validateLinkHeaderValue", `<>${";a=b".repeat(200)} `);

for (const size of [0, 2 ** 32 - 1, 2 ** 32, 2 ** 32 + 1]) attempt("clampZlibChunkSize", size);
print(validators.validateString.name + validators.validateString.length + validators.validateLinkHeaderValue.name);
