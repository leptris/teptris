/* Writer unit tests: op-stream -> TOML text, then parse back and
 * compare values; plus the error contract (unbalanced, value after
 * sub-table, malformed stream, keyless sections). */
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "teptris/teptris.h"
#include "util.hpp"

namespace {

std::vector<uint8_t> stream(std::vector<uint8_t> prefix)
{
    prefix.push_back(0x00); /* END-OF-CHUNK */
    return prefix;
}

void put_key(std::vector<uint8_t> &s, const char *k)
{
    s.push_back(0x01);
    s.push_back((uint8_t)strlen(k));
    s.insert(s.end(), k, k + strlen(k));
}

void put_int(std::vector<uint8_t> &s, int64_t v)
{
    s.push_back(0x03);
    for (int i = 0; i < 8; i++) {
        s.push_back((uint8_t)(v >> (8 * i)));
    }
}

/* a raw u32-length-prefixed span with no op byte (the DATETIME-TEXT
 * payload carries its own length after 0x0F) */
void put_span(std::vector<uint8_t> &s, const char *v)
{
    size_t n = strlen(v);
    s.push_back((uint8_t)(n & 0xFF));
    s.push_back((uint8_t)((n >> 8) & 0xFF));
    s.push_back((uint8_t)((n >> 16) & 0xFF));
    s.push_back((uint8_t)((n >> 24) & 0xFF));
    s.insert(s.end(), v, v + n);
}

void put_str(std::vector<uint8_t> &s, const char *v)
{
    s.push_back(0x02);
    size_t n = strlen(v);
    s.push_back((uint8_t)(n & 0xFF));
    s.push_back((uint8_t)((n >> 8) & 0xFF));
    s.push_back((uint8_t)((n >> 16) & 0xFF));
    s.push_back((uint8_t)((n >> 24) & 0xFF));
    s.insert(s.end(), v, v + n);
}

/* parse the writer output; the parse must succeed and round-trip the
 * emitted text */
teptris_document *parse_ok(const char *text)
{
    teptris_document *doc = NULL;
    teptris_status st = teptris_parse(text, strlen(text), NULL, &doc);
    EXPECT_EQ(st, TEPTRIS_OK);
    EXPECT_NE(doc, nullptr);
    return doc;
}

std::string emit_and_parse(std::vector<uint8_t> ops)
{
    teptris_writer *w = teptris_writer_new();
    EXPECT_NE(w, nullptr);
    EXPECT_EQ(teptris_writer_feed(w, ops.data(), ops.size()), TEPTRIS_OK);
    char *buf = NULL;
    size_t len = 0;
    teptris_status st = teptris_writer_finish(w, &buf, &len);
    EXPECT_EQ(st, TEPTRIS_OK);
    EXPECT_NE(buf, nullptr);
    teptris_document *doc = parse_ok(buf);
    char *out = NULL;
    size_t olen = 0;
    EXPECT_EQ(teptris_document_emit(doc, &out, &olen), TEPTRIS_OK);
    std::string text_str(buf, len);
    std::string canon(out, olen);
    /* the writer output must itself re-emit identically (canonical) */
    EXPECT_EQ(text_str, canon);
    free(out);
    teptris_document_free(doc);
    free(buf);
    teptris_writer_free(w);
    return text_str;
}

} /* namespace */

TEST(Writer, ScalarsAtRoot)
{
    std::vector<uint8_t> s;
    put_key(s, "a");
    put_int(s, 42);
    put_key(s, "b");
    put_str(s, "x");
    put_key(s, "c");
    s.push_back(0x05); /* false */
    put_key(s, "d");
    s.push_back(0x0E); /* empty array */
    std::string text = emit_and_parse(stream(s));
    EXPECT_NE(text.find("a = 42"), std::string::npos);
    EXPECT_NE(text.find("b = 'x'"), std::string::npos);
    EXPECT_NE(text.find("c = false"), std::string::npos);
    EXPECT_NE(text.find("d = []"), std::string::npos);
}

TEST(Writer, SectionsAndNesting)
{
    std::vector<uint8_t> s;
    put_key(s, "root_v");
    put_int(s, 1);
    put_key(s, "top");
    put_int(s, 4);
    put_key(s, "a");
    s.push_back(0x08); /* BEGIN-TABLE [a] */
    put_key(s, "x");
    put_int(s, 2);
    put_key(s, "b");
    s.push_back(0x08); /* [a.b] */
    put_key(s, "y");
    put_int(s, 3);
    s.push_back(0x0C); /* CLOSE a.b */
    s.push_back(0x0C); /* CLOSE a */
    std::string text = emit_and_parse(stream(s));
    EXPECT_NE(text.find("[a]"), std::string::npos);
    EXPECT_NE(text.find("[a.b]"), std::string::npos);
    EXPECT_NE(text.find("top = 4"), std::string::npos);
}

