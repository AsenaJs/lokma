try {
  await Bun.build({ entrypoints: ["/in/a.js"], files: { "/in/a.js": "let a = ;" } });
} catch (error) {
  console.log(error.name, error.errors[0].message);
}
