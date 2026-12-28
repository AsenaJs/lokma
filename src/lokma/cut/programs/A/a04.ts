Bun.serve({ port: Number(process.env.PORT), certFile: process.env.ONE_FILE, keyFile: process.env.TWO_FILE, fetch: () => new Response("safe") } as any);
