#include <cstring>
#include <string>
#include <vector>

#include "teptris/teptris.h"

#include "util.hpp"

/* teptris_document_sourcemap: byte-exact statement spans, find by
 * dotted path, and the no-source builder document. */

namespace {

std::string slice_of(const std::string &src, const teptris_span_entry &e)
{
    return src.substr(e.start_offset, e.end_offset - e.start_offset);
}

std::string value_of(const std::string &src, const teptris_span_entry &e)
{
    return src.substr(e.value_start, e.value_end - e.value_start);
}

std::string key_of(const teptris_span_entry &e)
{
    return e.key != nullptr ? std::string(e.key, e.key_len) : std::string();
}

struct MapGuard {
    teptris_sourcemap *m;
    explicit MapGuard(teptris_sourcemap *map) : m(map) {}
    ~MapGuard() { teptris_sourcemap_free(m); }
};

} // namespace

TEST(Sourcemap, StatementSlicesAreByteExact)
{
    const std::string src =
        "# header comment\n"
        "title = \"demo\"  # inline\n"
        "\n"
        "[owner]\n"
        "name = 'x'\n"
        "bio = \"\"\"\n"
        "multi\n"
        "line\"\"\"\n"
        "[items]\n"
        "a.b = [1, 2,\n"
        "  3]\n"
        "[[tools]]\n"
        "x = { k = 1 }\n";
    teptris_document *doc = nullptr;
    ASSERT_EQ(teptris_parse(src.data(), src.size(), nullptr, &doc), TEPTRIS_OK);
    MapGuard g(teptris_document_sourcemap(doc));
    ASSERT_NE(g.m, nullptr);
    ASSERT_EQ(teptris_sourcemap_count(g.m), 10u);

    struct Expect {
        teptris_span_kind kind;
        const char *text;
        const char *key;
        const char *value; /* nullptr for non-keyvalue */
        size_t line;
        size_t column;
    };
    const Expect want[] = {
        {TEPTRIS_SPAN_COMMENT, "# header comment", "", nullptr, 1, 1},
        {TEPTRIS_SPAN_KEYVALUE, "title = \"demo\"", "title", "\"demo\"", 2, 1},
        {TEPTRIS_SPAN_COMMENT, "# inline", "", nullptr, 2, 17},
        {TEPTRIS_SPAN_TABLE, "[owner]", "owner", nullptr, 4, 1},
        {TEPTRIS_SPAN_KEYVALUE, "name = 'x'", "name", "'x'", 5, 1},
        {TEPTRIS_SPAN_KEYVALUE,
         "bio = \"\"\"\nmulti\nline\"\"\"",
         "bio",
         "\"\"\"\nmulti\nline\"\"\"",
         6,
         1},
        {TEPTRIS_SPAN_TABLE, "[items]", "items", nullptr, 9, 1},
        {TEPTRIS_SPAN_KEYVALUE, "a.b = [1, 2,\n  3]", "a.b", "[1, 2,\n  3]", 10, 1},
        {TEPTRIS_SPAN_TABLE_ARRAY, "[[tools]]", "tools", nullptr, 12, 1},
        {TEPTRIS_SPAN_KEYVALUE, "x = { k = 1 }", "x", "{ k = 1 }", 13, 1},
    };
    for (size_t i = 0; i < 10; i++) {
        teptris_span_entry e;
        ASSERT_EQ(teptris_sourcemap_get(g.m, i, &e), TEPTRIS_OK);
        EXPECT_EQ(e.kind, want[i].kind) << "entry " << i;
        EXPECT_EQ(slice_of(src, e), want[i].text) << "entry " << i;
        EXPECT_EQ(key_of(e), want[i].key) << "entry " << i;
        EXPECT_EQ(e.line, want[i].line) << "entry " << i;
        EXPECT_EQ(e.column, want[i].column) << "entry " << i;
        if (want[i].value != nullptr) {
            EXPECT_EQ(value_of(src, e), want[i].value) << "entry " << i;
            EXPECT_EQ(src.substr(e.key_start, e.key_end - e.key_start),
                      want[i].key);
        }
    }
    teptris_span_entry e;
    EXPECT_EQ(teptris_sourcemap_get(g.m, 10, &e), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_sourcemap_get(g.m, 0, nullptr), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_sourcemap_get(nullptr, 0, &e), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_sourcemap_count(nullptr), 0u);
    teptris_document_free(doc);
}

