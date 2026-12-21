try { (function f() { f(); })(); } catch (e) { console.log("stack", e.name); }
console.log("A");
