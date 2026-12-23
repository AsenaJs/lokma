/** 90,720 calls around the size up to which a frame is small: 0 to 18 parameters, 1 to 14 variables, ten bodies, twelve ways to call. The checksum is that of the stock Bun. */
let sum = 0, count = 0; const mix = s => { for (let i = 0; i < s.length; i++) sum = (sum * 31 + s.charCodeAt(i)) | 0; count++; };
const bodies = ["", "try { null.x } catch (e) { r += 'c' }", "try { boom() } catch (e) { r += e } finally { r += 'f' }", "k = () => ++L; k();", "for (let i = 0; i < 2; i++) { fs.push(() => i + L); try { if (i) throw i } catch (e) { r += e + fs[i]() } }", "P = 7; r += arguments.length + String(arguments[0]);", "r += typeof this + (this && this.id);", "const [a = 1, ...z] = [L, 2, 3]; r += a + z.join('');", "r += [3, 1, 2].sort((x, y) => x - y + (L ? 0 : 0)).join('');", "label: for (const x of [1, 2, 3]) { for (;;) { try { if (x > 1) continue label; break } finally { r += x } } }"];
const boom = () => { throw "b"; };
for (let params = 0; params <= 18; params++) for (let locals = 1; locals <= 14; locals += params > 4 ? 4 : 1) for (let b = 0; b < bodies.length; b++) for (const strict of ["", "'use strict';"]) {
  const p = Array.from({ length: params }, (_, i) => "p" + i), l = Array.from({ length: locals }, (_, i) => "l" + i);
  const f = new Function("boom", strict + "return function f(" + p.join() + ") { let k, r = ''; const fs = []; let " + l.map((n, i) => n + " = " + (params ? "p" + (i % params) : i)).join() + ";" + bodies[b].replaceAll("L", "l" + (locals - 1)).replaceAll("P", params ? "p0" : "l0") + " return r + " + [...p, ...l].join(" + '.' + ") + "; }")(boom);
  const o = { id: 5, f, get g() { return f; } }, near = [() => f(), () => f(1), () => f(1, 2), () => f(1, 2, 3), () => f(1, 2, 3, 4, 5, 6, 7, 8), () => f(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20), () => o.f(1), () => o.g(2, 3), () => f.call("s", 1), () => f.apply(null, [4, 5]), () => [6, 7].map(f).join(), () => new f(1) instanceof f];
  for (const n of near) for (let i = 0; i < 3; i++) { let v; try { v = String(n()); } catch (e) { v = "!" + e; } mix(v); }
}
const right = count === 90720 && sum === -757506672;
console.log(right ? "every size is right" : `${count} calls, checksum ${sum} instead of -757506672`);
