// teptris#288: run a materialized toml-test view through the wasm probe.
//
//   node wasm/toml-test.js <view-dir> [path/to/teptris.wasm]
//
// <view-dir> is a copy of the toml-test corpus (e.g. produced by the
// upstream runner's `toml-test copy -toml=1.1 DIR`): valid/**/*.toml
// with the expected wire JSON beside each, invalid/**/*.toml. The
// comparison follows the official runner's semantics (same as
// scripts/json_eq.py): floats numerically with nan==nan, datetimes by
// instant, everything else as exact strings. Valid documents additionally
// go through canonical TOML emit and re-parse: the re-parsed value must
// equal the original and the second emit must be byte-identical.
'use strict';
const fs = require('fs');
const path = require('path');

const viewDir = process.argv[2];
if (!viewDir) {
  console.error('usage: node wasm/toml-test.js <view-dir> [teptris.wasm]');
  process.exit(2);
}
const wasmPath = process.argv[3] || path.join(__dirname, 'teptris.wasm');
const inst = new WebAssembly.Instance(new WebAssembly.Module(fs.readFileSync(wasmPath)), {});
const ex = inst.exports;

const enc = new TextEncoder();
const dec = new TextDecoder();
const mem = () => new Uint8Array(ex.memory.buffer);

// One scratch region per call keeps the walk allocation-free in JS.
const inBuf = () => {
  const p = ex.malloc(1 << 20);
  if (!p) throw new Error('malloc(input) failed');
  return p;
};
const outBuf = () => {
  const p = ex.malloc(4 << 20);
  if (!p) throw new Error('malloc(output) failed');
  return p;
};

function callOut(fn, bytes, inP, outP, cap) {
  mem().set(bytes, inP);
  mem()[inP + bytes.length] = 0;
  const n = ex[fn](inP, bytes.length, outP, cap);
  if (n < 0) return { n, out: null };
  return { n, out: dec.decode(mem().subarray(outP, outP + n)) };
}

// --- comparison semantics (mirrors scripts/json_eq.py) ---------------
const DT = /^(\d{4})-(\d{2})-(\d{2})[Tt ](\d{2}):(\d{2}):(\d{2})(?:\.(\d+))?(Z|z|[+-]\d{2}:\d{2})?$/;
const D = /^(\d{4})-(\d{2})-(\d{2})$/;
const T = /^(\d{2}):(\d{2}):(\d{2})(?:\.(\d+))?$/;

function fracDigits(s) {
  if (!s) return 0;
  return Number((s + '000000000').slice(0, 9));
}
function daysFromCivil(y, m, d) {
  y -= m <= 2;
  const era = Math.floor((y >= 0 ? y : y - 399) / 400);
  const yoe = y - era * 400;
  const doy = Math.floor((153 * (m > 2 ? m - 3 : m + 9) + 2) / 5) + d - 1;
  const doe = yoe * 365 + Math.floor(yoe / 4) - Math.floor(yoe / 100) + doy;
  return era * 146097 + doe - 719468;
}
function instant(m) {
  const [y, mo, d, h, mi, s] = m.slice(0, 6).map(Number);
  let secs = daysFromCivil(y, mo, d) * 86400 + h * 3600 + mi * 60 + s;
  const off = m[7];
  if (off && off !== 'Z' && off !== 'z') {
    const sign = off[0] === '+' ? 1 : -1;
    secs -= sign * (Number(off.slice(1, 3)) * 3600 + Number(off.slice(4, 6)) * 60);
  }
  return [secs, fracDigits(m[6])];
}
function parseDt(kind, v) {
  if (kind === 'datetime') {
    const m = DT.exec(v);
    return m ? ['dt', ...instant(m.slice(1))] : null;
  }
  if (kind === 'datetime-local') {
    const m = DT.exec(v);
    if (!m || m[8]) return null;
    const g = m.slice(1);
    return ['dtl', ...g.slice(0, 6), fracDigits(g[6])];
  }
  if (kind === 'date-local') {
    const m = D.exec(v);
    return m ? ['d', ...m.slice(1)] : null;
  }
  if (kind === 'time-local') {
    const m = T.exec(v);
    return m ? ['t', m[1], m[2], m[3], fracDigits(m[4])] : null;
  }
  return null;
}
function leafEq(type, a, b) {
  if (type === 'float') {
    a = String(a).toLowerCase();
    b = String(b).toLowerCase();
    if (a.endsWith('nan') || b.endsWith('nan')) {
      return a.replace(/^[+-]/, '') === b.replace(/^[+-]/, '');
    }
    if (a === b) return true;
    const pa = Number(a), pb = Number(b);
    if (Number.isNaN(pa) || Number.isNaN(pb)) return false;
    return pa === pb;
  }
  if (type === 'datetime' || type === 'datetime-local' ||
      type === 'date-local' || type === 'time-local') {
    const pa = parseDt(type, a), pb = parseDt(type, b);
    return JSON.stringify(pa) === JSON.stringify(pb);
  }
  if (type === 'bool') return String(a).toLowerCase() === String(b).toLowerCase();
  return a === b;
}
function eq(a, b) {
  if (Array.isArray(a) || Array.isArray(b)) {
    if (!Array.isArray(a) || !Array.isArray(b) || a.length !== b.length) return false;
    return a.every((x, i) => eq(x, b[i]));
  }
  if (a && b && typeof a === 'object' && typeof b === 'object') {
    const ka = Object.keys(a), kb = Object.keys(b);
    if (ka.length !== kb.length) return false;
    for (const k of ka) if (!(k in b)) return false;
    if (ka.length === 2 && 'type' in a && 'value' in a) {
      return a.type === b.type && leafEq(a.type, a.value, b.value);
    }
    return ka.every((k) => eq(a[k], b[k]));
  }
  return a === b;
}

