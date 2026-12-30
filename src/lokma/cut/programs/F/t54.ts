const server = Bun.serve({ port: 0, fetch: () => new Response(), ecdhCurve: "P-256" } as any); console.log(server.url.protocol); server.stop(true);
