/* Engine path lookup and node statement spans (issue #259):
 * teptris_document_lookup, teptris_node_lookup and
 * teptris_document_node_span. One path grammar: bare, basic (escapes
 * decoded) and literal key components, decimal array indices, whitespace
 * around components/dots, empty path = the starting node. */
#include <cstring>
#include <string>
#include <vector>

#include "teptris/teptris.h"

#include "util.hpp"

namespace {

const std::string main_src = R"TOML(title = "demo"
"quoted.key" = 1
'lit.key' = 2
"esc\tape" = 3
"uni\u00e9" = 4
"esc\e" = 6
"x\x41" = 7
"a.b".c = 8
"" = 5

[owner]
name = "x"
plain = [10, 20, 30]
nested = { k = 1, arr = [4, 5] }

[owner.sub]
deep = 7

[tables]
0 = "zero"
01 = "oh-one"
-1 = "neg"

[[items]]
sku = "A"
tags = ["x", "y"]
meta = { weight = 1 }

[[items]]
sku = "B"
tags = ["z"]
meta = { weight = 2 }
)TOML";

const teptris_node* lookup_ok(teptris_document* doc, const std::string& path) {
    const teptris_node* n = nullptr;
    EXPECT_EQ(teptris_document_lookup(doc, path.data(), path.size(), &n), TEPTRIS_OK) << path;
    return n;
}

void expect_lookup_status(teptris_document* doc, const std::string& path, teptris_status want) {
    const teptris_node* n = teptris_document_root(doc);
    EXPECT_NE(n, nullptr);
    EXPECT_EQ(teptris_document_lookup(doc, path.data(), path.size(), &n), want) << path;
    if (want != TEPTRIS_OK) {
        EXPECT_EQ(n, nullptr) << path;
    }
}

void expect_int(teptris_document* doc, const std::string& path, int64_t want) {
    const teptris_node* n = lookup_ok(doc, path);
    ASSERT_NE(n, nullptr) << path;
    ASSERT_EQ(teptris_node_kind(n), TEPTRIS_INTEGER) << path;
    int64_t v = 0;
    ASSERT_EQ(teptris_node_integer(n, &v), TEPTRIS_OK) << path;
    EXPECT_EQ(v, want) << path;
}

void expect_string(teptris_document* doc, const std::string& path, const std::string& want) {
    const teptris_node* n = lookup_ok(doc, path);
    ASSERT_NE(n, nullptr) << path;
    ASSERT_EQ(teptris_node_kind(n), TEPTRIS_STRING) << path;
    teptris_view v;
    ASSERT_EQ(teptris_node_string(n, &v), TEPTRIS_OK) << path;
    EXPECT_EQ(std::string(v.ptr, v.len), want) << path;
}

std::string span_slice(const std::string& src, teptris_document* doc, const std::string& path) {
    const teptris_node* n = lookup_ok(doc, path);
    EXPECT_NE(n, nullptr) << path;
    if (n == nullptr) {
        return "<no-node>";
    }
    size_t s = 111, e = 222;
    teptris_status st = teptris_document_node_span(doc, n, &s, &e);
    EXPECT_EQ(st, TEPTRIS_OK) << path;
    if (st != TEPTRIS_OK) {
        return "<no-span>";
    }
    EXPECT_LE(s, e) << path;
    EXPECT_LE(e, src.size()) << path;
    return src.substr(s, e - s);
}

void expect_span_status(teptris_document* doc, const teptris_node* node, teptris_status want) {
    size_t s = 111, e = 222;
    EXPECT_EQ(teptris_document_node_span(doc, node, &s, &e), want);
    if (want != TEPTRIS_OK) {
        EXPECT_EQ(s, 0u);
        EXPECT_EQ(e, 0u);
    }
}

struct Doc {
    teptris_document* d;
    explicit Doc(teptris_document* doc) : d(doc) {}
    ~Doc() {
        teptris_document_free(d);
    }
};

} // namespace

