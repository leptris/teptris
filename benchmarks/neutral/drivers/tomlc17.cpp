// Adapted from toml++'s benchmarks/compare/cpp/tomlc17.cpp
// (marzer/tomlplusplus v3.5.3, e2d7b8950b9dc68600c9b4ff6ed0496ffd4d6abc;
// MIT licence, Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>).
// Only the harness include differs: ./harness.hpp adds the selectable
// CPU-time clock (NEUTRAL_BENCH_CPU_TIME=1).

#include "harness.hpp"
#include <stdexcept>
#include <tomlc17.h>

namespace
{
	class document
	{
		toml_result_t result_;

	  public:
		explicit document(const std::string& text) //
			: result_{ toml_parse(text.c_str(), static_cast<int>(text.size())) }
		{
			if (result_.ok)
				return;
			const std::string message = result_.errmsg;
			toml_free(result_);
			throw std::runtime_error{ message };
		}

		document(const document&)			 = delete;
		document& operator=(const document&) = delete;

		~document() noexcept
		{
			toml_free(result_);
		}

		int size() const noexcept
		{
			return result_.toptab.u.tab.size;
		}
	};
}

int main(int argc, char** argv)
{
	return run_benchmark(
		argc,
		argv,
		[](const std::string& text) { return document{ text }; },
		[](const document&) -> std::string { throw std::logic_error{ "tomlc17 has no formatter" }; });
}
