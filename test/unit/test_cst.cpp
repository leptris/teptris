/* The concrete syntax tree path (issue #252): parse -> edit -> emit
 * with every untouched byte kept. Round-trip identity over commented
 * sources, the three splice kinds (replace value / drop line / insert
 * key), the wholesale re-emit of a mutated inline table or array, the
 * anchors of inserted keys, CRLF, and the rejections. */
#include <cstring>
#include <string>
#include <vector>

#include "teptris/teptris.h"

#include "util.hpp"

namespace {

/* Key views and the CST borrow the parse input: keep every input
 * alive for the run (the same trick as util.hpp's parse_ok). */
std::vector<std::string>& keep_alive() {
    static std::vector<std::string> keep;
    return keep;
}

teptris_document* parse_cst(const std::string& src, uint32_t flags) {
    keep_alive().push_back(src);
    const std::string& s = keep_alive().back();
    teptris_options opts;
    memset(&opts, 0, sizeof(opts));
    opts.flags = flags;
    teptris_document* doc = nullptr;
    teptris_status st = teptris_parse(s.data(), s.size(), &opts, &doc);
    if (st != TEPTRIS_OK) {
        const teptris_error* e = teptris_document_error(doc);
        ADD_FAILURE() << "parse failed: " << e->message << " at " << e->line << ":" << e->column;
        teptris_document_free(doc);
        return nullptr;
    }
    return doc;
}

teptris_document* parse_cst(const std::string& src) {
    return parse_cst(src, TEPTRIS_OPT_CST);
}

struct Doc {
    teptris_document* d;
    explicit Doc(teptris_document* doc) : d(doc) {}
    ~Doc() {
        teptris_document_free(d);
    }
};

std::string emit_preserving(const teptris_document* doc) {
    char* buf = nullptr;
    size_t len = 0;
    teptris_status st = teptris_document_emit_preserving(doc, &buf, &len);
    EXPECT_EQ(st, TEPTRIS_OK);
    if (st != TEPTRIS_OK) {
        return "<emit-preserving-failed>";
    }
    std::string s(buf, len);
    free(buf);
    return s;
}

const teptris_node* member(const teptris_node* t, const char* key) {
    return teptris_node_table_get(t, key, strlen(key));
}

const teptris_node* path(const teptris_document* doc, const char* a) {
    return member(teptris_document_root(doc), a);
}

const teptris_node* path(const teptris_document* doc, const char* a, const char* b) {
    const teptris_node* t = path(doc, a);
    return t ? member(t, b) : nullptr;
}

const teptris_node* path(const teptris_document* doc, const char* a, const char* b, const char* c) {
    const teptris_node* t = path(doc, a, b);
    return t ? member(t, c) : nullptr;
}

/* the kitchen-sink fixture: every trivia shape around every
 * statement kind */
const char* kitchen_sink = "# top comment\n"
                           "\n"
                           "title = \"demo\"   # trailing\n"
                           "  indented = 1\n"
                           "\n"
                           "# before header\n"
                           "[owner]  # header comment\n"
                           "name = 'x'\n"
                           "bio = \"\"\"\n"
                           "line one\n"
                           "\n"
                           "line two\"\"\"  # after multiline\n"
                           "[items]\n"
                           "nums = [ 1, 2, # array comment\n"
                           "  3,\n"
                           "]\n"
                           "nested = { a = 1,   b = [ 1, { c = 2 } ] }\n"
                           "[[tools]]\n"
                           "x = { k = 1 }  # inline\n"
                           "\n"
                           "[[tools]]\n"
                           "x = { k = 2 }\n"
                           "\n"
                           "# tail comment\n";

} // namespace

TEST(Cst, RoundTripIsByteIdentical) {
    Doc d(parse_cst(kitchen_sink));
    ASSERT_NE(d.d, nullptr);
    EXPECT_EQ(emit_preserving(d.d), kitchen_sink);
    /* idempotent */
    EXPECT_EQ(emit_preserving(d.d), kitchen_sink);
}

