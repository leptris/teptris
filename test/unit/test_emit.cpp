#include "teptris/teptris.h"

#include "util.hpp"

TEST(Emit, SimpleGolden)
{
    teptris_document *doc = parse_ok("a = 1\nb = 'x'\n[t]\nc = 2\n");
    ASSERT_NE(doc, nullptr);
    DocGuard g(doc);
    EXPECT_EQ(emit_toml(doc), "a = 1\nb = 'x'\n[t]\nc = 2\n");
}

TEST(Emit, RootKeysBeforeHeaders)
{
    teptris_document *doc = parse_ok("[t]\nc = 2\n");
    ASSERT_NE(doc, nullptr);
    DocGuard g(doc);
    /* a root key added after a header would be invalid input; adding one
     * before is the only order, so re-emission is stable */
    teptris_document *doc2 = parse_ok("root = true\n[t]\nc = 2\n");
    ASSERT_NE(doc2, nullptr);
    DocGuard g2(doc2);
    EXPECT_EQ(emit_toml(doc2), "root = true\n[t]\nc = 2\n");
}

TEST(Emit, ArrayOfTablesGolden)
{
    teptris_document *doc = parse_ok("[[a]]\nx = 1\n[[a]]\nx = 2\n");
    ASSERT_NE(doc, nullptr);
    DocGuard g(doc);
    EXPECT_EQ(emit_toml(doc), "[[a]]\nx = 1\n[[a]]\nx = 2\n");
}

TEST(Emit, NestedSubtableOfAotGolden)
{
    teptris_document *doc = parse_ok("[[a]]\nx = 1\n[a.b]\ny = 2\n");
    ASSERT_NE(doc, nullptr);
    DocGuard g(doc);
    EXPECT_EQ(emit_toml(doc), "[[a]]\nx = 1\n[a.b]\ny = 2\n");
}

TEST(Emit, InlineAndArraysGolden)
{
    teptris_document *doc = parse_ok("a = [1, 2]\np = {x = 1}\n");
    ASSERT_NE(doc, nullptr);
    DocGuard g(doc);
    EXPECT_EQ(emit_toml(doc), "a = [1, 2]\np = {x = 1}\n");
}

TEST(Emit, KeyQuoting)
{
    teptris_document *doc = parse_ok("'a.b' = 1\n\"it's\" = 2\n\"a\\tb\" = 3\n");
    ASSERT_NE(doc, nullptr);
    DocGuard g(doc);
    EXPECT_EQ(emit_toml(doc), "'a.b' = 1\n\"it's\" = 2\n'a\tb' = 3\n");
}

TEST(Emit, LiteralWithSingleQuoteNeedsBasic)
{
    teptris_document *doc = parse_ok("s = \"it's\"\n");
    ASSERT_NE(doc, nullptr);
    DocGuard g(doc);
    /* literal form cannot hold a single quote → basic */
    EXPECT_EQ(emit_toml(doc), "s = \"it's\"\n");
}

TEST(Emit, StringsNeedingBasicForm)
{
    teptris_document *doc = parse_ok("s = \"line1\\nline2 'quoted'\"\n");
    ASSERT_NE(doc, nullptr);
    DocGuard g(doc);
    /* contains ' → basic-escaped */
    EXPECT_EQ(emit_toml(doc), "s = \"line1\\nline2 'quoted'\"\n");
}

TEST(Emit, DateTimeCanonicalization)
{
    teptris_document *doc = parse_ok("a = 1979-05-27T07:32:00+00:00\n");
    ASSERT_NE(doc, nullptr);
    DocGuard g(doc);
    EXPECT_EQ(emit_toml(doc), "a = 1979-05-27T07:32:00Z\n");

    teptris_document *doc2 = parse_ok("a = 1979-05-27T07:32:00+07:30\n");
    ASSERT_NE(doc2, nullptr);
    DocGuard g2(doc2);
    EXPECT_EQ(emit_toml(doc2), "a = 1979-05-27T07:32:00+07:30\n");
}

