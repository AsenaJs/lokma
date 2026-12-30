const show = async (name: string, start: () => unknown) => {
  try {
    console.log(name, await start());
  } catch (error: any) {
    console.log(name, error.code ?? error.name, error.message?.split("\n")[0]);
  }
};
for (const name of ["NOWHERE", "RUBBISH", "SAFE"]) {
  const client = new Bun.RedisClient(process.env[name]!, { autoReconnect: false, connectionTimeout: 2000, tls: name === "SAFE" ? { rejectUnauthorized: false } : undefined } as any);
  await show(name, () => client.get("k"));
  client.close();
}
process.exit(0);