TEST(Writer, AOT)
{
    std::vector<uint8_t> s;
    put_key(s, "fruit");
    s.push_back(0x0A); /* BEGIN-AOT */
    s.push_back(0x08); /* element 1: BEGIN-TABLE (keyless) */
    put_key(s, "name");
    put_str(s, "apple");
    s.push_back(0x0C); /* close element */
    s.push_back(0x08); /* element 2 */
    put_key(s, "name");
    put_str(s, "banana");
    s.push_back(0x0C);
    s.push_back(0x0C); /* close AOT */
    std::string text = emit_and_parse(stream(s));
    EXPECT_NE(text.find("[[fruit]]"), std::string::npos);
    EXPECT_NE(text.find("name = 'apple'"), std::string::npos);
    EXPECT_NE(text.find("name = 'banana'"), std::string::npos);
}

TEST(Writer, InlineArraysAndTables)
{
    std::vector<uint8_t> s;
    put_key(s, "arr");
    s.push_back(0x09); /* BEGIN-ARRAY */
    put_int(s, 1);
    put_int(s, 2);
    s.push_back(0x0B); /* inline table element (bare) */
    put_key(s, "k");
    put_str(s, "v");
    s.push_back(0x0C); /* close inline table */
    s.push_back(0x0C); /* close array */
    put_key(s, "e");
    s.push_back(0x0D); /* empty table value */
    std::string text = emit_and_parse(stream(s));
    EXPECT_NE(text.find("arr = [1, 2, {k = 'v'}]"), std::string::npos);
    EXPECT_NE(text.find("e = {}"), std::string::npos);
}

TEST(Writer, InlineTableMultiPair)
{
    /* every pair after the first needs ", " - scalars, nested inline
     * tables, inline arrays, and datetimes all separate the same way */
    std::vector<uint8_t> s;
    put_key(s, "m");
    s.push_back(0x0B); /* BEGIN-INLINE-TABLE */
    put_key(s, "a");
    put_int(s, 1);
    put_key(s, "b");
    put_str(s, "x");
    put_key(s, "c");
    s.push_back(0x06); /* true */
    s.push_back(0x0C);
    std::string text = emit_and_parse(stream(s));
    EXPECT_NE(text.find("m = {a = 1, b = 'x', c = true}"), std::string::npos);
}

TEST(Writer, InlineTableNestedContainers)
{
    std::vector<uint8_t> s;
    put_key(s, "m");
    s.push_back(0x0B);
    put_key(s, "a");
    put_int(s, 1);
    put_key(s, "n");
    s.push_back(0x0B); /* nested inline table */
    put_key(s, "x");
    put_int(s, 1);
    put_key(s, "y");
    put_int(s, 2);
    s.push_back(0x0C);
    put_key(s, "arr");
    s.push_back(0x09); /* inline array as a pair value */
    put_int(s, 1);
    put_int(s, 2);
    s.push_back(0x0C);
    s.push_back(0x0C);
    std::string text = emit_and_parse(stream(s));
    EXPECT_NE(text.find("m = {a = 1, n = {x = 1, y = 2}, arr = [1, 2]}"),
              std::string::npos);
}

TEST(Writer, InlineTableDatetimePairSeparator)
{
    /* the mixed-corpus regression: a datetime pair followed by another
     * pair lost its separator ({created = 2026-01-17weight = 9}) */
    std::vector<uint8_t> s;
    put_key(s, "m");
    s.push_back(0x0B);
    put_key(s, "created");
    s.push_back(0x07); /* DATETIME */
    s.push_back(6);    /* DATE */
    int64_t year = 2026;
    for (int i = 0; i < 8; i++) {
        s.push_back((uint8_t)(year >> (8 * i)));
    }
    s.push_back(1);  /* month */
    s.push_back(17); /* day */
    s.push_back(0);  /* hour */
    s.push_back(0);  /* minute */
    s.push_back(0);  /* second */
    for (int i = 0; i < 4; i++) {
        s.push_back(0); /* nanosecond */
    }
    for (int i = 0; i < 8; i++) {
        s.push_back(0); /* offset */
    }
    put_key(s, "weight");
    put_int(s, 9);
    s.push_back(0x0C);
    std::string text = emit_and_parse(stream(s));
    EXPECT_NE(text.find("m = {created = 2026-01-17, weight = 9}"),
              std::string::npos);
}