TEST(Emit, IntegerRadixNormalization)
{
    teptris_document *doc = parse_ok("h = 0xFF\no = 0o10\nb = 0b101\n");
    ASSERT_NE(doc, nullptr);
    DocGuard g(doc);
    EXPECT_EQ(emit_toml(doc), "h = 255\no = 8\nb = 5\n");
}

TEST(Emit, FloatNotation)
{
    struct {
        const char *in;
        const char *out;
    } cases[] = {
        {"a = 1.0", "a = 1.0\n"},
        {"a = 0.5", "a = 0.5\n"},
        {"a = 3.14", "a = 3.14\n"},
        {"a = 100000.0", "a = 100000.0\n"},
        {"a = 0.0025", "a = 0.0025\n"},
        {"a = 1e20", "a = 1e20\n"},
        {"a = 1e-20", "a = 1e-20\n"},
        {"a = 5e-324", "a = 5e-324\n"},
        {"a = -2.5e-3", "a = -0.0025\n"},
        {"a = 1e308", "a = 1e308\n"},
        {"a = 224617.445991228", "a = 224617.445991228\n"},
    };
    for (auto &c : cases) {
        teptris_document *doc = parse_ok(c.in);
        ASSERT_NE(doc, nullptr);
        DocGuard g(doc);
        EXPECT_EQ(emit_toml(doc), c.out) << "input: " << c.in;
        /* every emitted float must roundtrip bit-exactly */
        std::string re = emit_toml(doc);
        teptris_document *d2 = nullptr;
        ASSERT_EQ(parse_status(re, &d2), TEPTRIS_OK);
        DocGuard g2(d2);
        double v1 = 0, v2 = 0;
        teptris_node_float(get(teptris_document_root(doc), "a"), &v1);
        teptris_node_float(get(teptris_document_root(d2), "a"), &v2);
        EXPECT_EQ(memcmp(&v1, &v2, sizeof(double)), 0) << "input: " << c.in;
    }
}

TEST(Emit, RoundtripProperty)
{
    const char *corpus[] = {
        "a = 1",
        "a = [1, 2, 3]\nb = {x = 1, y = [true, false]}",
        "s = \"esc \\\" \\\\ \\u00e9 \\n\"\nl = 'literal'",
        "[a.b.c]\nx = 0.5\n[a]\ny = inf",
        "[[t]]\nx = 1\n[t.s]\ny = 2\n[[t]]\nx = 3",
        "d = 1979-05-27T07:32:00.5Z\ndt = 07:32:00\ndd = 1979-05-27",
        "'weird key' = 1\n\"k\\ty\" = 2",
        "neg = -9223372036854775808\npos = 9223372036854775807\nf = -0.0",
        "nested = [{a = 1}, {b = [{c = 2}]}]",
        "empty_t = {}\nempty_a = []",
    };
    for (const char *in : corpus) {
        teptris_document *d1 = parse_ok(in);
        ASSERT_NE(d1, nullptr);
        DocGuard g1(d1);
        std::string json1 = emit_json(d1);
        std::string toml1 = emit_toml(d1);

        teptris_document *d2 = nullptr;
        ASSERT_EQ(parse_status(toml1, &d2), TEPTRIS_OK) << "reparse of: " << toml1;
        DocGuard g2(d2);
        EXPECT_TRUE(teptris_test::json_semantically_equal(emit_json(d2), json1))
            << "roundtrip json for: " << in << "\n  got: " << emit_json(d2)
            << "\n  want: " << json1;

        std::string toml2 = emit_toml(d2);
        EXPECT_EQ(toml2, toml1) << "byte stability for: " << in;
    }
}

TEST(Emit, EmptyDocumentEmitsEmpty)
{
    teptris_document *doc = parse_ok("");
    ASSERT_NE(doc, nullptr);
    DocGuard g(doc);
    EXPECT_EQ(emit_toml(doc), "");
    EXPECT_EQ(emit_json(doc), "{}");
}

