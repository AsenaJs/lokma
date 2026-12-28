const options = JSON.parse(process.env.DATA!);
Bun.serve({ ...options, port: Number(process.env.PORT), fetch: () => new Response("safe") });
