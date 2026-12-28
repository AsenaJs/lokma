interface Unused {
  a: number;
}

function fail(): never {
  throw new Error("x");
}

try {
  fail();
} catch (error) {
  console.log(error.stack.match(/:(\d+):\d+/)[1]);
}