TEST(Writer, EmptyKeys)
{
    /* the parse side accepts '' = 1 (quoted empty keys are legal
     * TOML); the writer must emit them, not conflate the empty key
     * with "no pending key" */
    {
        std::vector<uint8_t> s;
        put_key(s, ""); /* KEY op with klen 0 */
        put_int(s, 1);
        std::string text = emit_and_parse(stream(s));
        EXPECT_NE(text.find("'' = 1"), std::string::npos);
    }
    /* empty key inside an inline table: {'' = 1, b = 2} */
    {
        std::vector<uint8_t> s;
        put_key(s, "m");
        s.push_back(0x0B);
        put_key(s, "");
        put_int(s, 1);
        put_key(s, "b");
        put_int(s, 2);
        s.push_back(0x0C);
        std::string text = emit_and_parse(stream(s));
        EXPECT_NE(text.find("{'' = 1, b = 2}"), std::string::npos);
    }
    /* [''] section */
    {
        std::vector<uint8_t> s;
        put_key(s, "");
        s.push_back(0x08);
        put_key(s, "x");
        put_int(s, 1);
        s.push_back(0x0C);
        std::string text = emit_and_parse(stream(s));
        EXPECT_NE(text.find("['']"), std::string::npos);
        EXPECT_NE(text.find("x = 1"), std::string::npos);
    }
}

TEST(Writer, MixedArraysWithoutKeyMarkers)
{
    /* regression guard for v0.3.10's empty-key change: array elements
     * carry NO key op at all (the null-key marker is gone from the
     * grammar); a stale pending key inside an array must not trip the
     * inline-element guards. [1, {c = 'x'}] mixes scalar + inline
     * table elements. */
    std::vector<uint8_t> s;
    put_key(s, "b");
    s.push_back(0x09); /* BEGIN-ARRAY */
    put_int(s, 1);     /* element: no key op */
    s.push_back(0x0B); /* inline-table element: no key op */
    put_key(s, "c");
    put_str(s, "x");
    s.push_back(0x0C);
    s.push_back(0x0C); /* close array */
    std::string text = emit_and_parse(stream(s));
    EXPECT_NE(text.find("b = [1, {c = 'x'}]"), std::string::npos);
}

TEST(Writer, Datetimes)
{
    std::vector<uint8_t> s;
    put_key(s, "od");
    s.push_back(0x07);
    s.push_back(4); /* DATETIME_OFFSET */
    int64_t year = 1979;
    for (int i = 0; i < 8; i++) {
        s.push_back((uint8_t)(year >> (8 * i)));
    }
    s.push_back(5);  /* month */
    s.push_back(27); /* day */
    s.push_back(7);  /* hour */
    s.push_back(32); /* minute */
    s.push_back(0);  /* second */
    uint32_t ns = 999000000;
    for (int i = 0; i < 4; i++) {
        s.push_back((uint8_t)(ns >> (8 * i)));
    }
    int64_t off = -25200;
    for (int i = 0; i < 8; i++) {
        s.push_back((uint8_t)(off >> (8 * i)));
    }
    std::string text = emit_and_parse(stream(s));
    EXPECT_NE(text.find("od = 1979-05-27T07:32:00.999-07:00"),
              std::string::npos);
}

TEST(Writer, ValueAfterSubtableRejected)
{
    std::vector<uint8_t> s;
    put_key(s, "a");
    s.push_back(0x08); /* [a] */
    s.push_back(0x0C); /* close a */
    put_key(s, "late");
    put_int(s, 1);
    s.push_back(0x00);
    teptris_writer *w = teptris_writer_new();
    /* [a] emits the a section; "late = 1" at the ROOT now lands after
     * the sub-table -> ERR_STATE by contract */
    EXPECT_EQ(teptris_writer_feed(w, s.data(), s.size()), TEPTRIS_ERR_STATE);
    char *buf = NULL;
    size_t len = 0;
    EXPECT_EQ(teptris_writer_finish(w, &buf, &len), TEPTRIS_ERR_STATE);
    teptris_writer_free(w);
}

