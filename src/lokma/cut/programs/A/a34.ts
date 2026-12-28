export default { port: Number(process.env.PORT), fetch: () => new Response(Bun.file(process.env.FILE!)) };