TEST(Lookup, BareQuotedLiteralAndEscapedKeys) {
    Doc d(parse_ok(main_src));
    ASSERT_NE(d.d, nullptr);

    expect_string(d.d, "title", "demo");
    expect_string(d.d, "\"title\"", "demo"); /* basic string component */
    expect_string(d.d, "'title'", "demo");   /* literal string component */
    expect_int(d.d, "\"quoted.key\"", 1);    /* dot inside a quoted key */
    expect_int(d.d, "'quoted.key'", 1);
    expect_lookup_status(d.d, "quoted.key", TEPTRIS_ERR_STATE);
    expect_int(d.d, "'lit.key'", 2);
    expect_int(d.d, "\"esc\\tape\"", 3);           /* \t decoded */
    expect_int(d.d, std::string("'esc\tape'"), 3); /* raw tab literal */
    expect_int(d.d, "\"uni\\u00e9\"", 4);          /* \u decoded to UTF-8 */
    expect_int(d.d, "\"uni\xC3\xA9\"", 4);         /* raw UTF-8 basic */
    expect_int(d.d, "'uni\xC3\xA9'", 4);           /* raw UTF-8 literal */
    expect_int(d.d, "\"esc\\e\"", 6);              /* TOML 1.1 \e */
    expect_int(d.d, "\"x\\x41\"", 7);              /* TOML 1.1 \xNN */
    expect_int(d.d, "\"a.b\".c", 8);               /* quoted component then bare dot */
    expect_int(d.d, "''", 5);                      /* empty literal-quoted key */
    expect_int(d.d, "\"\"", 5);                    /* empty basic-quoted key */
}

TEST(Lookup, DottedPathsAndWhitespace) {
    Doc d(parse_ok(main_src));
    ASSERT_NE(d.d, nullptr);

    expect_string(d.d, "owner.name", "x");
    expect_int(d.d, "owner.sub.deep", 7);
    expect_int(d.d, "owner . sub . deep", 7);
    expect_string(d.d, "  owner.name  ", "x");
    expect_int(d.d, "\towner\t.\tplain\t.\t1\t", 20);
    expect_int(d.d, "items.0.meta.weight", 1);
    expect_int(d.d, "items.1.meta.weight", 2);
    /* a table member literally named "-1" is a bare key */
    expect_string(d.d, "tables.-1", "neg");
    expect_string(d.d, "tables.0", "zero");
    expect_string(d.d, "tables.01", "oh-one");
}

TEST(Lookup, ArrayIndicesAndArraysOfTables) {
    Doc d(parse_ok(main_src));
    ASSERT_NE(d.d, nullptr);

    expect_int(d.d, "owner.plain.0", 10);
    expect_int(d.d, "owner.plain.1", 20);
    expect_int(d.d, "owner.plain.2", 30);
    expect_int(d.d, "owner.plain.01", 20); /* leading zero: decimal 1 */
    expect_int(d.d, "owner.nested.arr.1", 5);
    expect_string(d.d, "items.0.sku", "A");
    expect_string(d.d, "items.1.sku", "B");
    expect_string(d.d, "items.0.tags.1", "y");
    expect_string(d.d, "items.1.tags.0", "z");

    /* unresolvable: out of range, overflow, key into array, quoted
     * index, non-array index target, scalar descent, absent key */
    expect_lookup_status(d.d, "owner.plain.3", TEPTRIS_ERR_STATE);
    expect_lookup_status(d.d, "owner.plain.99999999999999999999999999", TEPTRIS_ERR_STATE);
    expect_lookup_status(d.d, "owner.plain.x", TEPTRIS_ERR_STATE);
    expect_lookup_status(d.d, "items.sku", TEPTRIS_ERR_STATE);
    expect_lookup_status(d.d, "items.\"0\".sku", TEPTRIS_ERR_STATE);
    expect_lookup_status(d.d, "owner.plain.-1", TEPTRIS_ERR_STATE);
    expect_lookup_status(d.d, "title.0", TEPTRIS_ERR_STATE);
    expect_lookup_status(d.d, "owner.name.0", TEPTRIS_ERR_STATE);
    expect_lookup_status(d.d, "owner.plain.0.x", TEPTRIS_ERR_STATE);
    expect_lookup_status(d.d, "missing", TEPTRIS_ERR_STATE);
    expect_lookup_status(d.d, "owner.missing", TEPTRIS_ERR_STATE);
    expect_lookup_status(d.d, "items.2.sku", TEPTRIS_ERR_STATE);
}

