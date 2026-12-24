const out = [];
const T = (name, f) => { try { out.push(name + " " + JSON.stringify(f())); } catch (e) { out.push(name + " !" + e.name + " " + e.message); } };
T("canon", () => Intl.getCanonicalLocales("en-us"));
T("bad", () => (1.5).toLocaleString("en_US"));
T("bad2", () => new Date(0).toLocaleDateString("english-language-long-bad"));
T("cmp", () => "a".localeCompare("b", "en_US"));
console.log(out.join("\n"));
