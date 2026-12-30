const server = Bun.serve({ port: 0, fetch: () => new Response(), maxVersion: "TLSv1.3" } as any); console.log(server.url.protocol); server.stop(true);
