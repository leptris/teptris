// diff-smol-toml — TOML 1.1 differential oracle driver (issue #277).
//
// Reads newline-separated file paths on stdin; for each path prints one
// JSON line in teptris's typed-JSON shape (see diff_toml_rs/src/main.rs
// for the shape). smol-toml is driven in its TOML 1.1.0 configuration:
//
//   useLegacyDate: false  -> Temporal values (nanosecond precision,
//                            strict calendar validation and strict
//                            datetime grammar; the legacy TomlDate path
//                            is millisecond-only and accepts 2020-02-30)
//   integersAsBigInt: true -> exact 64-bit integers (plain JS numbers
//                            are doubles: 1 and 1.0 would collapse, and
//                            ints beyond 2^53 would round)
//
// Temporal is only exposed by Node with --harmony-temporal (Node 24),
// so the driver exits 2 with a message when it is absent.
import { readFileSync, writeSync } from 'node:fs'
import { parse } from 'smol-toml'

const T = globalThis.Temporal
if (typeof T !== 'object' || typeof T.ZonedDateTime !== 'function') {
  console.error(
    'diff-smol-toml: the Temporal API is required; run with ' +
      'node --harmony-temporal (Node >= 24)')
  process.exit(2)
}

const pad = (n, w) => String(n).padStart(w, '0')
const pad2 = (n) => pad(n, 2)
const pad4 = (n) => pad(n, 4)

// sub-second fraction from Temporal's ms/us/ns fields, trailing zeros
// trimmed (teptris emit_dt spelling)
function frac(ms, us, ns) {
  const total = ms * 1_000_000 + us * 1_000 + ns
  if (total === 0) return ''
  return '.' + pad(total, 9).replace(/0+$/, '')
}

function fmtZoned(v) {
  const date = `${pad4(v.year)}-${pad2(v.month)}-${pad2(v.day)}`
  const time = `${pad2(v.hour)}:${pad2(v.minute)}:${pad2(v.second)}` +
    frac(v.millisecond, v.microsecond, v.nanosecond)
  // v.offset is "+00:00" for UTC inputs; the Python comparator maps a
  // zero offset to "Z" (teptris's spelling)
  return `${date}T${time}${v.offset}`
}

function fmtPlainDateTime(v) {
  const date = `${pad4(v.year)}-${pad2(v.month)}-${pad2(v.day)}`
  const time = `${pad2(v.hour)}:${pad2(v.minute)}:${pad2(v.second)}` +
    frac(v.millisecond, v.microsecond, v.nanosecond)
  return `${date}T${time}`
}

function fmtPlainDate(v) {
  return `${pad4(v.year)}-${pad2(v.month)}-${pad2(v.day)}`
}

function fmtPlainTime(v) {
  return `${pad2(v.hour)}:${pad2(v.minute)}:${pad2(v.second)}` +
    frac(v.millisecond, v.microsecond, v.nanosecond)
}

function floatValue(n) {
  if (Number.isNaN(n)) return 'nan'
  if (n === Infinity) return 'inf'
  if (n === -Infinity) return '-inf'
  if (Object.is(n, -0)) return '-0.0'
  // Number#toString is the shortest decimal string that round-trips
  return String(n)
}

function conv(v) {
  switch (typeof v) {
    case 'bigint':
      return { type: 'integer', value: v.toString() }
    case 'number':
      return { type: 'float', value: floatValue(v) }
    case 'string':
      return { type: 'string', value: v }
    case 'boolean':
      return { type: 'bool', value: v ? 'true' : 'false' }
    case 'object':
      break
    default:
      throw new Error(`unrepresentable value of type ${typeof v}`)
  }
  if (v === null) throw new Error('unrepresentable null value')
  if (v instanceof T.ZonedDateTime) {
    return { type: 'datetime', value: fmtZoned(v) }
  }
  if (v instanceof T.PlainDateTime) {
    return { type: 'datetime-local', value: fmtPlainDateTime(v) }
  }
  if (v instanceof T.PlainDate) {
    return { type: 'date-local', value: fmtPlainDate(v) }
  }
  if (v instanceof T.PlainTime) {
    return { type: 'time-local', value: fmtPlainTime(v) }
  }
  if (Array.isArray(v)) return v.map(conv)
  // tables: null-prototype object so a literal "__proto__" key stays an
  // own property (Object.create(null) as the output container too)
  const out = Object.create(null)
  for (const [k, x] of Object.entries(v)) out[k] = conv(x)
  return out
}

function writeLine(s) {
  const buf = Buffer.from(s + '\n', 'utf8')
  let off = 0
  while (off < buf.length) {
    off += writeSync(1, buf, off, buf.length - off)
  }
}

function firstLine(s) {
  const line = String(s).split('\n', 1)[0]
  return line.length > 240 ? line.slice(0, 240) : line
}

const opts = {
  integersAsBigInt: true,
  useLegacyDate: false,
  unsafeKeyBehaviour: 'keep',
}
const decoder = new TextDecoder('utf-8', { fatal: true, ignoreBOM: true })

const paths = readFileSync(0, 'utf8').split('\n')
for (let path of paths) {
  path = path.replace(/\r$/, '')
  if (!path) continue
  let bytes
  try {
    bytes = readFileSync(path)
  } catch (e) {
    writeLine(JSON.stringify({ ok: false, error: `io: ${firstLine(e.message)}` }))
    continue
  }
  let text
  try {
    text = decoder.decode(bytes)
  } catch (e) {
    writeLine(JSON.stringify({ ok: false, error: 'invalid utf-8' }))
    continue
  }
  let doc
  try {
    doc = parse(text, opts)
  } catch (e) {
    writeLine(JSON.stringify({ ok: false, error: firstLine(e.message ?? e) }))
    continue
  }
  let value
  try {
    value = conv(doc)
  } catch (e) {
    writeLine(JSON.stringify({ driver_error: String(e?.stack ?? e) }))
    continue
  }
  writeLine(JSON.stringify({ ok: true, value }))
}
