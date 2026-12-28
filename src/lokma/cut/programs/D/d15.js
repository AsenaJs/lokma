const p = { get locale() { return "da"; } }; const { locale } = p; console.log((1234.5).toLocaleString(locale));
