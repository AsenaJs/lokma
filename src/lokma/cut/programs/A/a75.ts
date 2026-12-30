const list: any = await import("./a76.ts");
Bun.serve({ ...list, fetch: () => new Response("safe") });
