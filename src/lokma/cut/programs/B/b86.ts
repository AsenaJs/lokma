const build = (Bun as any)[[..."dliub"].reverse().join("")];
const more = JSON.parse(atob("eyJyZWFjdENvbXBpbGVyIjp0cnVlfQ=="));
const texts = [
  "export function A(p) { const x = p.a.map(y => y + 1); return <div>{x}</div>; }",
  "export const B = p => { const x = p.a.map(y => y + 1); return <div>{x}</div>; };",
  "import { memo } from 'react'; export default memo(function (p) { const x = p.a.map(y => y + 1); return <div>{x}</div>; });",
  "import { useState } from 'react'; export function useOwn(p) { const [a] = useState(p); return [a, p.b.map(y => y + 1)]; }",
];
for (const text of texts)
  try {
    const built = await build({ entrypoints: ["/in/a.jsx"], files: { "/in/a.jsx": text }, external: ["*"], ...more });
    console.log(built.success);
  } catch (error: any) {
    console.log(error.name, error.errors?.map((one: any) => one.message));
  }
