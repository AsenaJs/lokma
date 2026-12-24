const parts: any = (new Response("grün") as any).textStream();
for await (const part of parts) console.log(part);
