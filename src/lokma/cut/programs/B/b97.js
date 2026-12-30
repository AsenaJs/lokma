for (const name of process.argv.slice(2)) {
  const found = await import(name + ".json").catch(error => error);
  console.log(found.default?.v ?? found.code);
}
