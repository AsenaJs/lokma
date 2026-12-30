require("node:path");
Object.assign(GIVEN[0], { port: Number(process.env.PORT), fetch: () => new Response("up") });
