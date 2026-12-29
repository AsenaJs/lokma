const build = (Bun as any)[[..."dliub"].reverse().join("")];
const built = await build({ entrypoints: ["/in/a.js"], files: { "/in/a.js": "export const a = 1;" }, reactCompiler: true });
console.log(built.success, (await built.outputs[0].text()).includes("var a = 1"));
