// teptris#288: node smoke for the freestanding wasm build.
//
//   node wasm/run.js [path/to/teptris.wasm]
//
// Loads the wasm module (no imports: the shim is self-contained) and
// drives the probe exports through parse -> canonical emit -> re-parse,
// the toml-test wire JSON face, and the error path. __stack_pointer is
// left at its linker initial value (top of the stack-first region,
// [0, stack-size)); see wasm/README.md trap 3.
'use strict';
const fs = require('fs');
const path = require('path');

const wasmPath = process.argv[2] || path.join(__dirname, 'teptris.wasm');
const inst = new WebAssembly.Instance(new WebAssembly.Module(fs.readFileSync(wasmPath)), {});
const ex = inst.exports;
// Trap 3: the stack region is stack-first ([0, stack-size)); wasm-ld
// already initializes __stack_pointer to its top (== the data start).
// Do NOT point it at __heap_base: that grows the stack down through
// the data segment and the allocator's own globals.

const enc = new TextEncoder();
const dec = new TextDecoder();
const mem = () => new Uint8Array(ex.memory.buffer);

function readC(ptr, bound) {
  const v = mem();
  let e = ptr;
  while (e - ptr < (bound || 65536) && v[e] !== 0) e++;
  return dec.decode(v.subarray(ptr, e));
}

function callOut(fn, input, cap) {
  cap = cap || 1 << 20;
  const b = enc.encode(input);
  const p = ex.malloc(b.length + 1);
  mem().set(b, p);
  mem()[p + b.length] = 0;
  const op = ex.malloc(cap);
  const n = ex[fn](p, b.length, op, cap);
  let out = null;
  if (n >= 0) out = dec.decode(mem().subarray(op, op + n));
  ex.free(op);
  ex.free(p);
  return { n, out };
}

let pass = 0;
let fail = 0;
function check(name, cond, detail) {
  if (cond) {
    pass++;
  } else {
    fail++;
    console.log('FAIL ' + name + (detail !== undefined ? ': ' + detail : ''));
  }
}

// --- version ---------------------------------------------------------
const version = readC(ex.teptris_wasm_version());
check('version', /^\d+\.\d+\.\d+$/.test(version), version);
console.log('teptris wasm engine version ' + version);

// --- parse -> canonical TOML -> re-parse -----------------------------
const sample = [
  'title = "TOML Example"',
  '',
  '[owner]',
  'name = "Tom Preston-Werner"',
  'dob = 1979-05-27T07:32:00-08:00',
  '',
  '[database]',
  'ports = [ 8000, 8001, 8002 ]',
  'enabled = true',
  'temp_targets = { cpu = 79.5, case = 72.0 }',
  '',
  '[servers.alpha]',
  'ip = "10.0.0.1"',
  '',
].join('\n');
const rt1 = callOut('teptris_wasm_roundtrip', sample);
check('roundtrip ok', rt1.n >= 0, rt1.n);
if (rt1.n >= 0) {
  const rt2 = callOut('teptris_wasm_roundtrip', rt1.out);
  check('emit idempotent', rt2.n >= 0 && rt2.out === rt1.out, rt2.out);
  const j1 = callOut('teptris_wasm_to_json', sample);
  const j2 = callOut('teptris_wasm_to_json', rt1.out);
  check('roundtrip preserves toml-test wire value', j1.n >= 0 && j2.n >= 0 && j1.out === j2.out);
}

// --- toml-test wire JSON ---------------------------------------------
const simple = 'a = 1\nb = 1.5\nc = true\nd = "x"\ne = [1, 2]\n[t]\nk = "v"\n';
const j = callOut('teptris_wasm_to_json', simple);
check('to_json ok', j.n >= 0, j.n);
if (j.n >= 0) {
  const o = JSON.parse(j.out);
  check('wire integer', o.a && o.a.type === 'integer' && o.a.value === '1', j.out);
  check('wire float', o.b && o.b.type === 'float' && o.b.value === '1.5');
  check('wire bool', o.c && o.c.type === 'bool' && o.c.value === 'true');
  check('wire string', o.d && o.d.type === 'string' && o.d.value === 'x');
  check('wire array', Array.isArray(o.e) && o.e.length === 2 && o.e[1].value === '2');
  check('wire table', o.t && o.t.k && o.t.k.value === 'v');
}

// --- numeric edge cases ----------------------------------------------
const nums = [
  'max = 9223372036854775807',
  'min = -9223372036854775808',
  'pi = 3.141592653589793',
  'big = 1e15',
  'tiny = 5e-324',
  'negzero = -0.0',
  'nin = -inf',
  'pin = +inf',
  'nanv = nan',
  'hex = 0xdead_beef',
  'oct = 0o755',
  'bin = 0b11010110',
  '',
].join('\n');
const nr = callOut('teptris_wasm_roundtrip', nums);
check('numeric roundtrip ok', nr.n >= 0, nr.n);
if (nr.n >= 0) {
  check('numeric spellings', nr.out.includes('9223372036854775807') &&
        nr.out.includes('-9223372036854775808') &&
        nr.out.includes('3.141592653589793') &&
        nr.out.includes('5e-324') && nr.out.includes('-0.0') &&
        nr.out.includes('-inf') && nr.out.includes('inf') &&
        nr.out.includes('nan'), nr.out);
  const nj = callOut('teptris_wasm_to_json', nr.out);
  check('numeric wire', nj.n >= 0 && JSON.parse(nj.out).hex.value === '3735928559', nj.out);
}

// --- strings, escapes, unicode, datetimes ----------------------------
const strs = [
  'esc = "line\\nbreak \\t tab \\u00e9 \\U0001F600"',
  'lit = \'C:\\Users\\nodejs\\templates\'',
  'multi = """',
  'roses are red',
  'violets are blue"""',
  'dt = 1979-05-27T00:32:00.999999Z',
  'd = 1979-05-27',
  'tm = 07:32:00.5',
  '',
].join('\n');
const sr = callOut('teptris_wasm_roundtrip', strs);
check('string/datetime roundtrip ok', sr.n >= 0, sr.n);
if (sr.n >= 0) {
  const sj = callOut('teptris_wasm_to_json', strs);
  check('string/datetime wire', sj.n >= 0 && JSON.parse(sj.out).esc.value.includes('\u00e9') &&
        JSON.parse(sj.out).dt.value === '1979-05-27T00:32:00.999999Z', sj.out);
}

// --- errors ----------------------------------------------------------
const bad = callOut('teptris_wasm_error', 'a = \n');
check('invalid rejected', bad.n > 0 && /\d+:\d+: /.test(bad.out || ''), bad.out);
check('parse_ok reports error', callOut('teptris_wasm_roundtrip', 'a = ').n < 0);
const dup = callOut('teptris_wasm_error', 'a = 1\na = 2\n');
check('duplicate key rejected', dup.n > 0 && (dup.out || '').includes('duplicate'), dup.out);

console.log('wasm probe: ' + pass + ' pass, ' + fail + ' fail');
if (fail > 0) process.exit(1);
