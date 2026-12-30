module.exports = Object.assign(JSON.parse(process.env.DATA), { port: Number(process.env.PORT), fetch: () => new Response("safe") });
