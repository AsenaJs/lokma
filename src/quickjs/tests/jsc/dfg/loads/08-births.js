function V(x,y){this.x=x;this.y=y}function f(n){let v=new V(0,1);for(let i=0;i<n;i++)v=new V(v.y,(v.x+i)&1023);return v.x+v.y}
let r=0;for(let q=0;q<TURNS;q++)r=(r+f(1000))|0;
globalThis.out=String(r);
