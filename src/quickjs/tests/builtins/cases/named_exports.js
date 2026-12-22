const { innerOk } = load("internal:assert/utils");

print(typeof innerOk);
print(innerOk(() => {}, 1, true));
try {
  innerOk(() => {}, 1, false, new RangeError("the message"));
} catch (error) {
  print(`${error.name}: ${error.message}`);
}

const http = load("internal:http");
print(Object.keys(http).join());
print(typeof http.drainMicrotasks, http.METHODS.length, http.STATUS_CODES[404]);