TEST(Cst, RoundTripWithoutTheParseFlagBuildsOnDemand) {
    Doc d(parse_cst(kitchen_sink, 0));
    ASSERT_NE(d.d, nullptr);
    EXPECT_EQ(emit_preserving(d.d), kitchen_sink);
}

TEST(Cst, CrlfAndMissingFinalNewlineRoundTrip) {
    const std::string crlf = "# c\r\na = 1  # t\r\n\r\n[t]\r\nb = 2\r\n";
    Doc d(parse_cst(crlf));
    ASSERT_NE(d.d, nullptr);
    EXPECT_EQ(emit_preserving(d.d), crlf);

    const std::string no_nl = "a = 1\n[t]\nb = 2";
    Doc d2(parse_cst(no_nl));
    ASSERT_NE(d2.d, nullptr);
    EXPECT_EQ(emit_preserving(d2.d), no_nl);
}

TEST(Cst, ReplacedValueKeepsTheLinesOtherBytes) {
    const std::string src = "# header\n"
                            "version = \"1.2.3\"   # trailing\n"
                            "port = 8080\n";
    Doc d(parse_cst(src));
    ASSERT_NE(d.d, nullptr);
    ASSERT_EQ(teptris_node_set_value(d.d, path(d.d, "version"), "\"2.0.0\"", 7), TEPTRIS_OK);
    ASSERT_EQ(teptris_node_set_value(d.d, path(d.d, "port"), "\"eighty\"", 8), TEPTRIS_OK);
    EXPECT_EQ(emit_preserving(d.d), "# header\n"
                                    "version = '2.0.0'   # trailing\n"
                                    "port = 'eighty'\n");
    /* the DOM moved with the bytes */
    teptris_view v;
    ASSERT_EQ(teptris_node_string(path(d.d, "port"), &v), TEPTRIS_OK);
    EXPECT_EQ(std::string(v.ptr, v.len), "eighty");
}

TEST(Cst, ReplacedValueInsideSectionsAndDottedKeys) {
    const std::string src = "[t]\nx = 1  # keep\n[t.sub]\ny = 'a'\n[d]\na.b = 1\n";
    Doc d(parse_cst(src));
    ASSERT_NE(d.d, nullptr);
    ASSERT_EQ(teptris_node_set_value(d.d, path(d.d, "t", "x"), "2", 1), TEPTRIS_OK);
    ASSERT_EQ(teptris_node_set_value(d.d, path(d.d, "t", "sub", "y"), "'zz'", 4), TEPTRIS_OK);
    ASSERT_EQ(teptris_node_set_value(d.d, path(d.d, "d", "a", "b"), "5", 1), TEPTRIS_OK);
    EXPECT_EQ(emit_preserving(d.d), "[t]\nx = 2  # keep\n[t.sub]\ny = 'zz'\n[d]\na.b = 5\n");
}

TEST(Cst, MultilineAndInlineCollectionTargets) {
    Doc d(parse_cst("m = \"\"\"\nline one\nline two\n\"\"\"  # keep\nz = 9\n"));
    ASSERT_NE(d.d, nullptr);
    ASSERT_EQ(teptris_node_set_value(d.d, path(d.d, "m"), "\"new\"", 5), TEPTRIS_OK);
    EXPECT_EQ(emit_preserving(d.d), "m = 'new'  # keep\nz = 9\n");

    Doc d2(parse_cst("t = {a = 1, b = \"x\"}  # c\nz = 0\n"));
    ASSERT_NE(d2.d, nullptr);
    const char* repl = "{a = 2, b = \"y\"}";
    ASSERT_EQ(teptris_node_set_value(d2.d, path(d2.d, "t"), repl, strlen(repl)), TEPTRIS_OK);
    EXPECT_EQ(emit_preserving(d2.d), "t = {a = 2, b = 'y'}  # c\nz = 0\n");

    /* a single-line replacement for a multi-line array */
    Doc d3(parse_cst("arr = [\n  1,\n  2,\n]\nz = 0\n"));
    ASSERT_NE(d3.d, nullptr);
    ASSERT_EQ(teptris_node_set_value(d3.d, path(d3.d, "arr"), "[3, 4]", 6), TEPTRIS_OK);
    EXPECT_EQ(emit_preserving(d3.d), "arr = [3, 4]\nz = 0\n");
}

