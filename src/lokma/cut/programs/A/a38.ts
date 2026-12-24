const body = new Response("text").body!;
const stream = body.pipeThrough(new CompressionStream("gzip")).pipeThrough(new DecompressionStream("gzip"));
console.log(await new Response(stream).text());
