const one = JSON.parse(process.env.DATA!);
one.port = Number(process.env.PORT);
one.fetch = () => new Response("safe");
(Bun.serve as any).bind(Bun)(one);
