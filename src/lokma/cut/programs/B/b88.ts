const build = (Bun as any)[[..."dliub"].reverse().join("")];
const more = JSON.parse(atob("eyJyZWFjdENvbXBpbGVyIjp0cnVlfQ=="));
const texts: Record<string, string> = {
  "a.js": "export const a = 1;",
  "b.js": "import { a } from './a.js'; export function add(x) { return x + a } export default class Own { one() { return add(1) } }",
  "c.jsx": "export const c = <p>text</p>; const add = x => x + 1; console.log(add(1));",
  "d.tsx": "export const d: number = 1; export function render(p: any) { return <div>{p.a}</div>; }",
  "e.jsx": "'use no memo'; export function E(p) { const x = p.a.map(y => y + 1); return <div>{x}</div>; }",
  "f.mjs": "export * as f from './a.js';",
  "g.cjs": "exports.g = 1;",
};
const files = Object.fromEntries(Object.entries(texts).map(([name, text]) => ["/in/" + name, text]));
for (const name in texts) {
  const built = await build({ entrypoints: ["/in/" + name], files, external: ["react", "react/*"], ...more });
  console.log(name, built.success, (await built.outputs[0].text()).includes("compiler-runtime"));
}
