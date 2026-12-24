const o = Object.assign({}, { l: "fi" }); console.log(new Intl.Locale(o.l).maximize().toString(), (1234.5).toLocaleString(new Intl.Locale(o.l)));