TEST(Cst, EditInsideAnInlineTableReemitsTheValue) {
    const std::string src = "t = { a = 1, b = 2 }  # keep\nz = 0\n";
    Doc d(parse_cst(src));
    ASSERT_NE(d.d, nullptr);
    ASSERT_EQ(teptris_node_set_value(d.d, path(d.d, "t", "a"), "9", 1), TEPTRIS_OK);
    EXPECT_EQ(emit_preserving(d.d), "t = {a = 9, b = 2}  # keep\nz = 0\n");

    /* two levels down: an inline table inside an array */
    Doc d2(parse_cst("t = [ {x = 1}, {x = 2} ]\nz = 0\n"));
    ASSERT_NE(d2.d, nullptr);
    const teptris_node* second = teptris_node_array_at(path(d2.d, "t"), 1);
    ASSERT_NE(second, nullptr);
    ASSERT_EQ(teptris_node_set_value(d2.d, member(second, "x"), "7", 1), TEPTRIS_OK);
    EXPECT_EQ(emit_preserving(d2.d), "t = [{x = 1}, {x = 7}]\nz = 0\n");
}

TEST(Cst, InsertedKeysLandAfterTheOwnersLastStatement) {
    const std::string src = "# hdr\na = 1\n\n[t]\nx = 1\n\n# between\n[u]\n\n[v]\n";
    Doc d(parse_cst(src));
    ASSERT_NE(d.d, nullptr);
    /* root: after its last own statement */
    ASSERT_EQ(teptris_node_table_set_value(d.d, teptris_document_root(d.d), "b", 1, "2", 1),
              TEPTRIS_OK);
    /* [t]: after x */
    ASSERT_EQ(teptris_node_table_set_value(d.d, path(d.d, "t"), "y", 1, "'s'", 3), TEPTRIS_OK);
    /* [v]: no statement of its own — right after the header */
    ASSERT_EQ(teptris_node_table_set_value(d.d, path(d.d, "v"), "k", 1, "{inner = true}", 14),
              TEPTRIS_OK);
    EXPECT_EQ(emit_preserving(d.d), "# hdr\n"
                                    "a = 1\n"
                                    "b = 2\n"
                                    "\n"
                                    "[t]\n"
                                    "x = 1\n"
                                    "y = 's'\n"
                                    "\n"
                                    "# between\n"
                                    "[u]\n"
                                    "\n"
                                    "[v]\n"
                                    "k = {inner = true}\n");
}

