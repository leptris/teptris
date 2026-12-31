// Adapted from toml++'s benchmarks/compare/rust/main.rs
// (marzer/tomlplusplus v3.5.3, e2d7b8950b9dc68600c9b4ff6ed0496ffd4d6abc; MIT,
// Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>).
// The CLI and loop are unchanged. NEUTRAL_BENCH_CPU_TIME=1 swaps Instant
// (wall) for process CPU time (getrusage(RUSAGE_SELF) user+sys), which
// excludes descheduling on a contended host.

use std::error::Error;
use std::hint::black_box;
use std::process::ExitCode;
use std::time::Instant;

#[repr(C)]
struct Timeval {
    tv_sec: i64,
    tv_usec: i64,
}

#[repr(C)]
struct Rusage {
    utime: Timeval,
    stime: Timeval,
    rest: [u64; 32],
}

#[cfg(unix)]
extern "C" {
    fn getrusage(who: i32, usage: *mut Rusage) -> i32;
}

fn cpu_seconds() -> f64 {
    #[cfg(unix)]
    unsafe {
        let mut usage = Rusage {
            utime: Timeval {
                tv_sec: 0,
                tv_usec: 0,
            },
            stime: Timeval {
                tv_sec: 0,
                tv_usec: 0,
            },
            rest: [0; 32],
        };
        if getrusage(0, &mut usage) == 0 {
            return (usage.utime.tv_sec + usage.stime.tv_sec) as f64
                + (usage.utime.tv_usec + usage.stime.tv_usec) as f64 * 1e-6;
        }
    }
    0.0
}

fn cpu_time_enabled() -> bool {
    match std::env::var_os("NEUTRAL_BENCH_CPU_TIME") {
        Some(value) => !value.is_empty() && value.to_string_lossy() != "0",
        None => false,
    }
}

fn time_runs<T>(limit: f64, cpu_time: bool, func: impl Fn() -> T) -> Vec<f64> {
    let mut samples = Vec::new();
    let start_wall = Instant::now();
    let start_cpu = cpu_seconds();
    while samples.is_empty()
        || (if cpu_time {
            cpu_seconds() - start_cpu
        } else {
            start_wall.elapsed().as_secs_f64()
        }) < limit
    {
        if cpu_time {
            let before = cpu_seconds();
            drop(black_box(func()));
            samples.push(cpu_seconds() - before);
        } else {
            let before = Instant::now();
            drop(black_box(func()));
            samples.push(before.elapsed().as_secs_f64());
        }
    }
    samples
}

fn main() -> ExitCode {
    if let Err(err) = run_benchmark() {
        eprintln!("{err}");
        return ExitCode::FAILURE;
    }
    ExitCode::SUCCESS
}

fn run_benchmark() -> Result<(), Box<dyn Error>> {
    let args: Vec<String> = std::env::args().collect();
    if args.len() != 4 {
        return Err("usage: benchmark parse|format <document> <seconds>".into());
    }
    let text = std::fs::read_to_string(&args[2])?;
    let limit: f64 = args[3].parse()?;
    let cpu_time = cpu_time_enabled();

    let document: toml::Table = toml::from_str(&text).map_err(|err| err.message().to_owned())?;
    let samples = if args[1] == "format" {
        toml::to_string(&document)?;
        time_runs(limit, cpu_time, || toml::to_string(&document))
    } else {
        time_runs(limit, cpu_time, || toml::from_str::<toml::Table>(&text))
    };

    println!("{}", document.len());
    for sample in samples {
        println!("{sample}");
    }
    Ok(())
}
