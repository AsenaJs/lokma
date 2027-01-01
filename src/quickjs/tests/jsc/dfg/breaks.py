"""breaks.py <engine> <folder> [part of a name]: each thing that code of the DFG may rely on is broken at a chosen moment: in front of a phase of the compile (BREAKAT=n), when the code is ready and not installed,
in the middle of a run of the installed code, between two runs, and never by the hook. In every case the program has to see the old answer before the change and the new one behind it, as the interpreter does.
What is compared: the answers in their order without repetition, and whether a run that began before the change ended with the new world."""
import os, re, subprocess, sys
from pathlib import Path

engine, out, only = str(Path(sys.argv[1]).resolve()), Path(sys.argv[2]).resolve(), sys.argv[3] if len(sys.argv) > 3 else ""
out.mkdir(parents=True, exist_ok=True)
"""name, what stands in front, the body of f as an expression of x, the change, the argument."""
THINGS = [
    ("method of a prototype", "class A{m(){return 1}} let o=new A;", "x.m()", "A.prototype.m=function(){return 2}", "o"),
    ("own field hides the prototype's", "class A{} A.prototype.v=1; let o=new A;", "x.v", "o.v=2", "o"),
    ("value on a prototype", "class A{} A.prototype.v=1; let o=new A;", "x.v+1", "A.prototype.v=5", "o"),
    ("value on a prototype gone", "class A{} A.prototype.v=1; let o=new A;", "x.v", "delete A.prototype.v", "o"),
    ("a missing name appears on Object.prototype", "let o={a:1};", "x.zz", "Object.prototype.zz=7", "o"),
    ("a getter comes in", "class A{} A.prototype.v=1; let o=new A;", "x.v", "Object.defineProperty(A.prototype,'v',{get(){return 9},configurable:true})", "o"),
    ("a getter is another", "class A{get v(){return 1}} let o=new A;", "x.v", "Object.defineProperty(A.prototype,'v',{get(){return 9}})", "o"),
    ("another prototype", "class A{m(){return 1}} class B{m(){return 2}} let o=new A;", "x.m()", "Object.setPrototypeOf(o,B.prototype)", "o"),
    ("the prototype's prototype", "class A{m(){return 1}} class C extends A{} let o=new C;", "x.m()", "Object.setPrototypeOf(C.prototype,{m(){return 4}})", "o"),
    ("a global let", "let G=1;", "G+x", "G=100", "1"),
    ("a global let of another kind", "let G=1;", "G+x", "G='s'", "1"),
    ("a global var", "var V=1;", "V+x", "V=2.5", "1"),
    ("a global function", "function h(){return 1}", "h()", "h=function(){return 'two'}", "1"),
    ("a global function gone", "globalThis.q1=function(){return 1};", "typeof q1", "delete globalThis.q1", "1"),
    ("a variable of a closure", "let [read,write]=(()=>{let k=1;return [()=>k,v=>{k=v}]})();", "read()", "write(3)", "1"),
    ("a constant object's field", "const C={k:1};", "C.k", "C.k=2", "1"),
    ("a constant object's field of another kind", "const C={k:1};", "C.k", "C.k={toString(){return 'o'}}", "1"),
    ("a constant object's shape", "const C={k:1};", "C.k", "delete C.k;C.z=1;C.k=8", "1"),
    ("Math.abs", "", "Math.abs(x)", "Math.abs=function(){return 'none'}", "-4"),
    ("a method of texts", "", "x.charCodeAt(0)", "String.prototype.charCodeAt=function(){return 'none'}", "'abc'"),
    ("a method of lists", "let l=[1,2];", "x.indexOf(2)", "Array.prototype.indexOf=function(){return 'none'}", "l"),
    ("a hole", "let l=[1,,3];", "x[1]", "Array.prototype[1]='in'", "l"),
    ("behind the end of a list", "let l=[1,2,3];", "x[5]", "Array.prototype[5]='in'", "l"),
    ("a hole and Object.prototype", "let l=[1.5,,3];", "x[1]", "Object.prototype[1]='in'", "l"),
    ("the iterator of lists", "let l=[1,2];", "[...x].length", "Array.prototype[Symbol.iterator]=function*(){yield 1}", "l"),
    ("the iterator's next", "let l=[1,2];", "[...x].length", "Object.getPrototypeOf([][Symbol.iterator]()).next=function(){return {done:true}}", "l"),
    ("for of", "let l=[1,2];", "(()=>{let s=0;for(const y of x)s+=y;return s})()", "Array.prototype[Symbol.iterator]=function*(){yield 40}", "l"),
    ("a list of doubles", "let l=[1,2,3];", "x[0]+x[1]", "l[0]=0.5", "l"),
    ("a list of anything", "let l=[1,2,3];", "x[0]+x[1]", "l[0]='t'", "l"),
    ("a list with a slow index", "let l=[1,2,3];", "x[1]", "Object.defineProperty(l,1,{get(){return 'slow'}})", "l"),
    ("the length of a list", "let l=[1,2,3];", "x.length", "l.length=1", "l"),
    ("a frozen object", "let o={a:1};let n=0;", "(x.a=++n,x.a)>1", "Object.freeze(o);n=-9", "o"),
    ("instanceof", "class A{} let o=new A;", "x instanceof A", "Object.setPrototypeOf(o,null)", "o"),
    ("instanceof by hasInstance", "class A{} let o=new A;", "x instanceof A", "Object.defineProperty(A,Symbol.hasInstance,{value(){return false}})", "o"),
    ("the prototype of a constructor", "function A(){} let P=A.prototype;", "Object.getPrototypeOf(new A)===P", "A.prototype={}", "1"),
    ("what a constructor makes", "function A(){this.a=1}", "new A().z", "A.prototype.z=6", "1"),
    ("valueOf of a prototype", "class A{valueOf(){return 1}} let o=new A;", "x+1", "A.prototype.valueOf=function(){return 'v'}", "o"),
    ("in", "class A{} let o=new A;", "'w' in x", "A.prototype.w=1", "o"),
    ("a merged function's own constant", "const D={k(){return 1}};function g(){return D.k()}", "g()+g()", "D.k=function(){return 'x'}", "1"),
    ("the callee of a closure", "let cb=function(a){return a+1};", "cb(x)", "cb=function(a){return a+'!'}", "1"),
    ("a view is taken away", "let u=new Uint8Array(8);u[0]=3;", "x[0]", "structuredCloneIsMissing=u.buffer.transfer()", "u"),
    ("arguments", "", "(function(){return arguments[Symbol.iterator]===Array.prototype.values})(x)", "Array.prototype.values=function(){}", "1"),
    ("a text's toString", "", "`${x}`", "Number.prototype.toString=function(){return 'n'}", "5"),
    ("toString of an object", "let o={};", "''+x", "Object.prototype.toString=function(){return 'mine'}", "o"),
    ("a private field", "class A{#p=1;static r(o){return o.#p}static w(o){o.#p='pp'}} let o=new A;", "A.r(x)", "A.w(o)", "o"),
    ("super", "class A{m(){return 1}} class B extends A{m(){return super.m()}} let o=new B;", "x.m()", "A.prototype.m=function(){return 'up'}", "o"),
    ("undefined on the scope chain", "var late;", "typeof late", "late=1", "1"),
]
SHAPES = {
    "outside": "function f(x){return %(body)s}",
    "loop": "function f(x){let r;for(let k=0;k<12;k++)r=%(body)s;return r}",
    "inside": "function f(x,cb){let a=%(body)s;if(cb)cb();return a+'>'+(%(body)s)}",
}


