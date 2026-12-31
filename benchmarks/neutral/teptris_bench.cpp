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
 * sample. `parse` parses + frees each iteration; `format` parses once
 * (untimed) and emits canonical TOML each iteration, freeing the
 * returned buffer inside the timed region.
 */
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "teptris/teptris.h"

namespace {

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

    using clock = std::chrono::steady_clock;
    using seconds = std::chrono::duration<double>;
    std::vector<double> samples;
    bool failed = false;
    const auto start = clock::now();
    do {
        const auto before = clock::now();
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
        samples.push_back(seconds{clock::now() - before}.count());
    } while (seconds{clock::now() - start}.count() < limit);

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
