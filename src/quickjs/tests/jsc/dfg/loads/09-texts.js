const t='the quick brown fox jumps over the lazy dog 0123456789';function f(n){let h=0;for(let k=0;k<n;k++)for(let i=0;i<t.length;i++)h=(h*33+t.charCodeAt(i))|0;return h}
let r=0;for(let q=0;q<TURNS;q++)r=(r+f(20))|0;
globalThis.out=String(r);
