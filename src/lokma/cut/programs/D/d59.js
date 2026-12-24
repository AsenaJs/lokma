const out = [];
const T = (name, f) => { try { out.push(name + " " + JSON.stringify(f())); } catch (e) { out.push(name + " !" + e.name + " " + e.message); } };
T("sentence", () => [...new Intl.Segmenter("en", { granularity: "sentence" }).segment("Hi there. How are you? Fine.")].map(s => s.segment));
T("locale", () => { const l = new Intl.Locale("en-US"); return [l.language, l.region, l.baseName, l.maximize().toString(), l.minimize().toString()]; });
T("week", () => new Intl.Locale("en-US").getWeekInfo());
T("text", () => new Intl.Locale("en-US").getTextInfo());
T("hc", () => new Intl.Locale("en-US").getHourCycles());
console.log(out.join("\n"));
