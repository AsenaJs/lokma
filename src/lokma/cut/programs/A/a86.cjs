require("node:path");
Object.assign(arguments[0], { port: Number(process.env.PORT), fetch: () => new Response("up") });