TEST(Writer, MalformedStreams)
{
    /* truncated KEY */
    {
        uint8_t ops[] = {0x01, 0x05, 'a'};
        teptris_writer *w = teptris_writer_new();
        EXPECT_EQ(teptris_writer_feed(w, ops, sizeof ops),
                  TEPTRIS_ERR_ARG);
        teptris_writer_free(w);
    }
    /* truncated STRING length */
    {
        uint8_t ops[] = {0x01, 0x01, 'a', 0x02, 0xFF, 0x00, 0x00, 0x00};
        teptris_writer *w = teptris_writer_new();
        EXPECT_EQ(teptris_writer_feed(w, ops, sizeof ops),
                  TEPTRIS_ERR_ARG);
        teptris_writer_free(w);
    }
    /* unknown opcode */
    {
        uint8_t ops[] = {0x7F, 0x00};
        teptris_writer *w = teptris_writer_new();
        EXPECT_EQ(teptris_writer_feed(w, ops, sizeof ops),
                  TEPTRIS_ERR_ARG);
        teptris_writer_free(w);
    }
    /* unclosed array at finish */
    {
        uint8_t ops[] = {0x01, 0x01, 'a', 0x09, 0x03, 1, 0, 0, 0, 0, 0,
                         0,    0,    0x00};
        teptris_writer *w = teptris_writer_new();
        EXPECT_EQ(teptris_writer_feed(w, ops, sizeof ops), TEPTRIS_OK);
        char *buf = NULL;
        size_t len = 0;
        EXPECT_EQ(teptris_writer_finish(w, &buf, &len), TEPTRIS_ERR_STATE);
        teptris_writer_free(w);
    }
    /* keyless section */
    {
        uint8_t ops[] = {0x08, 0x00};
        teptris_writer *w = teptris_writer_new();
        EXPECT_EQ(teptris_writer_feed(w, ops, sizeof ops),
                  TEPTRIS_ERR_ARG);
        teptris_writer_free(w);
    }
}

TEST(Writer, Empty)
{
    teptris_writer *w = teptris_writer_new();
    uint8_t ops[] = {0x00};
    EXPECT_EQ(teptris_writer_feed(w, ops, 1), TEPTRIS_OK);
    char *buf = NULL;
    size_t len = 0;
    EXPECT_EQ(teptris_writer_finish(w, &buf, &len), TEPTRIS_OK);
    EXPECT_EQ(len, 0u);
    free(buf);
    teptris_writer_free(w);
}

TEST(Writer, DatetimeTextOpEmitsCanonical)
{
    /* the 0x0F text op: the host carries an RFC 3339 literal raw; the
     * engine parses it at decode and emits the same canonical bytes
     * the structured 0x07 op produces */
    std::vector<uint8_t> s;
    put_key(s, "d");
    s.push_back(0x0F); /* DATETIME_TEXT */
    put_span(s, "2026-11-02T10:00:00Z");
    EXPECT_EQ(emit_and_parse(s), "d = 2026-11-02T10:00:00Z\n");
}

TEST(Writer, DatetimeTextNormalizesToCanonical)
{
    /* a ms-precision ISO string (Date.toISOString's shape) parses to
     * fields and re-emits canonical - zero nanoseconds drop the
     * fraction, byte-identical with the structured-op path */
    std::vector<uint8_t> s;
    put_key(s, "d");
    s.push_back(0x0F);
    put_span(s, "2026-11-02T10:00:00.000Z");
    EXPECT_EQ(emit_and_parse(s), "d = 2026-11-02T10:00:00Z\n");
}

TEST(Writer, DatetimeTextRejectsNonDatetime)
{
    /* a charset-passing, shape-invalid literal is ERR_ARG - the
     * host's pre-filter (charset + shape regex) must hold */
    std::vector<uint8_t> s;
    put_key(s, "x");
    s.push_back(0x0F);
    put_span(s, "9999-99-99");
    teptris_writer *w = teptris_writer_new();
    ASSERT_NE(w, nullptr);
    EXPECT_EQ(teptris_writer_feed(w, s.data(), s.size()),
              TEPTRIS_ERR_ARG);
    teptris_writer_free(w);
}

TEST(Writer, DatetimeTextRejectsTruncatedAndTrailing)
{
    std::vector<uint8_t> s;
    put_key(s, "x");
    s.push_back(0x0F);
    put_span(s, "1979-05-27T"); /* shape-prefix only: trailing junk */
    teptris_writer *w = teptris_writer_new();
    ASSERT_NE(w, nullptr);
    EXPECT_EQ(teptris_writer_feed(w, s.data(), s.size()),
              TEPTRIS_ERR_ARG);
    teptris_writer_free(w);
}

