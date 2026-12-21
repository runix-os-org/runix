function deep(n) { return n ? deep(n - 1) + 1 : 0; }
try { deep(100000); } catch (e) { console.log("fail", e.message); }
