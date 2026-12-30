const server = Bun.serve({ port: 0, fetch: () => new Response(), secureOptions: 4 } as any); console.log(server.url.protocol); server.stop(true);
