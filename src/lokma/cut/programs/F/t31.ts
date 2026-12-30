const show = async (name: string, start: () => unknown) => {
  try {
    console.log(name, await start());
  } catch (error: any) {
    console.log(name, error.code ?? error.name, error.message?.split("\n")[0]);
  }
};
for (const name of ["PG_NOWHERE", "PG_RUBBISH", "PG_SAFE", "MY_NOWHERE", "MY_RUBBISH"]) {
  const sql = new Bun.SQL(process.env[name]!, { max: 1, connectionTimeout: 2, ...(name === "PG_SAFE" ? { tls: { ca: process.env.CERT, checkServerIdentity: (host: string, cert: any) => void console.log(host, cert.subject.CN) } } : {}) } as any);
  await show(name, () => sql`select 1`);
  await sql.close({ timeout: 0 }).catch(() => {});
}
process.exit(0);
