const server = Bun.serve({ port: 0, fetch: () => new Response("x"), ca: process.env.CERT } as any);
console.log(server.url.protocol);
server.stop(true);