TEST(Emit, EmittedTomlAlwaysReparses)
{
    /* Every string the parser accepts must re-parse after emission;
     * exercised over the corpus above plus tricky scalar forms. */
    const char *corpus[] = {
        "u = \"\\U0001F600 \\u0000\"",
        "ml = '''\nmulti\nline'''",
        "mbs = \"\"\"\nfold \\\n  here\"\"\"",
        "x = 1e308\ny = 5e-324\nz = -1.7976931348623157e308",
        "t = 1979-05-27T07:32:00.999999999-00:00",
    };
    for (const char *in : corpus) {
        teptris_document *d1 = parse_ok(in);
        ASSERT_NE(d1, nullptr);
        DocGuard g1(d1);
        std::string toml1 = emit_toml(d1);
        teptris_document *d2 = nullptr;
        ASSERT_EQ(parse_status(toml1, &d2), TEPTRIS_OK) << "reparse of: " << toml1;
        DocGuard g2(d2);
        EXPECT_TRUE(teptris_test::json_semantically_equal(emit_json(d2),
                                                          emit_json(d1)))
            << in;
    }
}

/* ---- natural-JSON emit (#101 v1) -------------------------------- */

TEST(EmitJsonNatural, ScalarsAndContainers)
{
    teptris_document *doc = nullptr;
    /* the doc's key views point into the parse input: the string
     * must outlive the document (temporaries dangle) */
    std::string src =
        "s = \"x\\\"y\"\ni = 42\nf = 1.5\nb = true\n"
        "[t]\nk = 1.5\narr = [1, \"two\"]\n";
    ASSERT_EQ(parse_status(src, &doc), TEPTRIS_OK);
    DocGuard g(doc);
    EXPECT_EQ(emit_json_natural(doc),
              "{\"s\":\"x\\\"y\",\"i\":42,\"f\":1.5,\"b\":true,"
              "\"t\":{\"k\":1.5,\"arr\":[1,\"two\"]}}");
}

TEST(EmitJsonNatural, DatetimesRenderAsRfc3339Strings)
{
    teptris_document *doc = nullptr;
    std::string src =
        "o = 1979-05-27T07:32:00-07:00\n"
        "l = 1979-05-27T07:32:00\n"
        "d = 1979-05-27\nt = 07:32:00\n";
    ASSERT_EQ(parse_status(src, &doc), TEPTRIS_OK);
    DocGuard g(doc);
    EXPECT_EQ(emit_json_natural(doc),
              "{\"o\":\"1979-05-27T07:32:00-07:00\","
              "\"l\":\"1979-05-27T07:32:00\","
              "\"d\":\"1979-05-27\",\"t\":\"07:32:00\"}");
}

TEST(EmitJsonNatural, NonFiniteFloatsBecomeNull)
{
    teptris_document *doc = nullptr;
    std::string src = "a = nan\nb = inf\nc = -inf\n";
    ASSERT_EQ(parse_status(src, &doc), TEPTRIS_OK);
    DocGuard g(doc);
    EXPECT_EQ(emit_json_natural(doc),
              "{\"a\":null,\"b\":null,\"c\":null}");
}

TEST(EmitJsonNatural, EmptyDocumentIsEmptyObject)
{
    teptris_document *doc = nullptr;
    std::string src;
    ASSERT_EQ(parse_status(src, &doc), TEPTRIS_OK);
    DocGuard g(doc);
    EXPECT_EQ(emit_json_natural(doc), "{}");
}

TEST(EmitJsonNatural, RoundTripsThroughConformanceJsonSemantics)
{
    /* natural and conformance emits must describe the SAME tree:
     * key sets and ordering agree even though value shapes differ */
    teptris_document *doc = nullptr;
    std::string src = "a = 1\n[t]\nb = [2, 3.5]\n";
    ASSERT_EQ(parse_status(src, &doc), TEPTRIS_OK);
    DocGuard g(doc);
    EXPECT_EQ(emit_json_natural(doc),
              "{\"a\":1,\"t\":{\"b\":[2,3.5]}}");
    EXPECT_EQ(emit_json(doc),
              "{\"a\":{\"type\":\"integer\",\"value\":\"1\"},"
              "\"t\":{\"b\":["
              "{\"type\":\"integer\",\"value\":\"2\"},"
              "{\"type\":\"float\",\"value\":\"3.5\"}]}}");
}