TEST(Cst, InsertedKeyAnchors) {
    /* root without a statement: before the first header (BOM-aware
     * offset, comments above it kept) */
    {
        Doc d(parse_cst("# c\n[t]\nx = 1\n"));
        ASSERT_NE(d.d, nullptr);
        ASSERT_EQ(teptris_node_table_set_value(d.d, teptris_document_root(d.d), "r", 1, "1", 1),
                  TEPTRIS_OK);
        EXPECT_EQ(emit_preserving(d.d), "# c\nr = 1\n[t]\nx = 1\n");
    }
    /* dotted key: the fresh line repeats the written prefix */
    {
        Doc d(parse_cst("[d]\na.b = 1\n\n[z]\n"));
        ASSERT_NE(d.d, nullptr);
        ASSERT_EQ(teptris_node_table_set_value(d.d, path(d.d, "d", "a"), "c", 1, "2", 1),
                  TEPTRIS_OK);
        EXPECT_EQ(emit_preserving(d.d), "[d]\na.b = 1\na.c = 2\n\n[z]\n");
    }
    /* a quoted key is spelled quoted; a bare one bare */
    {
        Doc d(parse_cst("[t]\nx = 1\n"));
        ASSERT_NE(d.d, nullptr);
        ASSERT_EQ(teptris_node_table_set_value(d.d, path(d.d, "t"), "my key", 6, "1", 1),
                  TEPTRIS_OK);
        ASSERT_EQ(teptris_node_table_set_value(d.d, path(d.d, "t"), "plain", 5, "'v'", 3),
                  TEPTRIS_OK);
        EXPECT_EQ(emit_preserving(d.d), "[t]\nx = 1\n'my key' = 1\nplain = 'v'\n");
    }
    /* the last [[element]] of an array of tables */
    {
        Doc d(parse_cst("[[items]]\nx = 1\n[[items]]\nx = 2\n"));
        ASSERT_NE(d.d, nullptr);
        const teptris_node* items = path(d.d, "items");
        const teptris_node* last =
            teptris_node_array_at(items, teptris_node_array_length(items) - 1);
        ASSERT_EQ(teptris_node_table_set_value(d.d, last, "y", 1, "3", 1), TEPTRIS_OK);
        EXPECT_EQ(emit_preserving(d.d), "[[items]]\nx = 1\n[[items]]\nx = 2\ny = 3\n");
    }
    /* a source without its final newline gets one before the new line */
    {
        Doc d(parse_cst("a = 1"));
        ASSERT_NE(d.d, nullptr);
        ASSERT_EQ(teptris_node_table_set_value(d.d, teptris_document_root(d.d), "b", 1, "2", 1),
                  TEPTRIS_OK);
        EXPECT_EQ(emit_preserving(d.d), "a = 1\nb = 2\n");
    }
    /* CRLF documents keep CRLF on the fresh lines */
    {
        Doc d(parse_cst("a = 1\r\n[t]\r\n"));
        ASSERT_NE(d.d, nullptr);
        ASSERT_EQ(teptris_node_table_set_value(d.d, teptris_document_root(d.d), "b", 1, "2", 1),
                  TEPTRIS_OK);
        ASSERT_EQ(teptris_node_table_set_value(d.d, path(d.d, "t"), "k", 1, "3", 1), TEPTRIS_OK);
        EXPECT_EQ(emit_preserving(d.d), "a = 1\r\nb = 2\r\n[t]\r\nk = 3\r\n");
    }
    /* replacing through the table setter hits the existing statement */
    {
        Doc d(parse_cst("a = 1  # c\n"));
        ASSERT_NE(d.d, nullptr);
        ASSERT_EQ(teptris_node_table_set_value(d.d, teptris_document_root(d.d), "a", 1, "2", 1),
                  TEPTRIS_OK);
        EXPECT_EQ(emit_preserving(d.d), "a = 2  # c\n");
    }
}

TEST(Cst, RemovedKeyDropsExactlyItsLine) {
    const std::string src = "# before\na = 1  # trailing\n\nb = 2\nc = 3\n";
    Doc d(parse_cst(src));
    ASSERT_NE(d.d, nullptr);
    ASSERT_EQ(teptris_node_table_remove(d.d, teptris_document_root(d.d), "b", 1), TEPTRIS_OK);
    EXPECT_EQ(emit_preserving(d.d), "# before\na = 1  # trailing\n\nc = 3\n");

    /* an inline member: the whole value re-emits */
    Doc d2(parse_cst("t = { a = 1, b = 2 }\nz = 0\n"));
    ASSERT_NE(d2.d, nullptr);
    ASSERT_EQ(teptris_node_table_remove(d2.d, path(d2.d, "t"), "a", 1), TEPTRIS_OK);
    EXPECT_EQ(emit_preserving(d2.d), "t = {b = 2}\nz = 0\n");

    /* a dotted key line */
    Doc d3(parse_cst("[d]\na.b = 1\nz = 0\n"));
    ASSERT_NE(d3.d, nullptr);
    ASSERT_EQ(teptris_node_table_remove(d3.d, path(d3.d, "d", "a"), "b", 1), TEPTRIS_OK);
    EXPECT_EQ(emit_preserving(d3.d), "[d]\nz = 0\n");

    /* a removed last statement and an inserted key: the new line takes
     * the removed one's place */
    Doc d4(parse_cst("a = 1\nb = 2\n"));
    ASSERT_NE(d4.d, nullptr);
    ASSERT_EQ(teptris_node_table_remove(d4.d, teptris_document_root(d4.d), "b", 1), TEPTRIS_OK);
    ASSERT_EQ(teptris_node_table_set_value(d4.d, teptris_document_root(d4.d), "c", 1, "3", 1),
              TEPTRIS_OK);
    EXPECT_EQ(emit_preserving(d4.d), "a = 1\nc = 3\n");
}

