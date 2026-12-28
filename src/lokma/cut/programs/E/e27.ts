const options = {
  ...JSON.parse(atob("eyJodHRwMiI6dHJ1ZX0=")),
  port: Number(process.env.PORT),
  tls: { cert: process.env.ONE, key: process.env.TWO },
  fetch: () => new Response("two"),
};
Bun.serve(...([options] as [any]));
