function deep(n) { return n ? deep(n - 1) + 1 : 0; }
for (const n of [1000, 2000, 4000, 8000, 16000]) { try { deep(n); console.log("ok", n); } catch (e) { console.log("fail", n); } }
