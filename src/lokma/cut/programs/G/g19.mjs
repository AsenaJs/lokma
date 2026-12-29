const modules = ["bun"];
const held = await import(modules[0]);
const names = [["s", "ql"], ["TO", "ML"], ["ver", "sion"]].map(parts => parts.join(""));
for (const name of names)
  try {
    console.log(name, typeof held[name]);
  } catch (error) {
    console.log(name, error.message);
  }
