require("node:path");
const write = to => (to[process.env.KEY] = { port: Number(process.env.PORT), fetch: () => new Response("up") });
write(module);
