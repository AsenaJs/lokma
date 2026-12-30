const build = (Bun as any)[[..."dliub"].reverse().join("")];
const one = "export function A(p: any) { const x = p.a.map((y: any) => y + 1); return <div>{x}</div>; }";
const two = "import { useState, useMemo as m } from 'react'; export const B = (p: any) => { const [a] = useState(1); return <p>{m(() => a + p.b, [a, p.b])}</p>; };";
for (const text of [one, two, one + two]) {
  const built = await build({ entrypoints: ["/in/a.tsx"], files: { "/in/a.tsx": text }, reactCompiler: true, external: ["*"] });
  const code = await built.outputs[0].text();
  console.log(built.success, code.includes("compiler-runtime"), code.length > 300);
}