TEST(Emit, CanonicalReferenceArtifact)
{
    /* E6: the checked-in golden is the emitter's fixed point - parse
     * it, re-emit, and the bytes must equal the checked-in file. A
     * diff means the canonical form CHANGED (a spec event). */
    FILE *f = fopen(TEPTRIS_SOURCE_DIR "/test/golden/canonical.toml", "rb");
    ASSERT_NE(f, nullptr);
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::string golden((size_t)len, '\0');
    size_t rd = fread(golden.data(), 1, (size_t)len, f);
    fclose(f);
    ASSERT_GT(rd, 0u);

    teptris_document *doc = parse_ok(golden.c_str());
    ASSERT_NE(doc, nullptr);
    DocGuard g(doc);
    char *out = nullptr;
    size_t outlen = 0;
    ASSERT_EQ(teptris_document_emit(doc, &out, &outlen), TEPTRIS_OK);
    std::string reemitted(out, outlen);
    free(out);
    EXPECT_EQ(reemitted, golden);
}

TEST(Emit, BasicStringStyleMatchesRubyQuoting)
{
    teptris_document *doc = parse_ok(
        "material = 'clay'\n"
        "quoted = 'say \"hi\"'\n"
        "apostrophe = \"it's\"\n"
        "lines = \"a\\nb\\tc\"\n"
        "esc = 'back\\slash'\n"
        "ctrl = \"\\u0001\"\n"
        "del = \"\\u007F\"\n"
        "arr = ['a', \"b'c\"]\n"
        "it = { s = 'x' }\n");
    ASSERT_NE(doc, nullptr);
    DocGuard g(doc);
    teptris_emit_options opts = {TEPTRIS_STRING_STYLE_BASIC, TEPTRIS_FLOAT_STYLE_TERSE, {0, 0}};
    std::string basic = emit_toml_ex(doc, &opts);
    EXPECT_EQ(basic,
              "material = \"clay\"\n"
              "quoted = \"say \\\"hi\\\"\"\n"
              "apostrophe = \"it's\"\n"
              "lines = \"a\\nb\\tc\"\n"
              "esc = \"back\\\\slash\"\n"
              "ctrl = \"\\u0001\"\n"
              "del = \"\\u007F\"\n"
              "arr = [\"a\", \"b'c\"]\n"
              "it = {s = \"x\"}\n");
    /* default output is unchanged by the option's existence */
    EXPECT_EQ(emit_toml(doc),
              "material = 'clay'\n"
              "quoted = 'say \"hi\"'\n"
              "apostrophe = \"it's\"\n"
              "lines = \"a\\nb\\tc\"\n"
              "esc = 'back\\slash'\n"
              "ctrl = \"\\u0001\"\n"
              "del = \"\\u007F\"\n"
              "arr = ['a', \"b'c\"]\n"
              "it = {s = 'x'}\n");
    /* the basic output parses back to the same document */
    teptris_document *doc2 = parse_ok(basic);
    ASSERT_NE(doc2, nullptr);
    DocGuard g2(doc2);
    EXPECT_EQ(emit_toml(doc2), emit_toml(doc));
}

TEST(Emit, BasicStringStyleQuotesNonBareKeys)
{
    teptris_document *doc =
        parse_ok("'a.b' = 1\n\"k\\ty\" = 2\n['tbl x']\nz = 'v'\n");
    ASSERT_NE(doc, nullptr);
    DocGuard g(doc);
    teptris_emit_options opts = {TEPTRIS_STRING_STYLE_BASIC, TEPTRIS_FLOAT_STYLE_TERSE, {0, 0}};
    EXPECT_EQ(emit_toml_ex(doc, &opts),
              "\"a.b\" = 1\n"
              "\"k\\ty\" = 2\n"
              "[\"tbl x\"]\n"
              "z = \"v\"\n");
    EXPECT_EQ(emit_toml(doc),
              "'a.b' = 1\n"
              "'k\ty' = 2\n"
              "['tbl x']\n"
              "z = 'v'\n");
}