TEST(Lookup, EmptyPathAndArgumentErrors) {
    Doc d(parse_ok(main_src));
    ASSERT_NE(d.d, nullptr);
    const teptris_node* root = teptris_document_root(d.d);
    ASSERT_NE(root, nullptr);

    const teptris_node* n = nullptr;
    ASSERT_EQ(teptris_document_lookup(d.d, "", 0, &n), TEPTRIS_OK);
    EXPECT_EQ(n, root);
    ASSERT_EQ(teptris_document_lookup(d.d, "   ", 3, &n), TEPTRIS_OK);
    EXPECT_EQ(n, root);

    n = root;
    EXPECT_EQ(teptris_document_lookup(nullptr, "a", 1, &n), TEPTRIS_ERR_ARG);
    EXPECT_EQ(n, nullptr);
    n = root;
    EXPECT_EQ(teptris_document_lookup(d.d, nullptr, 0, &n), TEPTRIS_ERR_ARG);
    EXPECT_EQ(n, nullptr);
    EXPECT_EQ(teptris_document_lookup(d.d, "a", 1, nullptr), TEPTRIS_ERR_ARG);

    const teptris_node* owner = lookup_ok(d.d, "owner");
    ASSERT_NE(owner, nullptr);
    ASSERT_EQ(teptris_node_lookup(owner, "", 0, &n), TEPTRIS_OK);
    EXPECT_EQ(n, owner);
    n = owner;
    EXPECT_EQ(teptris_node_lookup(nullptr, "a", 1, &n), TEPTRIS_ERR_ARG);
    EXPECT_EQ(n, nullptr);
    n = owner;
    EXPECT_EQ(teptris_node_lookup(owner, nullptr, 0, &n), TEPTRIS_ERR_ARG);
    EXPECT_EQ(n, nullptr);
    EXPECT_EQ(teptris_node_lookup(owner, "a", 1, nullptr), TEPTRIS_ERR_ARG);

    /* a scalar starting node is ERR_ARG even for the empty path */
    const teptris_node* title = lookup_ok(d.d, "title");
    ASSERT_NE(title, nullptr);
    EXPECT_EQ(teptris_node_lookup(title, "", 0, &n), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_node_lookup(title, "x", 1, &n), TEPTRIS_ERR_ARG);
}

TEST(Lookup, NodeLookupFromNestedTablesAndArrays) {
    Doc d(parse_ok(main_src));
    ASSERT_NE(d.d, nullptr);

    const teptris_node* owner = lookup_ok(d.d, "owner");
    ASSERT_NE(owner, nullptr);
    const teptris_node* n = nullptr;
    ASSERT_EQ(teptris_node_lookup(owner, "sub.deep", 8, &n), TEPTRIS_OK);
    int64_t v = 0;
    ASSERT_EQ(teptris_node_integer(n, &v), TEPTRIS_OK);
    EXPECT_EQ(v, 7);
    ASSERT_EQ(teptris_node_lookup(owner, "plain.1", 7, &n), TEPTRIS_OK);
    ASSERT_EQ(teptris_node_integer(n, &v), TEPTRIS_OK);
    EXPECT_EQ(v, 20);
    EXPECT_EQ(teptris_node_lookup(owner, "plain.x", 7, &n), TEPTRIS_ERR_STATE);
    EXPECT_EQ(teptris_node_lookup(owner, "plain.", 6, &n), TEPTRIS_ERR_ARG);

    const teptris_node* plain = lookup_ok(d.d, "owner.plain");
    ASSERT_NE(plain, nullptr);
    ASSERT_EQ(teptris_node_lookup(plain, "2", 1, &n), TEPTRIS_OK);
    ASSERT_EQ(teptris_node_integer(n, &v), TEPTRIS_OK);
    EXPECT_EQ(v, 30);
    EXPECT_EQ(teptris_node_lookup(plain, "3", 1, &n), TEPTRIS_ERR_STATE);
    EXPECT_EQ(teptris_node_lookup(plain, "x", 1, &n), TEPTRIS_ERR_STATE);

    const teptris_node* items = lookup_ok(d.d, "items");
    ASSERT_NE(items, nullptr);
    ASSERT_EQ(teptris_node_lookup(items, "1.sku", 5, &n), TEPTRIS_OK);
    teptris_view s;
    ASSERT_EQ(teptris_node_string(n, &s), TEPTRIS_OK);
    EXPECT_EQ(std::string(s.ptr, s.len), "B");
    EXPECT_EQ(teptris_node_lookup(items, "sku", 3, &n), TEPTRIS_ERR_STATE);
}

