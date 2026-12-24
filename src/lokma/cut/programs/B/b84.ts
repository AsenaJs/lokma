const build = (Bun as any)[[..."dliub"].reverse().join("")];
const text = "export function A(p: any) { const x = p.a.map((y: any) => y + 1); return <div>{x}</div>; }";
try {
  const built = await build({ entrypoints: ["/in/a.tsx"], files: { "/in/a.tsx": text }, reactCompiler: true, external: ["*"] });
  console.log(built.success);
} catch (error: any) {
  console.log(error.name, error.errors?.map((one: any) => one.message));
}
