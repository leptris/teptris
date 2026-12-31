// diff-toml-rs — TOML 1.1 differential oracle driver (issue #277).
//
// Reads newline-separated file paths on stdin; for each path prints one
// JSON line: {"ok":true,"value":<typed JSON>} or {"ok":false,"error":
// "<first line of the parse error>"}. The value shape is teptris's
// typed-JSON wire shape (teptris parse):
//
//   table          -> JSON object (key -> node)
//   array          -> JSON array (node ...)
//   string         -> {"type":"string","value":"..."}
//   integer        -> {"type":"integer","value":"<decimal>"}
//   float          -> {"type":"float","value":"<ryu/rust shortest>"}
//   bool           -> {"type":"bool","value":"true"|"false"}
//   datetime       -> {"type":"datetime","value":"<RFC 3339>"}
//   datetime-local -> {"type":"datetime-local","value":"YYYY-MM-DDTHH:MM:SS[.f]"}
//   date-local     -> {"type":"date-local","value":"YYYY-MM-DD"}
//   time-local     -> {"type":"time-local","value":"HH:MM:SS[.f]"}
//
// scripts/differential_1_1.py canonicalizes the datetime spellings
// (optional seconds, trailing fraction zeros, +00:00 vs Z) before
// comparing, so this driver emits toml-rs's own Display rendering.
use std::io::{self, BufRead, BufWriter, Write};

use serde_json::{json, Map, Value as J};

fn float_value(f: f64) -> String {
    if f.is_nan() {
        "nan".to_string()
    } else if f.is_infinite() {
        if f < 0.0 { "-inf".to_string() } else { "inf".to_string() }
    } else {
        // Rust's f64 Display is the shortest decimal string that
        // round-trips to the same double.
        format!("{f}")
    }
}

fn datetime_type(d: &toml::value::Datetime) -> &'static str {
    match (d.date.is_some(), d.time.is_some(), d.offset.is_some()) {
        (true, true, true) => "datetime",
        (true, true, false) => "datetime-local",
        (true, false, false) => "date-local",
        (false, true, false) => "time-local",
        // The parser never produces an offset without a date-time, and
        // never an empty datetime; keep a total fallback anyway.
        _ => "datetime",
    }
}

fn typed(v: &toml::Value) -> J {
    match v {
        toml::Value::String(s) => json!({"type": "string", "value": s}),
        toml::Value::Integer(i) => json!({"type": "integer", "value": i.to_string()}),
        toml::Value::Float(f) => json!({"type": "float", "value": float_value(*f)}),
        toml::Value::Boolean(b) => json!({"type": "bool", "value": b.to_string()}),
        toml::Value::Datetime(d) => {
            json!({"type": datetime_type(d), "value": d.to_string()})
        }
        toml::Value::Array(a) => J::Array(a.iter().map(typed).collect()),
        toml::Value::Table(t) => {
            let mut m = Map::new();
            for (k, x) in t {
                m.insert(k.clone(), typed(x));
            }
            J::Object(m)
        }
    }
}

fn first_line(s: &str) -> String {
    s.lines().next().unwrap_or("").chars().take(240).collect()
}

fn main() {
    let stdin = io::stdin();
    let stdout = io::stdout();
    let mut out = BufWriter::new(stdout.lock());
    for line in stdin.lock().lines() {
        let line = match line {
            Ok(l) => l,
            Err(_) => break,
        };
        let path = line.trim_end_matches('\r');
        if path.is_empty() {
            continue;
        }
        let bytes = match std::fs::read(path) {
            Ok(b) => b,
            Err(e) => {
                let rec = json!({"ok": false, "error": format!("io: {e}")});
                if writeln!(out, "{rec}").is_err() {
                    break;
                }
                continue;
            }
        };
        let text = match std::str::from_utf8(&bytes) {
            Ok(t) => t,
            Err(e) => {
                let rec = json!({"ok": false, "error": format!("invalid utf-8: {e}")});
                if writeln!(out, "{rec}").is_err() {
                    break;
                }
                continue;
            }
        };
        let rec = match toml::from_str::<toml::Value>(text) {
            Ok(v) => json!({"ok": true, "value": typed(&v)}),
            Err(e) => json!({"ok": false, "error": first_line(&e.to_string())}),
        };
        if writeln!(out, "{rec}").is_err() {
            break;
        }
    }
    let _ = out.flush();
}
