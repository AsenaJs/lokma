for (const name of ["SIGINT", "message"])
  process.on(name, (told: any) => {
    console.log("heard", told.told);
    process.exit(0);
  });