TEST(Lookup, MalformedPathsAreArgErrors) {
    Doc d(parse_ok(main_src));
    ASSERT_NE(d.d, nullptr);

    const char* bad[] = {
        "title.",           /* trailing dot */
        ".title",           /* leading dot */
        "owner..name",      /* empty component */
        "owner . . name",   /* empty component between dots */
        "\"title",          /* unclosed basic string */
        "'title",           /* unclosed literal string */
        "\"a\\q\"",         /* invalid basic escape */
        "\"a\\z\"",         /* invalid basic escape */
        "\"a\\uD800\"",     /* surrogate scalar */
        "\"a\\u12\"",       /* short \u escape */
        "\"a\\U00110000\"", /* above U+10FFFF */
        "\"a\\x4\"",        /* short \x escape */
        "owner name",       /* missing dot */
        "\"a\"b",           /* junk after quoted component */
        "a\"b\"",           /* junk after bare component */
        "+x",               /* non-key character */
        "a+b",
        "@",
        "owner.plain.0#c", /* comment syntax is not path grammar */
    };
    for (const char* p : bad) {
        expect_lookup_status(d.d, p, TEPTRIS_ERR_ARG);
    }

    /* raw newline and control bytes inside quoted components */
    expect_lookup_status(d.d, "\"a\nb\"", TEPTRIS_ERR_ARG);
    expect_lookup_status(d.d, std::string("\"a\001b\""), TEPTRIS_ERR_ARG);
    expect_lookup_status(d.d, "'a\nb'", TEPTRIS_ERR_ARG);
    /* embedded NUL is not path grammar either */
    std::string nul("title");
    nul.push_back('\0');
    expect_lookup_status(d.d, nul, TEPTRIS_ERR_ARG);

    /* well-formed 1.1 escapes are not malformed: they simply resolve to
     * absent keys */
    expect_lookup_status(d.d, "\"nope\\e\"", TEPTRIS_ERR_STATE);
    expect_lookup_status(d.d, "\"nope\\x41\"", TEPTRIS_ERR_STATE);
}

TEST(Lookup, LongPathDecodedBufferAndManyComponents) {
    /* a path longer than the stack scratch buffer and with more
     * components than the stack component array */
    std::string key(300, 'k');
    std::string src = "\"" + key + "\" = 42\n";
    for (int i = 0; i < 20; i++) {
        src += "[a" + std::to_string(i) + "]\n";
    }
    src += "[a19.b1.b2.b3.b4.b5.b6.b7.b8.b9.b10.b11.b12.b13.b14.b15.b16.b17.b18.b19]\n";
    src += "leaf = 1\n";
    Doc d(parse_ok(src));
    ASSERT_NE(d.d, nullptr);
    expect_int(d.d, "\"" + key + "\"", 42);
    expect_int(d.d, "a19.b1.b2.b3.b4.b5.b6.b7.b8.b9.b10.b11.b12.b13.b14.b15.b16.b17.b18.b19.leaf",
               1);
}