TEST(Writer, ChunkedFeedKeepsPendingKeyAcrossCalls)
{
    /* a chunk ending exactly on the KEY op must keep the pending key
     * bytes for the next feed call - the op stream is a stream, not
     * one buffer (the zero-copy pending key copies at the boundary) */
    std::vector<uint8_t> key;
    put_key(key, "a");
    std::vector<uint8_t> value;
    put_int(value, 1);
    value.push_back(0x00);
    teptris_writer *w = teptris_writer_new();
    ASSERT_NE(w, nullptr);
    EXPECT_EQ(teptris_writer_feed(w, key.data(), key.size()), TEPTRIS_OK);
    EXPECT_EQ(teptris_writer_feed(w, value.data(), value.size()),
              TEPTRIS_OK);
    char *buf = NULL;
    size_t len = 0;
    EXPECT_EQ(teptris_writer_finish(w, &buf, &len), TEPTRIS_OK);
    EXPECT_EQ(std::string(buf, len), "a = 1\n");
    free(buf);
    teptris_writer_free(w);
}

TEST(Writer, BasicStringStyleMatchesRubyQuoting)
{
    teptris_emit_options opts = {TEPTRIS_STRING_STYLE_BASIC, TEPTRIS_FLOAT_STYLE_TERSE, {0, 0}};
    std::vector<uint8_t> s;
    put_key(s, "material");
    put_str(s, "clay");
    put_key(s, "quoted");
    put_str(s, "say \"hi\"");
    put_key(s, "apostrophe");
    put_str(s, "it's");
    put_key(s, "lines");
    put_str(s, "a\nb\tc");
    put_key(s, "esc");
    put_str(s, "back\\slash");
    put_key(s, "bad.key");
    put_int(s, 1);
    put_key(s, "sub.key");
    s.push_back(0x08); /* BEGIN-TABLE ["sub.key"] */
    put_key(s, "x");
    put_str(s, "y");
    s.push_back(0x0C); /* CLOSE */
    put_key(s, "arr.key");
    s.push_back(0x0A); /* BEGIN-AOT */
    s.push_back(0x08); /* element BEGIN-TABLE */
    put_key(s, "v");
    put_str(s, "q");
    s.push_back(0x0C); /* CLOSE element */
    s.push_back(0x0C); /* CLOSE AOT */
    std::vector<uint8_t> ops = stream(s);
    teptris_writer *w = teptris_writer_new_ex(&opts);
    ASSERT_NE(w, nullptr);
    EXPECT_EQ(teptris_writer_feed(w, ops.data(), ops.size()), TEPTRIS_OK);
    char *buf = NULL;
    size_t len = 0;
    ASSERT_EQ(teptris_writer_finish(w, &buf, &len), TEPTRIS_OK);
    std::string text(buf, len);
    EXPECT_EQ(text,
              "material = \"clay\"\n"
              "quoted = \"say \\\"hi\\\"\"\n"
              "apostrophe = \"it's\"\n"
              "lines = \"a\\nb\\tc\"\n"
              "esc = \"back\\\\slash\"\n"
              "\"bad.key\" = 1\n"
              "[\"sub.key\"]\n"
              "x = \"y\"\n"
              "[[\"arr.key\"]]\n"
              "v = \"q\"\n");
    teptris_document *doc = parse_ok(text.c_str());
    ASSERT_NE(doc, nullptr);
    teptris_document_free(doc);
    free(buf);
    teptris_writer_free(w);
}

TEST(Writer, DefaultStyleThroughNewEx)
{
    std::vector<uint8_t> s;
    put_key(s, "a");
    put_str(s, "x");
    put_key(s, "bad.key");
    put_int(s, 1);
    std::vector<uint8_t> ops = stream(s);
    teptris_writer *w = teptris_writer_new_ex(NULL);
    ASSERT_NE(w, nullptr);
    EXPECT_EQ(teptris_writer_feed(w, ops.data(), ops.size()), TEPTRIS_OK);
    char *buf = NULL;
    size_t len = 0;
    ASSERT_EQ(teptris_writer_finish(w, &buf, &len), TEPTRIS_OK);
    EXPECT_EQ(std::string(buf, len), "a = 'x'\n'bad.key' = 1\n");
    free(buf);
    teptris_writer_free(w);
}

TEST(Writer, UnknownStringStyleRejected)
{
    teptris_emit_options bad = {(teptris_string_style)99, TEPTRIS_FLOAT_STYLE_TERSE, {0, 0}};
    EXPECT_EQ(teptris_writer_new_ex(&bad), nullptr);
}

