require("node:path");
const write = (...all) => Object.assign(all[0], { port: Number(process.env.PORT), fetch: () => new Response("up") });
write(...arguments);
