#include <cstring>
#include <string>

#include "teptris/teptris.h"

#include "util.hpp"

/* teptris_parse_diagnostics: the statement-level recovery pass collects
 * every confirmed error, in source order, and agrees with
 * teptris_parse on the first one. */

namespace {

struct DiagGuard {
    teptris_diagnostics *d;
    explicit DiagGuard(teptris_diagnostics *diags) : d(diags) {}
    ~DiagGuard() { teptris_diagnostics_free(d); }
};

} // namespace

TEST(Diagnostics, IndependentErrorsInSourceOrder)
{
    const std::string src =
        "ok1 = 1\n"
        "x1 =\n"
        "ok2 = 2\n"
        "x2 = \"unterminated\n"
        "ok3 = 3\n"
        "[bad\n"
        "ok4 = 4\n"
        "x4 = @\n"
        "ok5 = 5\n"
        "x5 = 1 1\n";
    teptris_diagnostics *d = nullptr;
    teptris_status st = teptris_parse_diagnostics(src.data(), src.size(),
                                                  nullptr, &d);
    EXPECT_EQ(st, TEPTRIS_ERR_SYNTAX);
    DiagGuard g(d);
    ASSERT_EQ(teptris_diagnostics_count(d), 5u);
    const size_t want_lines[] = {2, 4, 6, 8, 10};
    size_t prev_off = 0;
    for (size_t i = 0; i < 5; i++) {
        const teptris_error *e = teptris_diagnostics_at(d, i);
        ASSERT_NE(e, nullptr);
        EXPECT_NE(e->status, TEPTRIS_OK) << "diag " << i;
        EXPECT_EQ(e->line, want_lines[i]) << "diag " << i;
        EXPECT_GE(e->column, 1u) << "diag " << i;
        EXPECT_NE(e->message, nullptr);
        EXPECT_GT(std::strlen(e->message), 0u);
        EXPECT_GE(e->start_offset, prev_off) << "diag " << i;
        prev_off = e->start_offset;
    }
    EXPECT_EQ(teptris_diagnostics_at(d, 5), nullptr);
}

TEST(Diagnostics, TenIndependentErrorsYieldTen)
{
    std::string src;
    for (int i = 0; i < 10; i++) {
        src += "ok" + std::to_string(i) + " = " + std::to_string(i) + "\n";
        src += "bad" + std::to_string(i) + " =\n";
    }
    teptris_diagnostics *d = nullptr;
    teptris_status st = teptris_parse_diagnostics(src.data(), src.size(),
                                                  nullptr, &d);
    EXPECT_NE(st, TEPTRIS_OK);
    DiagGuard g(d);
    ASSERT_EQ(teptris_diagnostics_count(d), 10u);
    for (size_t i = 0; i < 10; i++) {
        const teptris_error *e = teptris_diagnostics_at(d, i);
        ASSERT_NE(e, nullptr);
        EXPECT_EQ(e->line, 2u * i + 2u) << "diag " << i;
    }
}

TEST(Diagnostics, ValidDocumentYieldsNone)
{
    const std::string src =
        "# comment\n"
        "title = \"demo\"\n"
        "nums = [1, 2, 3]\n"
        "bio = \"\"\"\n"
        "multi\n"
        "line\"\"\"\n"
        "[owner]\n"
        "name = 'x'\n";
    teptris_diagnostics *d = nullptr;
    teptris_status st = teptris_parse_diagnostics(src.data(), src.size(),
                                                  nullptr, &d);
    EXPECT_EQ(st, TEPTRIS_OK);
    ASSERT_NE(d, nullptr);
    EXPECT_EQ(teptris_diagnostics_count(d), 0u);
    EXPECT_EQ(teptris_diagnostics_at(d, 0), nullptr);
    teptris_diagnostics_free(d);
}

TEST(Diagnostics, FirstErrorMatchesDefaultParse)
{
    const std::string src =
        "a = 1\n"
        "b = [1, 2\n"
        "c = 3\n"
        "d = @\n";
    teptris_document *doc = nullptr;
    teptris_status pst = teptris_parse(src.data(), src.size(), nullptr, &doc);
    ASSERT_NE(pst, TEPTRIS_OK);
    const teptris_error *pe = teptris_document_error(doc);

    teptris_diagnostics *d = nullptr;
    teptris_status dst = teptris_parse_diagnostics(src.data(), src.size(),
                                                   nullptr, &d);
    EXPECT_EQ(dst, pst);
    DiagGuard g(d);
    ASSERT_GE(teptris_diagnostics_count(d), 1u);
    const teptris_error *e = teptris_diagnostics_at(d, 0);
    ASSERT_NE(e, nullptr);
    EXPECT_EQ(e->status, pe->status);
    EXPECT_EQ(e->line, pe->line);
    EXPECT_EQ(e->column, pe->column);
    EXPECT_EQ(e->start_offset, pe->start_offset);
    EXPECT_EQ(e->end_offset, pe->end_offset);
    EXPECT_STREQ(e->message, pe->message);
    teptris_document_free(doc);
}