namespace {

void put_float(std::vector<uint8_t> &s, double v)
{
    s.push_back(0x04);
    uint64_t u = 0;
    memcpy(&u, &v, 8);
    for (int i = 0; i < 8; i++) {
        s.push_back((uint8_t)(u >> (8 * i)));
    }
}

void put_raw(std::vector<uint8_t> &s, const char *v)
{
    s.push_back(0x10);
    put_span(s, v);
}

teptris_emit_options opts_with(teptris_string_style string_style,
                               teptris_float_style float_style)
{
    teptris_emit_options o;
    memset(&o, 0, sizeof(o));
    o.string_style = string_style;
    o.float_style = float_style;
    return o;
}

} /* namespace */

TEST(Writer, RubyFloatStyleMatchesRubyInspect)
{
    /* expected spellings come from Ruby 4.1.0 Float#inspect; the
     * 1600979497362037.2 row is the decpt-16/17-digit fixed branch */
    static const struct {
        double value;
        const char *text;
    } cases[] = {
        {0.0, "0.0"},
        {-0.0, "-0.0"},
        {1.0, "1.0"},
        {1.5, "1.5"},
        {0.1, "0.1"},
        {1e14, "100000000000000.0"},
        {1e15, "1.0e+15"},
        {999999999999999.0, "999999999999999.0"},
        {1e-4, "0.0001"},
        {1e-5, "1.0e-05"},
        {1.5e-5, "1.5e-05"},
        {9007199254740992.0, "9.007199254740992e+15"},
        {5e-324, "5.0e-324"},
        {1e100, "1.0e+100"},
        {123456789.0, "123456789.0"},
        {1234567890123456.0, "1.234567890123456e+15"},
        {1600979497362037.25, "1600979497362037.2"},
        {1.7976931348623157e308, "1.7976931348623157e+308"},
        {INFINITY, "inf"},
        {-INFINITY, "-inf"},
        {NAN, "nan"},
    };
    teptris_emit_options opts =
        opts_with(TEPTRIS_STRING_STYLE_BASIC, TEPTRIS_FLOAT_STYLE_RUBY);
    teptris_writer *w = teptris_writer_new_ex(&opts);
    ASSERT_NE(w, nullptr);
    std::string expected;
    for (const auto &c : cases) {
        std::vector<uint8_t> s;
        put_key(s, "f");
        put_float(s, c.value);
        std::vector<uint8_t> ops = stream(s);
        ASSERT_EQ(teptris_writer_feed(w, ops.data(), ops.size()), TEPTRIS_OK);
        expected += "f = ";
        expected += c.text;
        expected += "\n";
    }
    char *buf = NULL;
    size_t len = 0;
    ASSERT_EQ(teptris_writer_finish(w, &buf, &len), TEPTRIS_OK);
    EXPECT_EQ(std::string(buf, len), expected);
    free(buf);
    teptris_writer_free(w);
}

TEST(Writer, DefaultFloatStyleIsTerse)
{
    std::vector<uint8_t> s;
    put_key(s, "a");
    put_float(s, 1e16);
    put_key(s, "b");
    put_float(s, 1e-8);
    std::vector<uint8_t> ops = stream(s);
    teptris_writer *w = teptris_writer_new();
    ASSERT_NE(w, nullptr);
    ASSERT_EQ(teptris_writer_feed(w, ops.data(), ops.size()), TEPTRIS_OK);
    char *buf = NULL;
    size_t len = 0;
    ASSERT_EQ(teptris_writer_finish(w, &buf, &len), TEPTRIS_OK);
    EXPECT_EQ(std::string(buf, len), "a = 1e16\nb = 1e-8\n");
    free(buf);
    teptris_writer_free(w);
}

TEST(Writer, UnknownFloatStyleRejected)
{
    teptris_emit_options bad =
        opts_with(TEPTRIS_STRING_STYLE_LITERAL, (teptris_float_style)5);
    EXPECT_EQ(teptris_writer_new_ex(&bad), nullptr);
}

