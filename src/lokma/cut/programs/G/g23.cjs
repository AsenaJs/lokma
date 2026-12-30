const load = name => {
  try {
    return require(process.cwd() + "/" + name).a;
  } catch (error) {
    if (error.code !== "MODULE_NOT_FOUND") throw error;
    return "none";
  }
};
console.log(load("none.js"));
console.log(load("a.js"));
