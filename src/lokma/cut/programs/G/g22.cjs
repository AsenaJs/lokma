const show = value => JSON.stringify(value instanceof Uint8Array ? [...value] : value);
const load = name => {
  try {
    return show(require(process.cwd() + "/" + name));
  } catch (error) {
    return String(error.message).split("'")[0].trim() + " " + error.code;
  }
};
const read = (name, type) =>
  import(process.cwd() + "/" + name, type ? { with: { type } } : undefined).then(
    ({ default: value }) => show(value).replace(JSON.stringify(process.cwd()).slice(1, -1), "."),
    error => String(error.message).split("'")[0].trim(),
  );
(async () => {
  const [, , names, types] = process.argv;
  for (const name of names.split(",")) console.log(name, load(name), await read(name));
  for (const pair of types.split(",")) console.log(pair, await read(...pair.split(" ")));
})();
