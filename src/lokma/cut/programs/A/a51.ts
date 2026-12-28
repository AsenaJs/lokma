const list = [JSON.parse(process.env.DATA!)];
list[0].port = Number(process.env.PORT);
list[0].fetch = () => new Response("safe");
(Bun.serve as any).apply(Bun, list);