TEST(Sourcemap, FindRoundTripsDottedPaths)
{
    const std::string src =
        "top = 1\n"
        "[owner]\n"
        "name = \"x\"\n"
        "sub.deep = 2\n"
        "[items]\n"
        "count = 3\n"
        "[a.b]\n"
        "c = 4\n";
    teptris_document *doc = nullptr;
    ASSERT_EQ(teptris_parse(src.data(), src.size(), nullptr, &doc), TEPTRIS_OK);
    MapGuard g(teptris_document_sourcemap(doc));
    ASSERT_NE(g.m, nullptr);

    struct Case {
        const char *path;
        const char *value;
    };
    const Case cases[] = {
        {"top", "1"},
        {"owner.name", "\"x\""},
        {"owner.sub.deep", "2"},
        {"owner.deep", nullptr}, /* not a statement */
        {"items.count", "3"},
        {"a.b.c", "4"},
        {"missing", nullptr},
    };
    for (const Case &c : cases) {
        teptris_span_entry e;
        teptris_status st = teptris_sourcemap_find(
            g.m, c.path, std::strlen(c.path), &e);
        if (c.value == nullptr) {
            EXPECT_EQ(st, TEPTRIS_ERR_STATE) << c.path;
            continue;
        }
        ASSERT_EQ(st, TEPTRIS_OK) << c.path;
        EXPECT_EQ(value_of(src, e), c.value) << c.path;
    }
    teptris_span_entry e;
    EXPECT_EQ(teptris_sourcemap_find(g.m, "", 0, &e), TEPTRIS_ERR_STATE);
    EXPECT_EQ(teptris_sourcemap_find(nullptr, "top", 3, &e), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_sourcemap_find(g.m, nullptr, 0, &e), TEPTRIS_ERR_ARG);
    teptris_document_free(doc);
}

TEST(Sourcemap, CrlfAndQuotedKeys)
{
    const std::string src =
        "a = 1\r\n"
        "[\"t.1\"]\r\n"
        "\"k\" = 'v'\r\n"
        "# c\r\n";
    teptris_document *doc = nullptr;
    ASSERT_EQ(teptris_parse(src.data(), src.size(), nullptr, &doc), TEPTRIS_OK);
    MapGuard g(teptris_document_sourcemap(doc));
    ASSERT_NE(g.m, nullptr);
    ASSERT_EQ(teptris_sourcemap_count(g.m), 4u);

    teptris_span_entry e;
    ASSERT_EQ(teptris_sourcemap_get(g.m, 0, &e), TEPTRIS_OK);
    EXPECT_EQ(slice_of(src, e), "a = 1"); /* the CRLF \r is outside the span */
    EXPECT_EQ(e.line, 1u);

    ASSERT_EQ(teptris_sourcemap_get(g.m, 1, &e), TEPTRIS_OK);
    EXPECT_EQ(e.kind, TEPTRIS_SPAN_TABLE);
    EXPECT_EQ(slice_of(src, e), "[\"t.1\"]");
    EXPECT_EQ(key_of(e), "\"t.1\"");
    EXPECT_EQ(e.line, 2u);

    ASSERT_EQ(teptris_sourcemap_get(g.m, 2, &e), TEPTRIS_OK);
    EXPECT_EQ(e.kind, TEPTRIS_SPAN_KEYVALUE);
    EXPECT_EQ(slice_of(src, e), "\"k\" = 'v'");
    EXPECT_EQ(key_of(e), "\"k\"");
    EXPECT_EQ(value_of(src, e), "'v'");
    EXPECT_EQ(e.line, 3u);
    EXPECT_EQ(e.column, 1u);

    ASSERT_EQ(teptris_sourcemap_get(g.m, 3, &e), TEPTRIS_OK);
    EXPECT_EQ(e.kind, TEPTRIS_SPAN_COMMENT);
    EXPECT_EQ(slice_of(src, e), "# c");
    EXPECT_EQ(e.line, 4u);
    EXPECT_EQ(e.key, nullptr);
    EXPECT_EQ(e.key_len, 0u);

    /* the section path is matched textually, as in teptris_edit_scalar */
    teptris_span_entry found;
    ASSERT_EQ(teptris_sourcemap_find(g.m, "\"t.1\".k", 7, &found), TEPTRIS_OK);
    EXPECT_EQ(value_of(src, found), "'v'");
    EXPECT_EQ(found.line, 3u);
    teptris_document_free(doc);
}