TEST(Lookup, NodeSpanKeyvalueValuesAndHeaders) {
    const std::string src = "# header\n"
                            "title = \"demo\"   # trailing\n"
                            "owner = { name = \"x\" }\n"
                            "nums = [1, 2, 3]\n"
                            "bio = \"\"\"\n"
                            "line one\n"
                            "line two\"\"\"\n"
                            "[sec]\n"
                            "k = 'v'\n"
                            "nested = [\n"
                            "  4,\n"
                            "  5,\n"
                            "]\n"
                            "dotted.deep = 9\n"
                            "[a.b]\n"
                            "c = 1\n"
                            "[[aot]]\n"
                            "name = \"first\"\n"
                            "[[aot]]\n"
                            "name = \"second\"\n";
    Doc d(parse_ok(src)); /* no TEPTRIS_OPT_CST: the CST builds lazily */
    ASSERT_NE(d.d, nullptr);

    EXPECT_EQ(span_slice(src, d.d, "title"), "\"demo\"");
    EXPECT_EQ(span_slice(src, d.d, "owner"), "{ name = \"x\" }");
    EXPECT_EQ(span_slice(src, d.d, "nums"), "[1, 2, 3]");
    EXPECT_EQ(span_slice(src, d.d, "bio"), "\"\"\"\nline one\nline two\"\"\"");
    EXPECT_EQ(span_slice(src, d.d, "sec"), "[sec]");
    EXPECT_EQ(span_slice(src, d.d, "sec.k"), "'v'");
    EXPECT_EQ(span_slice(src, d.d, "sec.nested"), "[\n  4,\n  5,\n]");
    EXPECT_EQ(span_slice(src, d.d, "sec.dotted.deep"), "9");
    EXPECT_EQ(span_slice(src, d.d, "a.b"), "[a.b]");
    EXPECT_EQ(span_slice(src, d.d, "a.b.c"), "1");
    EXPECT_EQ(span_slice(src, d.d, "aot.0"), "[[aot]]");
    EXPECT_EQ(span_slice(src, d.d, "aot.1"), "[[aot]]");
    EXPECT_EQ(span_slice(src, d.d, "aot.0.name"), "\"first\"");
    EXPECT_EQ(span_slice(src, d.d, "aot.1.name"), "\"second\"");

    /* nodes with no statement of their own */
    expect_span_status(d.d, teptris_document_root(d.d), TEPTRIS_ERR_STATE);
    expect_span_status(d.d, lookup_ok(d.d, "a"), TEPTRIS_ERR_STATE);
    expect_span_status(d.d, lookup_ok(d.d, "sec.dotted"), TEPTRIS_ERR_STATE);
    expect_span_status(d.d, lookup_ok(d.d, "nums.0"), TEPTRIS_ERR_STATE);
    expect_span_status(d.d, lookup_ok(d.d, "owner.name"), TEPTRIS_ERR_STATE);
    expect_span_status(d.d, lookup_ok(d.d, "aot"), TEPTRIS_ERR_STATE);
    expect_span_status(d.d, lookup_ok(d.d, "sec.nested.0"), TEPTRIS_ERR_STATE);

    /* NULL arguments */
    const teptris_node* title = lookup_ok(d.d, "title");
    ASSERT_NE(title, nullptr);
    size_t s = 0, e = 0;
    EXPECT_EQ(teptris_document_node_span(nullptr, title, &s, &e), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_document_node_span(d.d, nullptr, &s, &e), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_document_node_span(d.d, title, nullptr, &e), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_document_node_span(d.d, title, &s, nullptr), TEPTRIS_ERR_ARG);
}

TEST(Lookup, NodeSpanWithPreAttachedCstAndCrlf) {
    const std::string src = "a = 1\r\n[t]\r\nb = 2\r\n";
    teptris_options opts;
    memset(&opts, 0, sizeof(opts));
    opts.flags = TEPTRIS_OPT_CST;
    teptris_document* doc = nullptr;
    ASSERT_EQ(teptris_parse(src.data(), src.size(), &opts, &doc), TEPTRIS_OK);
    ASSERT_NE(doc, nullptr);
    Doc d(doc);

    EXPECT_EQ(span_slice(src, d.d, "a"), "1");
    EXPECT_EQ(span_slice(src, d.d, "t"), "[t]");
    EXPECT_EQ(span_slice(src, d.d, "t.b"), "2");
}

