Bun.serve({ port: Number(process.env.PORT), cert: process.env.ONE, key: process.env.TWO, fetch: () => new Response("safe") } as any);