TEST(Sourcemap, BuilderDocumentHasNoSourcemap)
{
    teptris_builder *b = teptris_builder_new();
    ASSERT_NE(b, nullptr);
    ASSERT_EQ(teptris_builder_put_integer(b, "n", 1, 7), TEPTRIS_OK);
    teptris_document *doc = nullptr;
    ASSERT_EQ(teptris_builder_finish(b, &doc), TEPTRIS_OK);
    teptris_builder_free(b); /* finish transferred the document; the
                              * builder handle itself is still ours */
    EXPECT_EQ(teptris_document_sourcemap(doc), nullptr);
    EXPECT_EQ(teptris_document_sourcemap(nullptr), nullptr);
    teptris_document_free(doc);
}

TEST(Sourcemap, FailedParseEmptyKeyStatementIsAnEmptySlice)
{
    /* a failed-parse document still yields a source map; the malformed
     * keyvalue line " = 2" has key == NULL with key_len 0 — find must
     * treat it as an empty slice, not compute NULL + 0 (ubsan, #264) */
    const char *src = "x = 1\n = 2\n";
    teptris_document *doc = nullptr;
    ASSERT_EQ(teptris_parse(src, strlen(src), nullptr, &doc),
              TEPTRIS_ERR_SYNTAX);
    ASSERT_NE(doc, nullptr);
    MapGuard g(teptris_document_sourcemap(doc));
    ASSERT_NE(g.m, nullptr);
    teptris_span_entry e;
    EXPECT_EQ(teptris_sourcemap_find(g.m, "y", 1, &e), TEPTRIS_ERR_STATE);
    EXPECT_EQ(teptris_sourcemap_find(g.m, "x", 1, &e), TEPTRIS_OK);
    teptris_document_free(doc);
}

TEST(Sourcemap, BatchDocumentsCarrySource)
{
    const char *docs[2] = {"a = 1\n", "b = 2\n"};
    size_t lens[2] = {6, 6};
    teptris_document *out[2] = {nullptr, nullptr};
    teptris_status sts[2];
    ASSERT_EQ(teptris_parse_batch(docs, lens, 2, nullptr, out, sts),
              TEPTRIS_OK);
    ASSERT_EQ(sts[0], TEPTRIS_OK);
    ASSERT_EQ(sts[1], TEPTRIS_OK);
    for (int i = 0; i < 2; i++) {
        MapGuard g(teptris_document_sourcemap(out[i]));
        ASSERT_NE(g.m, nullptr);
        ASSERT_EQ(teptris_sourcemap_count(g.m), 1u);
        teptris_span_entry e;
        ASSERT_EQ(teptris_sourcemap_get(g.m, 0, &e), TEPTRIS_OK);
        EXPECT_EQ(std::string(docs[i]).substr(e.start_offset,
                                              e.end_offset - e.start_offset),
                  i == 0 ? "a = 1" : "b = 2");
        teptris_document_free(out[i]);
    }
}
