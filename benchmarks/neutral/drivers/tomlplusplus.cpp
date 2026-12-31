// Adapted from toml++'s benchmarks/compare/cpp/tomlplusplus.cpp
// (marzer/tomlplusplus v3.5.3, e2d7b8950b9dc68600c9b4ff6ed0496ffd4d6abc;
// MIT licence, Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>).
// Only the harness include differs: ./harness.hpp adds the selectable
// CPU-time clock (NEUTRAL_BENCH_CPU_TIME=1).

#include "harness.hpp"
#include <toml++/toml.h> // toml.hpp doesn't exist before v3.3.0

int main(int argc, char** argv)
{
	return run_benchmark(
		argc,
		argv,
		[](const std::string& text) { return toml::parse(std::string_view{ text }); },
		[](const toml::table& document)
		{
			std::ostringstream out;
			out << document;
			return out.str();
		});
}
