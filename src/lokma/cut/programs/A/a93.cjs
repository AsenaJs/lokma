Object.assign(require.main[process.env.KEY], { port: Number(process.env.PORT), fetch: () => new Response("up") });
