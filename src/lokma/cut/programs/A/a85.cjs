require("node:path");
const write = () => Object.assign(this, { port: Number(process.env.PORT), fetch: () => new Response("up") });
write();
