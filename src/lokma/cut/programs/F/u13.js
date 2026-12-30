for (const host of ["b\u00fccher.example", "xn--bcher-kva.example", "b%C3%BCcher.example", ""])
  try {
    process.dlopen({ exports: {} }, `file://${host}/_nowhere.node`);
  } catch (error) {
    console.log(error.name, error.code);
  }
