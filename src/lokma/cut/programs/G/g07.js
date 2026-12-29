const tries = {
  buffer: () => new ArrayBuffer(2 ** 53),
  text: () => "x".repeat(2 ** 31),
  list: () => new Array(-1),
  depth: () => {
    const down = () => down() + 1;
    down();
  },
  json: () => {
    let nested = [];
    for (let i = 0; i < 200000; i++) nested = [nested];
    JSON.stringify(nested);
  },
  ring: () => {
    const ring = {};
    ring.ring = ring;
    JSON.stringify(ring);
  },
  pattern: () => new RegExp("(".repeat(5)),
  date: () => new Date(NaN).toISOString(),
  number: () => (1).toFixed(101),
  radix: () => 1n ** (2n ** 40n),
  proxy: () => new Proxy({}, { ownKeys: () => [1] }) && Object.keys(new Proxy({}, { ownKeys: () => [1] })),
};
for (const [name, run] of Object.entries(tries)) {
  try {
    run();
    console.log(name, "ran");
  } catch (error) {
    console.log(name, error instanceof Error, error.name);
  }
}
