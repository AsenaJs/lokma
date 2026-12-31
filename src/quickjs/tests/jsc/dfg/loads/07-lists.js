const a=[];for(let i=0;i<256;i++)a.push(i*7&255);function f(n){let s=0;for(let k=0;k<n;k++)for(let i=0;i<a.length;i++){s=(s+a[i])|0;a[i]=(a[i]+k)&255}return s}
let r=0;for(let q=0;q<TURNS;q++)r=(r+f(4))|0;
globalThis.out=String(r);
