for (const name of ["SIGINT", "SIGTERM"]) process.on(name, () => console.log("a"));
