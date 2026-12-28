Bun.serve({ port: Number(process.env.PORT), tls: { cert: process.env.ONE, key: process.env.TWO }, fetch: () => new Response("safe") });
