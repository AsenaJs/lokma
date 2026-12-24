const l = String(process.argv[2] || "ru"); console.log(new Intl.DateTimeFormat(l, { month: "long" }).format(0), "I".toLocaleLowerCase("tr"));
