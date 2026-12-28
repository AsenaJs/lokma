Bun.serve({
  port: Number(process.env.PORT),
  tls: { cert: process.env.ONE, key: process.env.TWO },
  http2: true,
  fetch: async request => new Response("got " + (await request.text())),
} as any);