def program(thing, shape, turns):
    name, front, body, change, argument = thing
    call = "f(%s,i==%d?beforeInstall:null)" % (argument, turns - 8) if shape == "inside" else f"f({argument})"
    late = "" if shape == "inside" else f"if(i=={turns - 8})beforeInstall();"
    return (f"{front}var done=false;function beforeInstall(){{if(done)return;done=true;{change}}}" + SHAPES[shape] % {"body": body}
            + f";let seen=[];for(let i=0;i<{turns};i++){{{late}let v;try{{v=String({call})}}catch(e){{v=e.name}}if(seen[seen.length-1]!==v)seen.push(v)}}seen.join(' | ')").replace("\n", " ")


def run(list_, name, more):
    env = {k: v for k, v in os.environ.items() if k not in ("BASELINE", "DFG", "BREAKAT", "DFGNOTES")} | {"ASAN_OPTIONS": "detect_stack_use_after_return=0:symbolize=0:detect_leaks=0", "LIMIT_SECONDS": "100"} | more
    done = subprocess.run(["limited", "run", engine, "batch", "whole", str(list_)], capture_output=True, text=True, errors="replace", env=env)
    rows = [l.split("\t", 2) for l in done.stdout.split("\n")]
    return {int(r[0]): r[2] for r in rows if len(r) == 3 and r[0].isdigit()}


chosen = [(t, s) for t in THINGS if only in t[0] for s in SHAPES]
list_ = out / "list"
list_.write_text("".join(f"{program(t, s, 60)}\n" for t, s in chosen))
want = run(list_, "interpreter", {})
for i, (t, s) in enumerate(chosen, 1):
    if s != "inside" and " | " not in want.get(i, ""):
        print(f"THE CHANGE IS NOT SEEN: {t[0]}, {s}: {want.get(i)!r}"[:160])
moments = os.environ.get("MOMENTS", "never 1 4 8 12 16 20 install").split()
wrong = ran = broken = 0
empty = []
for at in moments:
    notes = out / f"notes.{at}"
    notes.unlink(missing_ok=True)
    got = run(list_, at, {"BASELINE": "0", "DFG": os.environ.get("AT", "100"), "DFGNOTES": str(notes)} | ({} if at == "never" else {"BREAKAT": at}))
    for i, (t, s) in enumerate(chosen, 1):
        ran += 1
        a, b = want.get(i), got.get(i)
        """With the hook the change comes at the compile, so a run that would have seen both worlds sees only one of them, and at the lowest threshold the change comes in the first run. The new world is what is left at the end. How often the frozen object is written depends on the moment."""
        same = a is not None and a == b if at == "never" else b is not None and (b == a or b == a.split(" | ")[-1] or t[0] == "a frozen object" or (s == "inside" and b.split(" | ")[-1] == a.split(" | ")[-1] and all(p in a or p == a.split(" | ")[-1] for p in b.split(" | "))))
        if not same:
            wrong += 1
            print(f"WRONG {at}, {t[0]}, {s}: {b!r}, right is {a!r}"[:230])
    results = [l.split("\t")[0] for l in notes.read_text().split("\n") if l] if notes.exists() else []
    if results.count('successful') < len(chosen) // 2:
        empty.append(at)
    broken += results.count("invalidated")
    print(f"{at}: {results.count('successful')} compiles whole, {results.count('invalidated')} invalidated before they were installed, {len(results)} in all")
print(f"{ran} runs, {wrong} wrong, {broken} plans thrown away")
if empty:
    print('TOO FEW COMPILES, that proves nothing:', *empty)
sys.exit(bool(wrong or empty))
