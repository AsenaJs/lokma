const server = Bun.serve({ port: 0, fetch: () => new Response(), rejectUnauthorized: false } as any); console.log(server.url.protocol); server.stop(true);
