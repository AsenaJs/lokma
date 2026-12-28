const response = await fetch(process.env.TWO_AT!, { protocol: "http2" } as any);
console.log(response.status, await response.text());