TEST(Emit, NullOptionsAreTheDefault)
{
    teptris_document *doc = parse_ok("a = 'x'\nb = \"it's\"\n");
    ASSERT_NE(doc, nullptr);
    DocGuard g(doc);
    teptris_emit_options lit = {TEPTRIS_STRING_STYLE_LITERAL, TEPTRIS_FLOAT_STYLE_TERSE, {0, 0}};
    EXPECT_EQ(emit_toml_ex(doc, NULL), emit_toml(doc));
    EXPECT_EQ(emit_toml_ex(doc, &lit), emit_toml(doc));
}

static_assert(sizeof(teptris_emit_options) == 16,
              "float_style reuses a reserved slot: the struct size and ABI "
              "layout are unchanged");

TEST(Emit, RubyFloatStyleMatchesRubyInspect)
{
    teptris_document *doc = parse_ok(
        "a = 1e15\n"
        "b = 0.0001\n"
        "c = 1.5e-5\n"
        "d = 1e14\n"
        "e = 5e-324\n"
        "f = 0.1\n"
        "g = 9007199254740992.0\n"
        "h = inf\n"
        "i = -inf\n"
        "j = nan\n"
        "k = -0.0\n"
        "arr = [1e16, 0.00001]\n"
        "it = {x = 1e15}\n");
    ASSERT_NE(doc, nullptr);
    DocGuard g(doc);
    teptris_emit_options opts = {
        TEPTRIS_STRING_STYLE_BASIC, TEPTRIS_FLOAT_STYLE_RUBY, {0, 0}};
    EXPECT_EQ(emit_toml_ex(doc, &opts),
              "a = 1.0e+15\n"
              "b = 0.0001\n"
              "c = 1.5e-05\n"
              "d = 100000000000000.0\n"
              "e = 5.0e-324\n"
              "f = 0.1\n"
              "g = 9.007199254740992e+15\n"
              "h = inf\n"
              "i = -inf\n"
              "j = nan\n"
              "k = -0.0\n"
              "arr = [1.0e+16, 1.0e-05]\n"
              "it = {x = 1.0e+15}\n");
    /* default output keeps the terse spelling */
    EXPECT_EQ(emit_toml(doc),
              "a = 1000000000000000.0\n"
              "b = 0.0001\n"
              "c = 0.000015\n"
              "d = 100000000000000.0\n"
              "e = 5e-324\n"
              "f = 0.1\n"
              "g = 9007199254740992.0\n"
              "h = inf\n"
              "i = -inf\n"
              "j = nan\n"
              "k = -0.0\n"
              "arr = [1e16, 0.00001]\n"
              "it = {x = 1000000000000000.0}\n");
    /* the Ruby-styled output parses back to the same document */
    teptris_document *doc2 = parse_ok(emit_toml_ex(doc, &opts));
    ASSERT_NE(doc2, nullptr);
    DocGuard g2(doc2);
    EXPECT_EQ(emit_toml(doc2), emit_toml(doc));
}

TEST(Emit, RejectsUnknownFloatStyle)
{
    teptris_document *doc = parse_ok("a = 1.0\n");
    ASSERT_NE(doc, nullptr);
    DocGuard g(doc);
    teptris_emit_options bad = {
        TEPTRIS_STRING_STYLE_LITERAL, (teptris_float_style)5, {0, 0}};
    char *buf = NULL;
    size_t len = 0;
    EXPECT_EQ(teptris_document_emit_ex(doc, &bad, &buf, &len),
              TEPTRIS_ERR_ARG);
    EXPECT_EQ(buf, nullptr);
}

TEST(Emit, RejectsUnknownStringStyle)
{
    teptris_document *doc = parse_ok("a = 1\n");
    ASSERT_NE(doc, nullptr);
    DocGuard g(doc);
    teptris_emit_options bad = {(teptris_string_style)7, TEPTRIS_FLOAT_STYLE_TERSE, {0, 0}};
    char *buf = NULL;
    size_t len = 0;
    EXPECT_EQ(teptris_document_emit_ex(doc, &bad, &buf, &len),
              TEPTRIS_ERR_ARG);
    EXPECT_EQ(buf, nullptr);
}
