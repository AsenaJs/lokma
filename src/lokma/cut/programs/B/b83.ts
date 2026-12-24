const build = (Bun as any)[[..."dliub"].reverse().join("")];
const built = await build({ entrypoints: ["/in/a.ts"], files: { "/in/a.ts": "export const a: number = 1;" }, reactCompiler: true });
console.log(built.success, (await built.outputs[0].text()).includes("var a = 1"));
