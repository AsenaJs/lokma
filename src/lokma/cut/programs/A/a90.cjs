Object.assign(require("./a89.cjs"), { port: Number(process.env.PORT), fetch: () => new Response("up") });
