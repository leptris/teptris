#include <cstring>
#include <string>

#include "teptris/teptris.h"

#include "util.hpp"

/* TEPTRIS_OPT_STRICT_TOML_1_0: reject the constructs TOML 1.1
 * legalized so the document is portable to a 1.0-only implementation. */
static teptris_status parse_mode(const std::string &toml, bool strict,
                                 teptris_document **doc)
{
    teptris_options opts;
    memset(&opts, 0, sizeof(opts));
    opts.flags = strict ? TEPTRIS_OPT_STRICT_TOML_1_0 : 0u;
    return teptris_parse(toml.data(), toml.size(), &opts, doc);
}

static bool expects_message(teptris_document *doc, const char *needle)
{
    const teptris_error *e = teptris_document_error(doc);
    return e != nullptr && e->message != nullptr &&
           strstr(e->message, needle) != nullptr;
}

TEST(StrictToml10, Escapes)
{
    const std::string esc = "s = \"\\e\"\n";
    teptris_document *doc = nullptr;
    EXPECT_EQ(parse_mode(esc, false, &doc), TEPTRIS_OK);
    teptris_document_free(doc);

    EXPECT_EQ(parse_mode(esc, true, &doc), TEPTRIS_ERR_SYNTAX);
    EXPECT_TRUE(expects_message(doc, "\\e escape is TOML 1.1"));
    teptris_document_free(doc);

    const std::string hex = "s = \"\\x41\"\n";
    EXPECT_EQ(parse_mode(hex, false, &doc), TEPTRIS_OK);
    teptris_document_free(doc);

    EXPECT_EQ(parse_mode(hex, true, &doc), TEPTRIS_ERR_SYNTAX);
    EXPECT_TRUE(expects_message(doc, "\\xNN escape is TOML 1.1"));
    teptris_document_free(doc);

    /* the 1.0 escapes stay valid in strict mode */
    EXPECT_EQ(parse_mode("s = \"a\\tb\\u0041\\n\"\n", true, &doc), TEPTRIS_OK);
    teptris_document_free(doc);
}

TEST(StrictToml10, OptionalSeconds)
{
    const char *shapes[] = {
        "t = 07:32\n",
        "dt = 1979-05-27T07:32Z\n",
        "dt = 1979-05-27T07:32\n",
        "dt = 1979-05-27 07:32+01:00\n",
    };
    for (const char *input : shapes) {
        const std::string toml(input);
        teptris_document *doc = nullptr;
        EXPECT_EQ(parse_mode(toml, false, &doc), TEPTRIS_OK) << input;
        teptris_document_free(doc);
        EXPECT_EQ(parse_mode(toml, true, &doc), TEPTRIS_ERR_SYNTAX) << input;
        EXPECT_TRUE(expects_message(doc, "seconds are required in TOML 1.0"))
            << input;
        teptris_document_free(doc);
    }

    /* full seconds are valid in both modes */
    const char *full[] = {
        "t = 07:32:00\n",
        "dt = 1979-05-27T07:32:00Z\n",
        "dt = 1979-05-27T07:32:00.999999\n",
        "d = 1979-05-27\n",
    };
    for (const char *input : full) {
        teptris_document *doc = nullptr;
        EXPECT_EQ(parse_mode(std::string(input), true, &doc), TEPTRIS_OK)
            << input;
        teptris_document_free(doc);
    }
}

TEST(StrictToml10, InlineTables)
{
    const char *strict_invalid[] = {
        "a = { x = 1,\n y = 2 }\n",       /* newline between members */
        "a = { x = 1 # comment\n }\n",    /* comment inside */
        "a = { x = 1,\r\n y = 2 }\n",     /* CRLF newline */
        "a = { x = 1, y = 2, }\n",        /* trailing comma */
    };
    for (const char *input : strict_invalid) {
        const std::string toml(input);
        teptris_document *doc = nullptr;
        EXPECT_EQ(parse_mode(toml, false, &doc), TEPTRIS_OK) << input;
        teptris_document_free(doc);
        EXPECT_EQ(parse_mode(toml, true, &doc), TEPTRIS_ERR_SYNTAX) << input;
        teptris_document_free(doc);
    }

    /* the exact strict messages */
    teptris_document *doc = nullptr;
    EXPECT_EQ(parse_mode("a = { x = 1,\n y = 2 }\n", true, &doc),
              TEPTRIS_ERR_SYNTAX);
    EXPECT_TRUE(expects_message(doc, "newline or comment in an inline table"));
    teptris_document_free(doc);
    EXPECT_EQ(parse_mode("a = { x = 1, }\n", true, &doc), TEPTRIS_ERR_SYNTAX);
    EXPECT_TRUE(expects_message(doc, "trailing comma in an inline table"));
    teptris_document_free(doc);

    /* 1.0-valid inline tables are untouched */
    const char *valid[] = {
        "a = {}\n",
        "a = { x = 1, y = 2 }\n",
        "a = { x = { y = 1 }, z = [1, 2,] }\n", /* arrays stay lenient */
    };
    for (const char *input : valid) {
        teptris_document *doc2 = nullptr;
        EXPECT_EQ(parse_mode(std::string(input), true, &doc2), TEPTRIS_OK)
            << input;
        teptris_document_free(doc2);
    }
}

TEST(StrictToml10, ArraysStayLenient)
{
    const char *input = "a = [\n  1, # c\n  2,\n]\n";
    teptris_document *doc = nullptr;
    EXPECT_EQ(parse_mode(std::string(input), true, &doc), TEPTRIS_OK);
    teptris_document_free(doc);
}

TEST(StrictToml10, OneZeroDocumentIdenticalInBothModes)
{
    const std::string toml =
        "title = \"x\"\n"
        "[owner]\n"
        "name = \"y\"\n"
        "when = 1979-05-27T07:32:00Z\n"
        "tbl = { a = 1, b = [1, 2] }\n";
    teptris_document *a = nullptr;
    teptris_document *b = nullptr;
    ASSERT_EQ(parse_mode(toml, false, &a), TEPTRIS_OK);
    ASSERT_EQ(parse_mode(toml, true, &b), TEPTRIS_OK);
    EXPECT_EQ(emit_json(a), emit_json(b));
    EXPECT_EQ(emit_json_natural(a), emit_json_natural(b));
    teptris_document_free(a);
    teptris_document_free(b);
}

TEST(StrictToml10, BatchHonorsStrictFlag)
{
    const std::string ok = "a = 1\n";
    const std::string bad = "t = 07:32\n";
    const char *data[] = {ok.data(), bad.data()};
    size_t lens[] = {ok.size(), bad.size()};
    teptris_document *docs[2] = {nullptr, nullptr};
    teptris_status sts[2] = {TEPTRIS_OK, TEPTRIS_OK};
    teptris_options opts;
    memset(&opts, 0, sizeof(opts));
    opts.flags = TEPTRIS_OPT_STRICT_TOML_1_0;
    EXPECT_EQ(teptris_parse_batch(data, lens, 2, &opts, docs, sts), TEPTRIS_OK);
    EXPECT_EQ(sts[0], TEPTRIS_OK);
    EXPECT_EQ(sts[1], TEPTRIS_ERR_SYNTAX);
    teptris_document_free(docs[0]);
    teptris_document_free(docs[1]);
}
