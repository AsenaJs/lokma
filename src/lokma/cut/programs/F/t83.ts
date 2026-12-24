const names = { exit: 0, message: 1 };
for (const name in names)
  process.on(name, (told: any) => {
    if (told?.told) console.log("heard", told.told);
    if (told?.told) process.exit(0);
  });
