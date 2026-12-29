require("node:path");
Object.assign(eval("exp" + "orts"), { port: Number(process.env.PORT), fetch: () => new Response("up") });
