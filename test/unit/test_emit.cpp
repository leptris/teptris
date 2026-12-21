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

/* teptris_emit_options.basic_strings (#100): ordinary string values emit
 * as basic ("double-quoted") strings - the toml-rb shape - while the
 * default keeps the literal ('single-quoted') form. */
TEST(Emit, BasicStringsOption)
{
    teptris_document *doc = parse_ok("a = 'clay'\nq = 'say \"hi\"'\n[t]\ns = 'x'\n");
    ASSERT_NE(doc, nullptr);
    DocGuard g(doc);
    /* default: literal where possible (unchanged) */
    EXPECT_EQ(emit_toml(doc), "a = 'clay'\nq = 'say \"hi\"'\n[t]\ns = 'x'\n");

    teptris_emit_options opts;
    memset(&opts, 0, sizeof opts);
    opts.size = sizeof opts;
    opts.basic_strings = 1;
    char *buf = nullptr;
    size_t len = 0;
    ASSERT_EQ(teptris_document_emit_ex(doc, &opts, &buf, &len), TEPTRIS_OK);
    std::string out(buf, len);
    free(buf);
    EXPECT_EQ(out, "a = \"clay\"\nq = \"say \\\"hi\\\"\"\n[t]\ns = \"x\"\n");

    /* the basic form re-parses to the same values and defaults back */
    teptris_document *back = parse_ok(out);
    ASSERT_NE(back, nullptr);
    DocGuard g2(back);
    EXPECT_EQ(emit_toml(back), emit_toml(doc));

    /* opts == NULL is the default path */
    buf = nullptr;
    len = 0;
    ASSERT_EQ(teptris_document_emit_ex(doc, nullptr, &buf, &len), TEPTRIS_OK);
    EXPECT_EQ(std::string(buf, len), emit_toml(doc));
    free(buf);

    /* size-versioned: a struct ending before the field ignores it */
    teptris_emit_options old_shape;
    memset(&old_shape, 0, sizeof old_shape);
    old_shape.size = 4; /* covers only `size` */
    old_shape.basic_strings = 1;
    buf = nullptr;
    len = 0;
    ASSERT_EQ(teptris_document_emit_ex(doc, &old_shape, &buf, &len), TEPTRIS_OK);
    EXPECT_EQ(std::string(buf, len), emit_toml(doc));
    free(buf);
}

TEST(Emit, BasicStringsEscapesControls)
{
    teptris_document *doc = parse_ok("k = \"tab\\tnew\\nline\"\n");
    ASSERT_NE(doc, nullptr);
    DocGuard g(doc);
    teptris_emit_options opts;
    memset(&opts, 0, sizeof opts);
    opts.size = sizeof opts;
    opts.basic_strings = 1;
    char *buf = nullptr;
    size_t len = 0;
    ASSERT_EQ(teptris_document_emit_ex(doc, &opts, &buf, &len), TEPTRIS_OK);
    EXPECT_EQ(std::string(buf, len), "k = \"tab\\tnew\\nline\"\n");
    free(buf);
}
