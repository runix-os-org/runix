console.log(1e-7, Array.of(7));
// errors and edge cases
try { undefinedFn(); } catch (e) { console.log(e.message, e instanceof ReferenceError, e instanceof Error); }
try { const z = 1; z = 2; } catch (e) { console.log(e.message); }
try { JSON.parse("{bad"); } catch (e) { console.log(e.name, e.message); }
function deep(n) { return n ? deep(n - 1) + 1 : 0; } console.log(deep(5000));
try { (function f() { f(); })(); } catch (e) { console.log("stack", e.name); }
class MyErr extends Error { constructor(m) { super(m); this.name = "MyErr"; } }
try { throw new MyErr("custom"); } catch (e) { console.log(e.name, e.message, e instanceof MyErr, e instanceof Error, String(e)); }
const big = []; for (let i = 0; i < 200000; i++) big.push({i, s: "x" + i}); console.log(big.length, big[199999].s);
let str = ""; for (let i = 0; i < 20000; i++) str += "ab"; console.log(str.length);
const mm = {}; for (let i = 0; i < 5000; i++) mm["k" + i] = i; console.log(Object.keys(mm).length, mm.k4999);
console.log([1,2,3].map(String), ["1","2","3"].map(Number), ["a","b"].map((x, i) => x + i));
console.log(Object.getPrototypeOf([]) === Array.prototype, [].constructor === Array, (5).constructor.name);
const bound = function() { return this.v; }.bind({v: 9}); console.log(bound());
console.log((function() { return typeof this; })(), (() => typeof this)());
var hoisted = hf(); function hf() { return "hoisted"; } console.log(hoisted);
console.log(void 0, (1, 2), !!"", +"", -"3", ~5, 5 >>> 1, -5 >> 1, 1 << 31);
const tag = (s, ...v) => s.raw.join("|") + v.join(","); console.log(tag`a${1}b${2}c`);
let x1 = 5; x1 += 2; x1 *= 3; x1 **= 2; x1 ||= 0; let n1 = null; n1 ??= "dflt"; console.log(x1, n1);
console.log([1, 2, 3].some(x => x > 2), [1, 2, 3].every(x => x > 0), [[1, 2], [3]].flatMap(x => x));
console.log("%c styled", "color:red");
console.log(new Error("e").stack !== undefined, Object.prototype.toString.call([]), Object.prototype.toString.call(null));
async function af() { throw new Error("async boom"); }
af().catch(e => console.log("caught async", e.message));
Promise.reject(1).then(() => {}, r => console.log("rej", r));
Promise.race([new Promise(r => setTimeout(() => r("slow"), 50)), new Promise(r => setTimeout(() => r("fast"), 5))]).then(v => console.log("race", v));
setTimeout(() => console.log("timeout last"), 20);
const iv = setInterval(() => { console.log("tick"); clearInterval(iv); }, 5);
