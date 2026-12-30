const page = "<ListBucketResult><Name>b</Name><KeyCount>1</KeyCount><Contents><Key>a</Key><Size>4</Size></Contents></ListBucketResult>";
const server = Bun.serve({
  port: 0,
  hostname: "127.0.0.1",
  async fetch(request) {
    const { pathname, searchParams } = new URL(request.url);
    if (searchParams.has("list-type")) return new Response(page, { headers: { "content-type": "application/xml" } });
    if (request.method === "PUT") return new Response(null, { headers: { etag: `"${(await request.text()).length}"` } });
    const headers = { etag: '"x"', "last-modified": "Wed, 21 Oct 2065 07:28:00 GMT" };
    return new Response(`body of ${pathname}`, { headers });
  },
});
const child = Bun.spawn(process.argv.slice(2), {
  env: { ...process.env, S3_ENDPOINT: server.url.origin, S3_BUCKET: "b", S3_ACCESS_KEY_ID: "k", S3_SECRET_ACCESS_KEY: "s", S3_REGION: "r" },
  stdout: "inherit",
  stderr: "inherit",
});
const timer = setTimeout(() => child.kill(), 5000);
console.log("exit", await child.exited);
clearTimeout(timer);
process.exit(0);