TEST(Writer, RawNumbersEmitLexemesVerbatim)
{
    static const char *lexemes[] = {
        "123456789012345678901234567890",
        "0.15e1",
        "0.123e3",
        "-0.5e0",
        "0x1F",
        "0o17",
        "0b1010_0011",
        "1_000_000",
        "+inf",
        "-nan",
        "3.14e-2",
        "1E5",
    };
    std::vector<uint8_t> s;
    std::string expected;
    int idx = 0;
    for (const char *lex : lexemes) {
        std::string key = "n" + std::to_string(idx++);
        put_key(s, key.c_str());
        put_raw(s, lex);
        expected += key + " = " + lex + "\n";
    }
    std::vector<uint8_t> ops = stream(s);
    teptris_writer *w = teptris_writer_new();
    ASSERT_NE(w, nullptr);
    ASSERT_EQ(teptris_writer_feed(w, ops.data(), ops.size()), TEPTRIS_OK);
    char *buf = NULL;
    size_t len = 0;
    ASSERT_EQ(teptris_writer_finish(w, &buf, &len), TEPTRIS_OK);
    EXPECT_EQ(std::string(buf, len), expected);
    free(buf);
    teptris_writer_free(w);
    /* every lexeme except the out-of-i64 big integer re-parses */
    for (size_t i = 1; i < sizeof(lexemes) / sizeof(lexemes[0]); i++) {
        std::string line = std::string("x = ") + lexemes[i] + "\n";
        teptris_document *doc = parse_ok(line.c_str());
        EXPECT_NE(doc, nullptr);
        if (doc != NULL) {
            teptris_document_free(doc);
        }
    }
    teptris_document *big = NULL;
    std::string bigline = "x = 123456789012345678901234567890\n";
    EXPECT_NE(teptris_parse(bigline.c_str(), bigline.size(), NULL, &big),
              TEPTRIS_OK); /* the raw op carries what i64 cannot */
    if (big != NULL) {
        teptris_document_free(big);
    }
}

TEST(Writer, RawNumbersInsideContainers)
{
    std::vector<uint8_t> s;
    put_key(s, "arr");
    s.push_back(0x09); /* BEGIN-ARRAY */
    put_raw(s, "123456789012345678901234567890");
    put_raw(s, "0.15e1");
    s.push_back(0x0C); /* CLOSE */
    put_key(s, "it");
    s.push_back(0x0B); /* BEGIN-INLINE-TABLE */
    put_key(s, "big");
    put_raw(s, "9999999999999999999999999999999999999999");
    s.push_back(0x0C); /* CLOSE */
    put_key(s, "other");
    put_raw(s, "+inf");
    put_key(s, "t");
    s.push_back(0x08); /* BEGIN-TABLE [t] */
    put_key(s, "d");
    put_raw(s, "0.123e3");
    s.push_back(0x0C); /* CLOSE */
    std::vector<uint8_t> ops = stream(s);
    teptris_writer *w = teptris_writer_new();
    ASSERT_NE(w, nullptr);
    ASSERT_EQ(teptris_writer_feed(w, ops.data(), ops.size()), TEPTRIS_OK);
    char *buf = NULL;
    size_t len = 0;
    ASSERT_EQ(teptris_writer_finish(w, &buf, &len), TEPTRIS_OK);
    EXPECT_EQ(std::string(buf, len),
              "arr = [123456789012345678901234567890, 0.15e1]\n"
              "it = {big = 9999999999999999999999999999999999999999}\n"
              "other = +inf\n"
              "[t]\n"
              "d = 0.123e3\n");
    free(buf);
    teptris_writer_free(w);
}

TEST(Writer, RawNumbersRejectInvalidLexemes)
{
    static const char *bad[] = {
        "",   "1.",   ".5",  "01",     "1__0",  "1_",   "_1",
        "1e", "1e+",  "0x",  "0xG",    "-0x1",  "+0b1", "1 ",
        " 1", "abc",  "1.2.3", "nan1", "0o8",   "0b2",  "--1",
        "1e1e1", "0x_1", "1._0", "1.0e_1", "+", "-", "in", "inf_",
    };
    for (const char *lex : bad) {
        std::vector<uint8_t> s;
        put_key(s, "x");
        put_raw(s, lex);
        std::vector<uint8_t> ops = stream(s);
        teptris_writer *w = teptris_writer_new();
        ASSERT_NE(w, nullptr);
        EXPECT_NE(teptris_writer_feed(w, ops.data(), ops.size()), TEPTRIS_OK)
            << "lexeme: [" << lex << "]";
        char *buf = NULL;
        size_t len = 0;
        EXPECT_NE(teptris_writer_finish(w, &buf, &len), TEPTRIS_OK)
            << "lexeme: [" << lex << "]";
        EXPECT_EQ(buf, nullptr);
        teptris_writer_free(w);
    }
    /* a raw value outside any container still needs a key */
    std::vector<uint8_t> s;
    put_raw(s, "1.5");
    std::vector<uint8_t> ops = stream(s);
    teptris_writer *w = teptris_writer_new();
    ASSERT_NE(w, nullptr);
    EXPECT_EQ(teptris_writer_feed(w, ops.data(), ops.size()), TEPTRIS_ERR_ARG);
    teptris_writer_free(w);
}

