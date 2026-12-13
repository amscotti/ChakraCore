//-------------------------------------------------------------------------------------------------------
// Copyright (c) 2026 ChakraCore Project Contributors. All rights reserved.
// Licensed under the MIT license. See LICENSE.txt file in the project root for full license information.
//-------------------------------------------------------------------------------------------------------
(function () {
  var MN = (typeof WScript !== "undefined" && WScript.monotonicNow)
    ? function () { return WScript.monotonicNow(); } : function () { return Date.now(); };
  var total = 0, totalCs = 0;
  function bench(name, iters, setup, fn) {
    var ctx = setup();
    for (var w = 0; w < 3; w++) fn(ctx);
    var best = Infinity, cs = 0;
    for (var r = 0; r < 5; r++) {
      var t0 = MN();
      for (var i = 0; i < iters; i++) cs = fn(ctx);
      var dt = MN() - t0;
      if (dt < best) best = dt;
    }
    print("OP " + name + " " + best.toFixed(3) + " " + cs);
    total += best; totalCs = (totalCs + cs) | 0;
  }
  function lcg(seed) { var s = seed >>> 0; return function () { s = (s * 1664525 + 1013904223) >>> 0; return s; }; }
  var r = lcg(5150);
  var i;

  // --- Typed arrays ---
  var N = 1 << 20; // 1M elements
  var i32 = new Int32Array(N); for (i = 0; i < N; i++) i32[i] = r() | 0;
  var f64 = new Float64Array(N); for (i = 0; i < N; i++) f64[i] = (r() / 4294967296) * 100;
  var u8 = new Uint8Array(N); for (i = 0; i < N; i++) u8[i] = r() & 0xff;
  var dst = new Int32Array(N);
  bench("ta.set.i32.1m", 60, function () { return i32; }, function (a) { dst.set(a); return dst[123]; });
  bench("ta.copyWithin.i32.1m", 60, function () { return i32; }, function (a) { dst.set(a); dst.copyWithin(10, 0, N - 10); return dst[15]; });
  bench("ta.slice.i32.1m", 60, function () { return i32; }, function (a) { return a.slice().length; });
  bench("ta.subarray", 20000, function () { return i32; }, function (a) { return a.subarray(10, 1000).length; });
  bench("ta.fill.i32.1m", 60, function () { return dst; }, function (a) { a.fill(7); return a[0]; });
  bench("ta.indexOf.i32.absent", 20, function () { return i32; }, function (a) { return a.indexOf(-559038737); });
  bench("ta.includes.i32.absent", 20, function () { return i32; }, function (a) { return a.includes(-559038737); });
  bench("ta.indexOf.u8.absent", 100, function () {
    // Keep the full byte range for the other benchmarks but force two misses here.
    var a = new Uint8Array(N);
    for (var j = 0; j < N; j++) a[j] = u8[j] & 0x7f;
    return a;
  }, function (a) { return a.indexOf(254) + a.lastIndexOf(253); });
  // Typed-array search (raw-scan candidate): match at the very end (worst case), absent, NaN, lastIndexOf.
  var i8 = new Int8Array(N); for (i = 0; i < N; i++) i8[i] = (r() & 0xff) | 0x80;
  var u32 = new Uint32Array(N); for (i = 0; i < N; i++) u32[i] = (r() >>> 1) & 0x3fffffff;
  var f64nan = new Float64Array(N); for (i = 0; i < N; i++) f64nan[i] = (r() / 4294967296) * 100;
  i32[N - 1] = -123456789; f64[N - 1] = 98765.4321; u32[N - 1] = 3000000000; f64nan[N - 1] = NaN;
  bench("ta.indexOf.i32.end", 20, function () { return i32; }, function (a) { return a.indexOf(-123456789); });
  bench("ta.includes.i32.end", 20, function () { return i32; }, function (a) { return a.includes(-123456789); });
  bench("ta.indexOf.i8.absent", 20, function () { return i8; }, function (a) { return a.indexOf(5); });
  bench("ta.indexOf.u32.end", 20, function () { return u32; }, function (a) { return a.indexOf(3000000000); });
  bench("ta.indexOf.f64.end", 20, function () { return f64; }, function (a) { return a.indexOf(98765.4321); });
  bench("ta.includes.f64.nan", 20, function () { return f64nan; }, function (a) { return a.includes(NaN); });
  bench("ta.indexOf.f64.nan", 20, function () { return f64nan; }, function (a) { return a.indexOf(NaN); });
  bench("ta.lastIndexOf.i32.absent", 20, function () { return i32; }, function (a) { return a.lastIndexOf(-559038737 - 1); });
  bench("ta.lastIndexOf.f64.end", 20, function () { return f64; }, function (a) { return a.lastIndexOf(98765.4321); });
  bench("ta.indexOf.str.arg", 40, function () { return i32; }, function (a) { var c = 0; for (var k = 0; k < 20; k++) c += a.indexOf("1"); return c; });
  bench("ta.set.array.100k", 60, function () { return null; }, function () { var a = []; for (var j = 0; j < 100000; j++) a.push(j); dst.set(a); return dst[99999]; });
  bench("ta.set.f64.from.i32.1m", 60, function () { return i32; }, function (a) { f64.set(a); return f64[7]; });
  // Cross-kind copies through the raw element conversion (was: box each element, convert, store).
  // Own PRNG and destination arrays, so every other op keeps its data unchanged.
  var r2 = lcg(4242), u8dst = new Uint8Array(N), i32dst = new Int32Array(N), f32dst = new Float32Array(N), f64dst = new Float64Array(N), f32src = new Float32Array(N);
  for (i = 0; i < N; i++) f32src[i] = (r2() / 4294967296) * 100 - 50;
  bench("ta.set.u8.from.i32.1m", 60, function () { return i32; }, function (a) { u8dst.set(a); return u8dst[7]; });
  bench("ta.set.i32.from.u8.1m", 60, function () { return u8; }, function (a) { i32dst.set(a); return i32dst[7]; });
  bench("ta.set.f32.from.f64.1m", 60, function () { return f64; }, function (a) { f32dst.set(a); return f32dst[7]; });
  bench("ta.set.f64.from.f32.1m", 60, function () { return f32src; }, function (a) { f64dst.set(a); return f64dst[7]; });
  bench("ta.set.i32.from.f64.1m", 60, function () { return f64; }, function (a) { i32dst.set(a); return i32dst[7]; });
  bench("ta.set.offset.10k", 3000, function () { return i32; }, function (a) { dst.set(a.subarray(0, 10000), 500000); return dst[500000]; });
  bench("ta.sort.i32.100k", 4, function () { return i32; }, function (a) { var b = a.slice(0, 100000); b.sort(); return b[0]; });
  bench("ta.sort.f64.100k", 4, function () { return f64; }, function (a) { var b = a.slice(0, 100000); b.sort(); return b[0]; });
  bench("ta.join.u8.100k", 20, function () { return u8; }, function (a) { return a.subarray(0, 100000).join(",").length; });
  bench("ta.from.array.100k", 20, function () { return null; }, function () { var a = []; for (var j = 0; j < 100000; j++) a.push(j); return Int32Array.from(a).length; });
  bench("ta.reduce.f64.1m", 20, function () { return f64; }, function (a) { return a.reduce(function (p, x) { return p + x; }, 0) | 0; });
  bench("ta.map.i32.1m", 10, function () { return i32; }, function (a) { return a.map(function (x) { return x + 1; })[5]; });
  bench("ta.new.zero.1m", 60, function () { return null; }, function () { return new Int32Array(N).length; });
  var rab = new ArrayBuffer(1 << 20, { maxByteLength: 2 << 20 });
  bench("ta.rab.create", 2000, function () { return null; }, function () { return new ArrayBuffer(4096, { maxByteLength: 65536 }).byteLength; });
  bench("ta.ab.create4k", 5000, function () { return null; }, function () { return new ArrayBuffer(4096).byteLength; });

  // --- Map / Set ---
  var keys = new Array(50000); for (i = 0; i < keys.length; i++) keys[i] = "k" + (r() % 1000000);
  var m = new Map(); for (i = 0; i < keys.length; i++) m.set(keys[i], i);
  var s = new Set(keys);
  var intKeys = new Array(50000); for (i = 0; i < intKeys.length; i++) intKeys[i] = r() | 0;
  var mi = new Map(); for (i = 0; i < intKeys.length; i++) mi.set(intKeys[i], i);
  bench("map.set.new.50k", 4, function () { return keys; }, function (k) { var mm = new Map(); for (var i = 0; i < k.length; i++) mm.set(k[i], i); return mm.size; });
  bench("map.get.str.hit", 50, function () { return keys; }, function (k) { var c = 0; for (var i = 0; i < k.length; i++) c += m.get(k[i]); return c | 0; });
  bench("map.get.str.miss", 10, function () { return keys; }, function (k) { var c = 0; for (var i = 0; i < k.length; i++) c += m.get(k[i] + "x") === undefined ? 1 : 0; return c | 0; });
  bench("map.get.int.hit", 50, function () { return intKeys; }, function (k) { var c = 0; for (var i = 0; i < k.length; i++) c += mi.get(k[i]); return c | 0; });
  bench("map.has.int.hit", 50, function () { return intKeys; }, function (k) { var c = 0; for (var i = 0; i < k.length; i++) c += mi.has(k[i]) ? 1 : 0; return c | 0; });
  bench("set.has.str.hit", 50, function () { return keys; }, function (k) { var c = 0; for (var i = 0; i < k.length; i++) c += s.has(k[i]) ? 1 : 0; return c | 0; });
  bench("set.has.str.miss", 10, function () { return keys; }, function (k) { var c = 0; for (var i = 0; i < k.length; i++) c += s.has(k[i] + "x") ? 1 : 0; return c | 0; });
  bench("map.iter.forof", 50, function () { return m; }, function (mm) { var c = 0; mm.forEach(function (v, k) { c += v; }); return c | 0; });
  bench("map.delete.readd", 4, function () { return keys; }, function (k) { var mm = new Map(k.map(function (x, i) { return [x, i]; })); for (var i = 0; i < k.length; i++) mm.delete(k[i]); return mm.size; });
  var objKeys = new Array(20000); for (i = 0; i < objKeys.length; i++) objKeys[i] = { id: i };
  var mo = new Map(); for (i = 0; i < objKeys.length; i++) mo.set(objKeys[i], i);
  bench("map.get.obj.hit", 50, function () { return objKeys; }, function (k) { var c = 0; for (var i = 0; i < k.length; i++) c += mo.get(k[i]); return c | 0; });

  // --- RegExp ---
  var words = ["lorem", "ipsum", "dolor", "sit", "amet", "consectetur", "adipiscing", "elit", "sed", "do", "eiusmod", "tempor", "incididunt", "ut", "labore", "et", "dolore", "magna", "aliqua"];
  var parts = new Array(30000); for (i = 0; i < parts.length; i++) parts[i] = words[r() % words.length] + " ";
  var text = parts.join("");
  bench("re.exec.literal.global", 100, function () { return text; }, function (t) { var re = /dolor/g, c = 0, m; while ((m = re.exec(t)) !== null) c++; return c; });
  bench("re.exec.word.global", 20, function () { return text; }, function (t) { var re = /\w+/g, c = 0; while (re.exec(t) !== null) c++; return c; });
  bench("re.exec.class.global", 20, function () { return text; }, function (t) { var re = /[a-z]{4,}/g, c = 0; while (re.exec(t) !== null) c++; return c; });
  bench("re.test.absent", 200, function () { return text; }, function (t) { return /zzqqx/.test(t) ? 1 : 0; });
  bench("re.test.prefix", 500, function () { return text; }, function (t) { return /^lorem/.test(t) ? 1 : 0; });
  bench("re.match.words", 20, function () { return text; }, function (t) { return t.match(/\w+/g).length; });
  bench("re.replace.global", 20, function () { return text; }, function (t) { return t.replace(/o/g, "0").length; });
  bench("re.split", 50, function () { return text; }, function (t) { return t.split(/[ ,]+/).length; });
  bench("re.search", 200, function () { return text; }, function (t) { return t.search(/aliqua/); });
  var short = "user@example.com 2024-01-15 12:34:56 lorem ipsum dolor sit amet";
  bench("re.short.match", 3000, function () { return short; }, function (t) { return /(\d+)-(\d+)-(\d+)/.exec(t).length; });
  bench("re.new.compile", 20000, function () { return null; }, function () { return new RegExp("a+b*c").source.length; });
  bench("re.exec.cached", 50000, function () { return short; }, function (t) { return /amet/.test(t) ? 1 : 0; });

  // --- Object property access ---
  var protos = []; for (i = 0; i < 8; i++) { protos.push({ a: i, b: "x", c: 1.5, d: { e: 1 }, m: function () { return this.a; } }); }
  var objs = new Array(20000); for (i = 0; i < objs.length; i++) objs[i] = Object.create(protos[i & 7]);
  for (i = 0; i < objs.length; i++) { objs[i].own = i; objs[i]["p" + (i % 100)] = i; }
  bench("obj.read.proto-chain", 100, function () { return objs; }, function (a) { var c = 0; for (var i = 0; i < a.length; i++) c += a[i].c; return c | 0; });
  bench("obj.read.mega.polymorphic", 100, function () { return objs; }, function (a) { var c = 0; for (var i = 0; i < a.length; i++) c += a[i].a; return c | 0; });
  bench("obj.method.call", 100, function () { return objs; }, function (a) { var c = 0; for (var i = 0; i < a.length; i++) c += a[i].m(); return c | 0; });
  bench("obj.write.keyed", 20, function () { return objs; }, function (a) { for (var i = 0; i < a.length; i++) a[i]["p" + (i % 100)] = i + 1; return a[5].own; });
  bench("obj.keys", 200, function () { return objs[3]; }, function (o) { return Object.keys(o).length; });
  bench("obj.hasOwn", 200, function () { return objs; }, function (a) { var c = 0; for (var i = 0; i < 2000; i++) c += Object.prototype.hasOwnProperty.call(a[i], "own") ? 1 : 0; return c; });
  bench("obj.create.empty", 20000, function () { return null; }, function () { return Object.create(null) === null; });
  bench("obj.literal.small", 20000, function () { return null; }, function () { return ({ x: 1, y: 2, z: 3 }).z; });
  bench("obj.json.roundtrip.small", 5000, function () { return null; }, function () { return JSON.parse(JSON.stringify({ a: 1, b: "s", c: [1, 2, 3] })).c[1]; });
  bench("obj.getownpropdesc", 5000, function () { return objs[3]; }, function (o) { return Object.getOwnPropertyDescriptor(o, "own").value; });
  bench("obj.assign", 1000, function () { return objs[3]; }, function (o) { return Object.keys(Object.assign({}, o, { q: 1 })).length; });
  bench("obj.defineprop", 400, function () { return null; }, function () { var o = {}; for (var i = 0; i < 100; i++) Object.defineProperty(o, "p" + i, { value: i, writable: true, enumerable: true, configurable: true }); return o.p99; });

  // --- Function call / exceptions / misc ---
  function f0() { return 1; }
  function f3(a, b, c) { return a + b + c; }
  function thrower() { throw new Error("x"); }
  function Custom(msg) { this.message = msg; } Custom.prototype = Object.create(Error.prototype);
  bench("fn.call.noargs.1e6", 20, function () { return null; }, function () { var c = 0; for (var i = 0; i < 1000000; i++) c += f0(); return c; });
  bench("fn.call.3args.1e6", 5, function () { return null; }, function () { var c = 0; for (var i = 0; i < 1000000; i++) c += f3(i, 1, 2); return c | 0; });
  bench("fn.apply.array.100k", 10, function () { return [1, 2, 3]; }, function (a) { var c = 0; for (var i = 0; i < 100000; i++) c += f3.apply(null, a); return c | 0; });
  bench("fn.reflect.apply.100k", 10, function () { return [1, 2, 3]; }, function (a) { var c = 0; for (var i = 0; i < 100000; i++) c += Reflect.apply(f3, null, a); return c | 0; });
  bench("fn.bind.call.1e6", 5, function () { return null; }, function () { var g = f3.bind(null, 1, 2), c = 0; for (var i = 0; i < 1000000; i++) c += g(3); return c | 0; });
  bench("err.throw.catch.Error.100k", 3, function () { return null; }, function () { var c = 0; for (var i = 0; i < 100000; i++) { try { thrower(); } catch (e) { c += e.message.length; } } return c | 0; });
  bench("err.throw.catch.plain.100k", 3, function () { return null; }, function () { var c = 0; for (var i = 0; i < 100000; i++) { try { throw 1; } catch (e) { c += e; } } return c | 0; });
  bench("err.new.Error.100k", 6, function () { return null; }, function () { var c = 0; for (var i = 0; i < 100000; i++) { c += new Error("m").message.length; } return c | 0; });
  bench("err.new.Error.stack.10k", 4, function () { return null; }, function () { var c = 0; for (var i = 0; i < 10000; i++) { c += new Error("m").stack.length; } return c | 0; });
  bench("err.instanceof.100k", 4, function () { return new Custom("a"); }, function (e) { var c = 0; for (var i = 0; i < 100000; i++) c += (e instanceof Custom) ? 1 : 0; return c | 0; });
  bench("err.try.finally.ok.1e6", 4, function () { return null; }, function () { var c = 0; for (var i = 0; i < 1000000; i++) { try { c += i; } finally { } } return c | 0; });
  var date = new Date(2024, 0, 15, 12, 34, 56);
  bench("date.toString", 5000, function () { return date; }, function (d) { return d.toString().length; });
  bench("date.getTime", 20000, function () { return date; }, function (d) { return d.getTime() | 0; });
  bench("date.new.now", 10000, function () { return null; }, function () { return new Date().getTime() > 0 ? 1 : 0; });
  bench("date.get LDL", 10000, function () { return date; }, function (d) { return d.getFullYear() + d.getMonth() + d.getDate() + d.getHours(); });
  bench("date.iso.parse", 5000, function () { return null; }, function () { return new Date("2024-01-15T12:34:56.789Z").getTime() | 0; });
  bench("promise.resolve.chain", 20, function () { return null; }, function () { var p = Promise.resolve(0); for (var i = 0; i < 1000; i++) p = p.then(function (v) { return v + 1; }); return 1; });
  bench("closure.alloc.1e6", 5, function () { return null; }, function () { var c = 0; for (var i = 0; i < 1000000; i++) { var f = function () { return i; }; c += f(); } return c | 0; });
  bench("str.tag.template", 10000, function () { return null; }, function () { var a = 1, b = 2, c = 0; for (var i = 0; i < 100; i++) c += `x${a}y${b}z`.length; return c; });
  bench("typeof.mixed.1e6", 5, function () { return [1, "a", {}, null, undefined, true, function () { }]; }, function (a) { var c = 0; for (var i = 0; i < 1000000; i++) c += typeof a[i & 7] === "string" ? 1 : 0; return c; });
  bench("tostring.mixed.100k", 30, function () { return [1, "a", {}, null, undefined, true, 1.5, 1e21]; }, function (a) { var c = 0; for (var i = 0; i < 100000; i++) c += String(a[i & 7]).length; return c; });
  bench("argspread.call.100k", 10, function () { return [1, 2, 3]; }, function (a) { var c = 0; for (var i = 0; i < 100000; i++) c += f3.apply(null, a); return c | 0; });
  bench("eval.global.small", 1000, function () { return null; }, function () { return eval("1 + 1"); });
  bench("new.Function.small", 2000, function () { return null; }, function () { return new Function("a", "b", "return a + b")(1, 2); });

  // Array-source copies with the JS array built in setup, so only the builtin is timed
  // (ta.set.array.100k and ta.from.array.100k above also time building the array).
  var jsdst = new Int32Array(100000);
  function jsArrayOf100k() { var a = []; for (var j = 0; j < 100000; j++) a.push(j); return a; }
  bench("ta.set.jsarray.only.100k", 60, jsArrayOf100k, function (a) { jsdst.set(a); return jsdst[99999]; });
  bench("ta.from.jsarray.only.100k", 20, jsArrayOf100k, function (a) { return Int32Array.from(a).length; });
  bench("arr.from.jsarray.only.100k", 60, jsArrayOf100k, function (a) { return Array.from(a).length; });
  print("### TIME: " + total.toFixed(2) + " ms (checksum=" + totalCs + ")");
})();
