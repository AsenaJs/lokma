for await (const part of new Response("chunk").body!) console.log(part.length);