TEST(Cst, AppendedArrayElement) {
    Doc d(parse_cst("arr = [1, 2]  # keep\nz = 0\n"));
    ASSERT_NE(d.d, nullptr);
    ASSERT_EQ(teptris_node_array_append(d.d, path(d.d, "arr"), "3", 1), TEPTRIS_OK);
    EXPECT_EQ(emit_preserving(d.d), "arr = [1, 2, 3]  # keep\nz = 0\n");

    /* a multi-line array is re-emitted wholesale (its inner comments
     * do not survive — documented) */
    Doc d2(parse_cst("arr = [\n  1, # one\n  2,\n]\n"));
    ASSERT_NE(d2.d, nullptr);
    ASSERT_EQ(teptris_node_array_append(d2.d, path(d2.d, "arr"), "'x'", 3), TEPTRIS_OK);
    EXPECT_EQ(emit_preserving(d2.d), "arr = [1, 2, 'x']\n");
}

TEST(Cst, PreservedOutputParsesToTheMutatedDom) {
    const std::string src = "# hdr\na = 1  # c\n\n[t]\nx = { k = 1 }\narr = [1, 2]\n";
    Doc d(parse_cst(src));
    ASSERT_NE(d.d, nullptr);
    ASSERT_EQ(teptris_node_set_value(d.d, path(d.d, "a"), "\"s\"", 3), TEPTRIS_OK);
    ASSERT_EQ(teptris_node_set_value(d.d, path(d.d, "t", "x", "k"), "9", 1), TEPTRIS_OK);
    ASSERT_EQ(teptris_node_array_append(d.d, path(d.d, "t", "arr"), "3", 1), TEPTRIS_OK);
    ASSERT_EQ(teptris_node_table_set_value(d.d, path(d.d, "t"), "new", 3, "'v'", 3), TEPTRIS_OK);
    std::string preserved = emit_preserving(d.d);
    EXPECT_EQ(preserved, "# hdr\n"
                         "a = 's'  # c\n"
                         "\n"
                         "[t]\n"
                         "x = {k = 9}\n"
                         "arr = [1, 2, 3]\n"
                         "new = 'v'\n");

    /* semantic identity: parse(preserved) canonical == mutated canonical */
    Doc reparsed(parse_cst(preserved, 0));
    ASSERT_NE(reparsed.d, nullptr);
    EXPECT_EQ(emit_toml(reparsed.d), emit_toml(d.d));
    /* the canonical emitter still sees the mutated DOM through the
     * marks, and the preserving emitter is idempotent */
    EXPECT_EQ(emit_preserving(d.d), preserved);
}

TEST(Cst, BatchDocumentsCarryTheCst) {
    const std::string a = "a = 1 # one\n";
    const std::string b = "b = 2 # two\n";
    const char* data[2] = {a.data(), b.data()};
    size_t lens[2] = {a.size(), b.size()};
    teptris_options opts;
    memset(&opts, 0, sizeof(opts));
    opts.flags = TEPTRIS_OPT_CST;
    teptris_document* docs[2] = {nullptr, nullptr};
    teptris_status sts[2] = {TEPTRIS_OK, TEPTRIS_OK};
    ASSERT_EQ(teptris_parse_batch(data, lens, 2, &opts, docs, sts), TEPTRIS_OK);
    Doc da(docs[0]);
    Doc db(docs[1]);
    ASSERT_EQ(sts[0], TEPTRIS_OK);
    ASSERT_EQ(sts[1], TEPTRIS_OK);
    EXPECT_EQ(emit_preserving(da.d), a);
    EXPECT_EQ(emit_preserving(db.d), b);
}