TEST(Writer, DrainStreamsIncrementalOutput)
{
    teptris_writer *w = teptris_writer_new();
    ASSERT_NE(w, nullptr);
    char *buf = NULL;
    size_t len = 0;
    EXPECT_EQ(teptris_writer_drain(w, &buf, &len), TEPTRIS_OK);
    EXPECT_EQ(buf, nullptr);
    EXPECT_EQ(len, 0u);

    std::vector<uint8_t> c1;
    put_key(c1, "a");
    put_int(c1, 1);
    std::vector<uint8_t> ops1 = stream(c1);
    ASSERT_EQ(teptris_writer_feed(w, ops1.data(), ops1.size()), TEPTRIS_OK);
    buf = NULL;
    len = 0;
    ASSERT_EQ(teptris_writer_drain(w, &buf, &len), TEPTRIS_OK);
    ASSERT_NE(buf, nullptr);
    EXPECT_EQ(std::string(buf, len), "a = 1\n");
    EXPECT_EQ(buf[len], '\0');
    free(buf);
    EXPECT_EQ(teptris_writer_drain(w, &buf, &len), TEPTRIS_OK);
    EXPECT_EQ(buf, nullptr);
    EXPECT_EQ(len, 0u);

    std::vector<uint8_t> c2;
    put_key(c2, "n");
    put_raw(c2, "123456789012345678901234567890");
    put_key(c2, "arr");
    c2.push_back(0x09); /* BEGIN-ARRAY */
    put_int(c2, 1);
    put_int(c2, 2);
    c2.push_back(0x0C); /* CLOSE */
    std::vector<uint8_t> ops2 = stream(c2);
    ASSERT_EQ(teptris_writer_feed(w, ops2.data(), ops2.size()), TEPTRIS_OK);
    ASSERT_EQ(teptris_writer_drain(w, &buf, &len), TEPTRIS_OK);
    ASSERT_NE(buf, nullptr);
    EXPECT_EQ(std::string(buf, len),
              "n = 123456789012345678901234567890\narr = [1, 2]\n");
    free(buf);

    /* a section split across chunks: header in one, the pending key's
     * value (key held by the writer across the chunk boundary) next */
    std::vector<uint8_t> c3;
    put_key(c3, "t");
    c3.push_back(0x08); /* BEGIN-TABLE [t] */
    put_key(c3, "x");
    c3.push_back(0x00); /* END-OF-CHUNK with the key pending */
    ASSERT_EQ(teptris_writer_feed(w, c3.data(), c3.size()), TEPTRIS_OK);
    ASSERT_EQ(teptris_writer_drain(w, &buf, &len), TEPTRIS_OK);
    ASSERT_NE(buf, nullptr);
    EXPECT_EQ(std::string(buf, len), "[t]\n");
    free(buf);
    std::vector<uint8_t> c4;
    put_str(c4, "y");
    c4.push_back(0x0C); /* CLOSE */
    std::vector<uint8_t> ops4 = stream(c4);
    ASSERT_EQ(teptris_writer_feed(w, ops4.data(), ops4.size()), TEPTRIS_OK);
    ASSERT_EQ(teptris_writer_drain(w, &buf, &len), TEPTRIS_OK);
    ASSERT_NE(buf, nullptr);
    EXPECT_EQ(std::string(buf, len), "x = 'y'\n");
    free(buf);

    /* finish returns an empty tail once everything was drained */
    buf = NULL;
    len = 0;
    ASSERT_EQ(teptris_writer_finish(w, &buf, &len), TEPTRIS_OK);
    ASSERT_NE(buf, nullptr);
    EXPECT_EQ(len, 0u);
    free(buf);
    teptris_writer_free(w);
}

TEST(Writer, DrainReportsStickyError)
{
    teptris_writer *w = teptris_writer_new();
    ASSERT_NE(w, nullptr);
    std::vector<uint8_t> s;
    put_key(s, "a");
    put_int(s, 1);
    s.push_back(0x0C); /* CLOSE with nothing open: ERR_ARG */
    std::vector<uint8_t> ops = stream(s);
    EXPECT_NE(teptris_writer_feed(w, ops.data(), ops.size()), TEPTRIS_OK);
    char *buf = NULL;
    size_t len = 0;
    EXPECT_NE(teptris_writer_drain(w, &buf, &len), TEPTRIS_OK);
    EXPECT_EQ(buf, nullptr);
    EXPECT_EQ(len, 0u);
    EXPECT_EQ(teptris_writer_drain(NULL, &buf, &len), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_writer_drain(w, NULL, &len), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_writer_drain(w, &buf, NULL), TEPTRIS_ERR_ARG);
    teptris_writer_free(w);
}