function walk(dir, out) {
  for (const ent of fs.readdirSync(dir, { withFileTypes: true })) {
    const p = path.join(dir, ent.name);
    if (ent.isDirectory()) walk(p, out);
    else if (ent.name.endsWith('.toml')) out.push(p);
  }
  return out;
}

const inP = inBuf();
const outP = outBuf();
const CAP = 4 << 20;

let pass = 0, fail = 0;
const failures = [];
const valid = walk(path.join(viewDir, 'valid'), []).sort();
for (const file of valid) {
  const src = fs.readFileSync(file);
  const j1 = callOut('teptris_wasm_to_json', src, inP, outP, CAP);
  if (j1.n < 0) {
    fail++;
    failures.push('valid parse failed: ' + path.relative(viewDir, file) + ' (' + j1.n + ')');
    continue;
  }
  const want = JSON.parse(fs.readFileSync(file.replace(/\.toml$/, '.json'), 'utf8'));
  const got = JSON.parse(j1.out);
  if (!eq(got, want)) {
    fail++;
    failures.push('valid value mismatch: ' + path.relative(viewDir, file));
    continue;
  }
  // Canonical TOML emit -> re-parse -> equal value; emit is idempotent.
  const rt1 = callOut('teptris_wasm_roundtrip', src, inP, outP, CAP);
  if (rt1.n < 0) {
    fail++;
    failures.push('valid roundtrip emit failed: ' + path.relative(viewDir, file));
    continue;
  }
  const rt2 = callOut('teptris_wasm_roundtrip', enc.encode(rt1.out), inP, outP, CAP);
  if (rt2.n < 0 || rt2.out !== rt1.out) {
    fail++;
    failures.push('canonical emit not idempotent: ' + path.relative(viewDir, file));
    continue;
  }
  const j2 = callOut('teptris_wasm_to_json', enc.encode(rt1.out), inP, outP, CAP);
  if (j2.n < 0 || !eq(JSON.parse(j2.out), got)) {
    fail++;
    failures.push('roundtrip changed value: ' + path.relative(viewDir, file));
    continue;
  }
  pass++;
}

const invalid = walk(path.join(viewDir, 'invalid'), []).sort();
for (const file of invalid) {
  const src = fs.readFileSync(file);
  const r = callOut('teptris_wasm_parse_ok', src, inP, outP, CAP);
  if (r.n === 0) {
    fail++;
    failures.push('invalid accepted: ' + path.relative(viewDir, file));
  } else {
    pass++;
  }
}

for (const f of failures.slice(0, 40)) console.log('FAIL ' + f);
if (failures.length > 40) console.log('... ' + (failures.length - 40) + ' more failures');
console.log('wasm toml-test (' + path.basename(viewDir) + '): ' + pass + ' pass, ' + fail +
            ' fail (valid ' + valid.length + ', invalid ' + invalid.length + ')');
process.exit(fail === 0 ? 0 : 1);
