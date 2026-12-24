for (const name of ["nextTick"]) process[name](() => console.log(name));
