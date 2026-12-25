const { ask } = await import(process.env.AT + "/builds.ts");
console.log(await ask());