TEST(Lookup, EmptyKeyValueSpan) {
    const std::string src = "a = 1\n\"\" = 2\n[t]\nk = 3\n";
    Doc d(parse_ok(src));
    ASSERT_NE(d.d, nullptr);
    expect_int(d.d, "''", 2);
    EXPECT_EQ(span_slice(src, d.d, "''"), "2");
    EXPECT_EQ(span_slice(src, d.d, "a"), "1");
}

TEST(Lookup, NodeSpanBuilderForeignAndFailedDocs) {
    /* builder document: lookup works on the DOM, no source for spans */
    teptris_builder* b = teptris_builder_new();
    ASSERT_NE(b, nullptr);
    ASSERT_EQ(teptris_builder_put_integer(b, "n", 1, 7), TEPTRIS_OK);
    ASSERT_EQ(teptris_builder_open_table(b, "t", 1), TEPTRIS_OK);
    ASSERT_EQ(teptris_builder_put_integer(b, "k", 1, 9), TEPTRIS_OK);
    ASSERT_EQ(teptris_builder_close(b), TEPTRIS_OK);
    teptris_document* bdoc = nullptr;
    ASSERT_EQ(teptris_builder_finish(b, &bdoc), TEPTRIS_OK);
    teptris_builder_free(b);
    ASSERT_NE(bdoc, nullptr);
    Doc bd(bdoc);

    const teptris_node* n = nullptr;
    ASSERT_EQ(teptris_document_lookup(bd.d, "t.k", 3, &n), TEPTRIS_OK);
    int64_t v = 0;
    ASSERT_EQ(teptris_node_integer(n, &v), TEPTRIS_OK);
    EXPECT_EQ(v, 9);
    expect_span_status(bd.d, n, TEPTRIS_ERR_STATE);
    expect_span_status(bd.d, teptris_document_root(bd.d), TEPTRIS_ERR_STATE);

    /* a node from another document is not this document's node */
    const std::string src = "a = 1\n";
    Doc p(parse_ok(src));
    ASSERT_NE(p.d, nullptr);
    expect_span_status(p.d, n, TEPTRIS_ERR_STATE);

    /* a document that failed to parse has no usable root */
    teptris_document* bad = nullptr;
    ASSERT_EQ(teptris_parse("a = \n", 5, nullptr, &bad), TEPTRIS_ERR_SYNTAX);
    ASSERT_NE(bad, nullptr);
    Doc failed(bad);
    const teptris_node* out = teptris_document_root(p.d);
    EXPECT_EQ(teptris_document_lookup(failed.d, "a", 1, &out), TEPTRIS_ERR_STATE);
    EXPECT_EQ(out, nullptr);
    expect_span_status(failed.d, n, TEPTRIS_ERR_STATE);
}

TEST(Lookup, BatchDocumentsResolveAndSpan) {
    const char* docs[2] = {"a = 1\n", "[t]\nb = 2\n"};
    size_t lens[2] = {std::strlen(docs[0]), std::strlen(docs[1])};
    teptris_document* out[2] = {nullptr, nullptr};
    teptris_status sts[2];
    ASSERT_EQ(teptris_parse_batch(docs, lens, 2, nullptr, out, sts), TEPTRIS_OK);
    ASSERT_EQ(sts[0], TEPTRIS_OK);
    ASSERT_EQ(sts[1], TEPTRIS_OK);
    for (int i = 0; i < 2; i++) {
        ASSERT_NE(out[i], nullptr);
        const std::string src(docs[i], lens[i]);
        Doc d(out[i]);
        const char* path = (i == 0) ? "a" : "t.b";
        EXPECT_EQ(span_slice(src, d.d, path), (i == 0) ? "1" : "2");
    }
}
