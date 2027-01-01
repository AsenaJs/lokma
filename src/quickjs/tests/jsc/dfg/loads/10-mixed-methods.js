class A{v(){return 1}}class B extends A{v(){return 2}}class C extends A{v(){return 3}}const l=[new A,new B,new C,new B];function f(n){let s=0;for(let i=0;i<n;i++)s=(s+l[i&3].v())|0;return s}
let r=0;for(let q=0;q<TURNS;q++)r=(r+f(1000))|0;
globalThis.out=String(r);
