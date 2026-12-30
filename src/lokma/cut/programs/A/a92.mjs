import entry from "./a91.cjs";
Object.assign(entry, { port: Number(process.env.PORT), fetch: () => new Response("up") });
