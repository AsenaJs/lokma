const build = (Bun as any)[[..."dliub"].reverse().join("")];
const more = JSON.parse(atob("eyJyZWFjdENvbXBpbGVyIjp0cnVlfQ=="));
const texts = ["export const a: number = 1;", "export function A(p: any) { const x = p.a.map((y: any) => y + 1); return <div>{x}</div>; }"];
for (const text of texts)
  try {
    const built = await build({ entrypoints: ["/in/a.tsx"], files: { "/in/a.tsx": text }, external: ["*"], ...more });
    console.log(built.success);
  } catch (error: any) {
    console.log(error.name, error.errors?.map((one: any) => one.message));
  }
