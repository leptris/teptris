/* teptris driver for the neutral toml++ benchmark harness (issue #276).
 *
 * Implements the same command-line contract as toml++'s
 * benchmarks/compare/cpp/harness.hpp, so the upstream measurement
 * protocol (benchmarks/compare/compare.py) can time teptris without
 * modification:
 *
 *   teptris_bench parse|format <document> <seconds>
 *
 * Prints the top-level key count on the first line, then one timing
 * sample per line in seconds. The timing loop mirrors upstream
 * harness.hpp: steady_clock, run until `seconds` elapsed, at least one
 * sample; with NEUTRAL_BENCH_CPU_TIME=1 the clock is process CPU time
 * (CLOCK_PROCESS_CPUTIME_ID = user+sys, getrusage fallback) so
 * descheduling on a contended host is excluded. `parse` parses + frees
 * each iteration; `format` parses once (untimed) and emits canonical
 * TOML each iteration, freeing the returned buffer inside the timed
 * region.
 */
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#if !defined(_WIN32)
#include <sys/resource.h>
#include <time.h>
#endif

#include "teptris/teptris.h"

namespace {

bool cpu_time_enabled()
{
    const char *value = std::getenv("NEUTRAL_BENCH_CPU_TIME");
    return value != nullptr && value[0] != '\0' && value[0] != '0';
}

double cpu_seconds_now()
{
#if !defined(_WIN32) && defined(CLOCK_PROCESS_CPUTIME_ID)
    struct timespec ts;
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) == 0) {
        return static_cast<double>(ts.tv_sec) +
               static_cast<double>(ts.tv_nsec) * 1e-9;
    }
#endif
#if !defined(_WIN32)
    struct rusage usage;
    if (getrusage(RUSAGE_SELF, &usage) == 0) {
        return static_cast<double>(usage.ru_utime.tv_sec) +
               static_cast<double>(usage.ru_utime.tv_usec) * 1e-6 +
               static_cast<double>(usage.ru_stime.tv_sec) +
               static_cast<double>(usage.ru_stime.tv_usec) * 1e-6;
    }
#endif
    return static_cast<double>(std::clock()) /
           static_cast<double>(CLOCKS_PER_SEC);
}

double seconds_now(bool cpu_time)
{
    if (cpu_time) {
        return cpu_seconds_now();
    }
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double>{clock::now().time_since_epoch()}
        .count();
}

bool read_file(const char *path, std::string &out)
{
    FILE *f = std::fopen(path, "rb");
    if (f == nullptr) {
        std::fprintf(stderr, "could not open %s\n", path);
        return false;
    }
    char buf[1 << 16];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) {
        out.append(buf, n);
    }
    const bool ok = std::ferror(f) == 0;
    std::fclose(f);
    if (!ok) {
        std::fprintf(stderr, "could not read %s\n", path);
    }
    return ok;
}

void print_error(const teptris_document *doc)
{
    const teptris_error *err = doc != nullptr ? teptris_document_error(doc) : nullptr;
    if (err != nullptr && err->message != nullptr) {
        std::fprintf(stderr, "%s\n", err->message);
    } else {
        std::fprintf(stderr, "teptris: parse failed\n");
    }
}

} // namespace

int main(int argc, char **argv)
{
    if (argc != 4) {
        std::fprintf(stderr, "usage: %s parse|format <document> <seconds>\n",
                     argv[0]);
        return 1;
    }
    const bool format = std::strcmp(argv[1], "format") == 0;
    if (!format && std::strcmp(argv[1], "parse") != 0) {
        std::fprintf(stderr, "usage: %s parse|format <document> <seconds>\n",
                     argv[0]);
        return 1;
    }
    const double limit = std::strtod(argv[3], nullptr);

    std::string text;
    if (!read_file(argv[2], text)) {
        return 1;
    }

    teptris_document *document = nullptr;
    teptris_status st = teptris_parse(text.data(), text.size(), nullptr, &document);
    if (st != TEPTRIS_OK || document == nullptr) {
        print_error(document);
        if (document != nullptr) {
            teptris_document_free(document);
        }
        return 1;
    }
    const size_t top_keys =
        teptris_node_table_length(teptris_document_root(document));

    const bool cpu_time = cpu_time_enabled();
    std::vector<double> samples;
    bool failed = false;
    const double start = seconds_now(cpu_time);
    do {
        const double before = seconds_now(cpu_time);
        if (format) {
            char *buf = nullptr;
            size_t len = 0;
            const teptris_status est =
                teptris_document_emit(document, &buf, &len);
            std::free(buf);
            failed = est != TEPTRIS_OK;
        } else {
            teptris_document *d = nullptr;
            const teptris_status pst =
                teptris_parse(text.data(), text.size(), nullptr, &d);
            teptris_document_free(d);
            failed = pst != TEPTRIS_OK;
        }
        if (failed) {
            break;
        }
        samples.push_back(seconds_now(cpu_time) - before);
    } while (seconds_now(cpu_time) - start < limit);

    if (failed) {
        std::fprintf(stderr, "teptris: %s failed\n", argv[1]);
        teptris_document_free(document);
        return 1;
    }

    std::printf("%zu\n", top_keys);
    for (double sample : samples) {
        std::printf("%.17g\n", sample);
    }
    teptris_document_free(document);
    return 0;
}
