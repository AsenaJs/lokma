require("node:path");
for (const module of Object.values(require.cache))
  if (module[process.env.KEY]) Object.assign(module[process.env.KEY], { port: Number(process.env.PORT), fetch: () => new Response("up") });
