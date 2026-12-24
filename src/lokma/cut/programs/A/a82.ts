async function read() {
  const all = JSON.parse(process.env.DATA!);
  all.port = Number(process.env.PORT);
  all.fetch = () => new Response("safe");
  return all;
}
export default await read();
