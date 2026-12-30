const name = [..."2ptth"].reverse().join("");
const pair = JSON.parse(process.env.PAIR!);
try {
  const server = Bun.serve({ hostname: "127.0.0.1", port: 0, tls: pair, fetch: () => new Response("safe"), [name]: true } as any);
  server.stop(true);
} catch (error: any) {
  if (!error.message.includes("--keep=")) throw error;
}
console.log("goes on");
process.exit(0);