TEST(Cst, Rejections) {
    /* a builder document has no source bytes */
    teptris_builder* b = teptris_builder_new();
    ASSERT_NE(b, nullptr);
    ASSERT_EQ(teptris_builder_put_integer(b, "a", 1, 1), TEPTRIS_OK);
    teptris_document* built = nullptr;
    ASSERT_EQ(teptris_builder_finish(b, &built), TEPTRIS_OK);
    Doc db(built);
    char* buf = nullptr;
    size_t len = 0;
    EXPECT_EQ(teptris_document_emit_preserving(db.d, &buf, &len), TEPTRIS_ERR_STATE);
    teptris_builder_free(b);

    const std::string src = "[t]\nx = 1\narr = [1]\nitems = [{a = 1}]\n";
    Doc d(parse_cst(src));
    ASSERT_NE(d.d, nullptr);
    /* NULL / wrong-kind arguments */
    EXPECT_EQ(teptris_node_set_value(nullptr, path(d.d, "t", "x"), "1", 1), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_node_set_value(d.d, nullptr, "1", 1), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_node_set_value(d.d, path(d.d, "t", "x"), "1", 0), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_node_array_append(d.d, path(d.d, "t", "x"), "1", 1), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_node_table_remove(d.d, path(d.d, "t", "x"), "x", 1), TEPTRIS_ERR_ARG);
    /* sections are structure: not replaceable, removable or appendable */
    EXPECT_EQ(teptris_node_set_value(d.d, teptris_document_root(d.d), "1", 1), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_node_set_value(d.d, path(d.d, "t"), "1", 1), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_node_table_remove(d.d, teptris_document_root(d.d), "t", 1), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_node_array_append(d.d, path(d.d, "items"), "{a = 2}", 8), TEPTRIS_ERR_ARG);
    /* an absent key */
    EXPECT_EQ(teptris_node_table_remove(d.d, path(d.d, "t"), "nope", 4), TEPTRIS_ERR_STATE);
    /* text that is not exactly one TOML value */
    EXPECT_EQ(teptris_node_set_value(d.d, path(d.d, "t", "x"), "1 2", 3), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_node_set_value(d.d, path(d.d, "t", "x"), "1 # c", 5), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_node_set_value(d.d, path(d.d, "t", "x"), "[1,", 3), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_node_table_set_value(d.d, path(d.d, "t"), "k", 1, "=", 1), TEPTRIS_ERR_ARG);
    /* a rejected mutation leaves the document untouched: the value is
     * still readable, the root still valid, the bytes unchanged */
    teptris_view v;
    EXPECT_EQ(teptris_node_string(path(d.d, "t", "x"), &v),
              TEPTRIS_ERR_ARG); /* still an integer, not a string */
    int64_t iv = 0;
    ASSERT_EQ(teptris_node_integer(path(d.d, "t", "x"), &iv), TEPTRIS_OK);
    EXPECT_EQ(iv, 1);
    ASSERT_NE(teptris_document_root(d.d), nullptr);
    EXPECT_EQ(emit_preserving(d.d), src);

    /* a key inserted into a table that owns neither a header nor a
     * statement (the implicit parent of [a.b]) has no anchor */
    Doc d2(parse_cst("[a.b]\nx = 1\n"));
    ASSERT_NE(d2.d, nullptr);
    ASSERT_EQ(teptris_node_table_set_value(d2.d, path(d2.d, "a"), "c", 1, "1", 1), TEPTRIS_OK);
    EXPECT_EQ(teptris_document_emit_preserving(d2.d, &buf, &len), TEPTRIS_ERR_STATE);
}
