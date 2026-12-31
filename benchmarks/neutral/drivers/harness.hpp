// Adapted from toml++'s benchmarks/compare/cpp/harness.hpp
// (marzer/tomlplusplus v3.5.3, e2d7b8950b9dc68600c9b4ff6ed0496ffd4d6abc;
// MIT licence, Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>).
//
// The CLI contract and measurement loop are unchanged. The clock source is
// selected by the environment: NEUTRAL_BENCH_CPU_TIME=1 measures process CPU
// time (CLOCK_PROCESS_CPUTIME_ID = user+sys, getrusage fallback) instead of
// steady_clock wall time, so descheduling on a contended host is excluded.
// With the variable unset or "0" this is the upstream wall-clock harness.

#pragma once

#include <chrono>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#if !defined(_WIN32)
#include <sys/resource.h>
#include <time.h>
#endif

inline bool neutral_bench_cpu_time_enabled() noexcept
{
	const char* value = std::getenv("NEUTRAL_BENCH_CPU_TIME");
	return value != nullptr && value[0] != '\0' && value[0] != '0';
}

inline double neutral_bench_cpu_seconds_now() noexcept
{
#if !defined(_WIN32) && defined(CLOCK_PROCESS_CPUTIME_ID)
	struct timespec ts;
	if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) == 0)
		return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
#endif
#if !defined(_WIN32)
	struct rusage usage;
	if (getrusage(RUSAGE_SELF, &usage) == 0)
		return static_cast<double>(usage.ru_utime.tv_sec)
			 + static_cast<double>(usage.ru_utime.tv_usec) * 1e-6
			 + static_cast<double>(usage.ru_stime.tv_sec)
			 + static_cast<double>(usage.ru_stime.tv_usec) * 1e-6;
#endif
	return static_cast<double>(std::clock()) / static_cast<double>(CLOCKS_PER_SEC);
}

inline double neutral_bench_seconds_now(bool cpu_time) noexcept
{
	if (cpu_time)
		return neutral_bench_cpu_seconds_now();
	using clock = std::chrono::steady_clock;
	return std::chrono::duration<double>{ clock::now().time_since_epoch() }.count();
}

template <typename Func>
std::vector<double> time_runs(double limit, Func&& func)
{
	const bool cpu_time = neutral_bench_cpu_time_enabled();

	std::vector<double> samples;
	const auto start = neutral_bench_seconds_now(cpu_time);
	do
	{
		const auto before = neutral_bench_seconds_now(cpu_time);
		static_cast<void>(func());
		samples.push_back(neutral_bench_seconds_now(cpu_time) - before);
	}
	while (neutral_bench_seconds_now(cpu_time) - start < limit);
	return samples;
}

template <typename Parse, typename Format>
int run_benchmark(int argc, char** argv, Parse&& parse, Format&& format)
{
	if (argc != 4)
	{
		std::cerr << "usage: " << argv[0] << " parse|format <document> <seconds>\n";
		return 1;
	}

	try
	{
		std::ostringstream buffer;
		buffer << std::ifstream{ argv[2], std::ios::binary }.rdbuf();
		const auto text		= buffer.str();
		const auto limit	= std::strtod(argv[3], nullptr);
		const auto document = parse(text);

		const auto samples = std::string_view{ argv[1] } == "format"
							   ? time_runs(limit, [&] { return format(document); })
							   : time_runs(limit, [&] { return parse(text); });

		std::cout << document.size() << "\n";
		for (auto sample : samples)
			std::cout << sample << "\n";
		return 0;
	}
	catch (const std::exception& err)
	{
		std::cerr << err.what() << "\n";
		return 1;
	}
}