TEST(Diagnostics, SemanticErrorsAreCollected)
{
    const std::string src =
        "a = 1\n"
        "a = 2\n"
        "bad =\n"
        "c = 3\n";
    teptris_diagnostics *d = nullptr;
    teptris_status st = teptris_parse_diagnostics(src.data(), src.size(),
                                                  nullptr, &d);
    EXPECT_EQ(st, TEPTRIS_ERR_SEMANTIC);
    DiagGuard g(d);
    ASSERT_EQ(teptris_diagnostics_count(d), 2u);
    const teptris_error *e0 = teptris_diagnostics_at(d, 0);
    ASSERT_NE(e0, nullptr);
    EXPECT_EQ(e0->status, TEPTRIS_ERR_SEMANTIC);
    EXPECT_EQ(e0->line, 2u);
    const teptris_error *e1 = teptris_diagnostics_at(d, 1);
    ASSERT_NE(e1, nullptr);
    EXPECT_EQ(e1->status, TEPTRIS_ERR_SYNTAX);
    EXPECT_EQ(e1->line, 3u);
}

TEST(Diagnostics, BrokenStatementYieldsOneDiagnostic)
{
    const std::string src =
        "a = [1, 2,\n"
        "     @,\n"
        "     3]\n"
        "b = 4\n";
    teptris_diagnostics *d = nullptr;
    teptris_status st = teptris_parse_diagnostics(src.data(), src.size(),
                                                  nullptr, &d);
    EXPECT_NE(st, TEPTRIS_OK);
    DiagGuard g(d);
    ASSERT_EQ(teptris_diagnostics_count(d), 1u);
    const teptris_error *e = teptris_diagnostics_at(d, 0);
    ASSERT_NE(e, nullptr);
    EXPECT_EQ(e->line, 2u);
}

TEST(Diagnostics, NullAndArgumentHandling)
{
    teptris_diagnostics *d = nullptr;
    EXPECT_EQ(teptris_parse_diagnostics("a = 1\n", 6, nullptr, nullptr),
              TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_parse_diagnostics(nullptr, 3, nullptr, &d),
              TEPTRIS_ERR_ARG);
    EXPECT_EQ(d, nullptr);
    EXPECT_EQ(teptris_diagnostics_count(nullptr), 0u);
    EXPECT_EQ(teptris_diagnostics_at(nullptr, 0), nullptr);
    teptris_diagnostics_free(nullptr);
    EXPECT_EQ(teptris_parse_diagnostics("", 0, nullptr, &d), TEPTRIS_OK);
    ASSERT_NE(d, nullptr);
    EXPECT_EQ(teptris_diagnostics_count(d), 0u);
    teptris_diagnostics_free(d);
}

TEST(Diagnostics, ManyErrorsKeepExactPositions)
{
    /* teptris#271: the recovery pass reports every error in one call and
     * the line/column cursor is cached and extended forward. The second
     * copy of the blocks is all duplicate tables and duplicate keys:
     * every diagnostic must carry its own exact line, column and byte
     * offset (a stale or mis-extended cache shows up here immediately). */
    const int kBlocks = 1024;
    std::string src;
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < kBlocks; i++) {
            src += "[sec_" + std::to_string(i) + "]\n";
            src += "name = \"n" + std::to_string(i) + "\"\n";
            src += "count = " + std::to_string(i) + "\n\n";
        }
    }
    teptris_diagnostics *d = nullptr;
    teptris_status st = teptris_parse_diagnostics(src.data(), src.size(),
                                                  nullptr, &d);
    EXPECT_EQ(st, TEPTRIS_ERR_SEMANTIC);
    DiagGuard g(d);
    ASSERT_EQ(teptris_diagnostics_count(d),
              3u * static_cast<size_t>(kBlocks));

    size_t line = 1;
    size_t off = 0;
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < kBlocks; i++) {
            const std::string hdr = "[sec_" + std::to_string(i) + "]";
            const std::string name = "name = \"n" + std::to_string(i) + "\"";
            const std::string cnt = "count = " + std::to_string(i);
            const std::string lines[3] = {hdr, name, cnt};
            for (int l = 0; l < 3; l++) {
                if (pass == 1) {
                    const size_t idx = static_cast<size_t>(3 * i + l);
                    const teptris_error *e = teptris_diagnostics_at(d, idx);
                    ASSERT_NE(e, nullptr) << "diag " << idx;
                    EXPECT_EQ(e->line, line) << "diag " << idx;
                    EXPECT_EQ(e->column, lines[l].size() + 1u)
                        << "diag " << idx;
                    EXPECT_EQ(e->start_offset, off + lines[l].size())
                        << "diag " << idx;
                    EXPECT_EQ(e->status, TEPTRIS_ERR_SEMANTIC)
                        << "diag " << idx;
                }
                line++;
                off += lines[l].size() + 1; /* content + '\n' */
            }
            line++; /* the blank separator line */
            off += 1;
        }
    }

    /* the first diagnostic agrees with the default parse's single error */
    teptris_document *doc = nullptr;
    teptris_status pst = teptris_parse(src.data(), src.size(), nullptr, &doc);
    ASSERT_NE(pst, TEPTRIS_OK);
    const teptris_error *pe = teptris_document_error(doc);
    const teptris_error *e0 = teptris_diagnostics_at(d, 0);
    ASSERT_NE(e0, nullptr);
    EXPECT_EQ(e0->line, pe->line);
    EXPECT_EQ(e0->column, pe->column);
    EXPECT_EQ(e0->start_offset, pe->start_offset);
    EXPECT_STREQ(e0->message, pe->message);
    teptris_document_free(doc);
}
