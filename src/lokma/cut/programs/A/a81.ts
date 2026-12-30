export default { ...JSON.parse(process.env.DATA!), port: Number(process.env.PORT), fetch: () => new Response("safe") };
