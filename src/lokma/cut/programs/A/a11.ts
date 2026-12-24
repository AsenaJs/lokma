const response = await fetch(process.env.THREE_AT!, { protocol: "http3" } as any);
console.log(response.status, await response.text());
