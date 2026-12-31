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

namespace {

/* the canonical emit of the mutated DOM equals the canonical emit of
 * the preserving output's parse: the two emitters describe one DOM */
void expect_canonical_agrees(const std::string& preserved, teptris_document* doc) {
    Doc reparsed(parse_cst(preserved, 0));
    ASSERT_NE(reparsed.d, nullptr);
    EXPECT_EQ(emit_toml(reparsed.d), emit_toml(doc));
}

} // namespace

TEST(Cst, RenameKeyBareAndPreservesFormatting) {
    const std::string src = "# hdr\n"
                            "a = 1  # keep\n"
                            "'q key' = [ 1,  2 ]  # arr\n"
                            "\n"
                            "[t]\n"
                            "x = \"v\"  # c\n";
    /* both parses: CST attached at parse, and built on demand by the
     * mutator so the statement links exist before the DOM changes */
    const uint32_t flags[2] = {0, TEPTRIS_OPT_CST};
    for (uint32_t flag : flags) {
        Doc d(parse_cst(src, flag));
        ASSERT_NE(d.d, nullptr);
        const teptris_node* root = teptris_document_root(d.d);
        ASSERT_EQ(teptris_node_table_rename_key(d.d, root, "a", 1, "renamed", 7), TEPTRIS_OK);
        ASSERT_EQ(teptris_node_table_rename_key(d.d, root, "q key", 5, "q2", 2), TEPTRIS_OK);
        ASSERT_EQ(teptris_node_table_rename_key(d.d, path(d.d, "t"), "x", 1, "y", 1),
                  TEPTRIS_OK);
        const std::string want = "# hdr\n"
                                 "renamed = 1  # keep\n"
                                 "q2 = [ 1,  2 ]  # arr\n"
                                 "\n"
                                 "[t]\n"
                                 "y = \"v\"  # c\n";
        EXPECT_EQ(emit_preserving(d.d), want);
        EXPECT_EQ(emit_preserving(d.d), want); /* idempotent */
        /* the DOM moved with the bytes */
        EXPECT_EQ(member(root, "a"), nullptr);
        EXPECT_EQ(member(root, "q key"), nullptr);
        ASSERT_NE(member(root, "renamed"), nullptr);
        int64_t iv = 0;
        ASSERT_EQ(teptris_node_integer(member(root, "renamed"), &iv), TEPTRIS_OK);
        EXPECT_EQ(iv, 1);
        EXPECT_EQ(member(path(d.d, "t"), "x"), nullptr);
        ASSERT_NE(member(path(d.d, "t"), "y"), nullptr);
        expect_canonical_agrees(want, d.d);
    }

    /* a plain-array value keeps its exact source bytes */
    Doc d2(parse_cst("arr = [ 1,  2 ]  # c\n"));
    ASSERT_NE(d2.d, nullptr);
    ASSERT_EQ(teptris_node_table_rename_key(d2.d, teptris_document_root(d2.d), "arr", 3,
                                            "list", 4),
              TEPTRIS_OK);
    EXPECT_EQ(emit_preserving(d2.d), "list = [ 1,  2 ]  # c\n");
    expect_canonical_agrees(emit_preserving(d2.d), d2.d);

    /* an empty quoted key and an escape-spelled key: the decoded name
     * addresses the entry and the whole token is replaced */
    {
        Doc d3(parse_cst("\"\" = 1\n"));
        ASSERT_NE(d3.d, nullptr);
        ASSERT_EQ(teptris_node_table_rename_key(d3.d, teptris_document_root(d3.d), "", 0,
                                                "x", 1),
                  TEPTRIS_OK);
        EXPECT_EQ(emit_preserving(d3.d), "x = 1\n");
        expect_canonical_agrees(emit_preserving(d3.d), d3.d);
    }
    {
        Doc d4(parse_cst("\"a\\tb\" = 1  # c\n"));
        ASSERT_NE(d4.d, nullptr);
        ASSERT_EQ(teptris_node_table_rename_key(d4.d, teptris_document_root(d4.d), "a\tb",
                                                3, "c", 1),
                  TEPTRIS_OK);
        EXPECT_EQ(emit_preserving(d4.d), "c = 1  # c\n");
        expect_canonical_agrees(emit_preserving(d4.d), d4.d);
    }
}

TEST(Cst, RenameKeyNeedsQuoting) {
    struct Case {
        const char* name;
        const char* want;
    };
    const Case cases[] = {
        {"my key", "'my key' = 1\n"},
        {"a.b", "'a.b' = 1\n"},
        {"it's", "\"it's\" = 1\n"},
        {"a\"b", "'a\"b' = 1\n"},
        {"it's \"x\"", "\"it's \\\"x\\\"\" = 1\n"},
        {"back\\slash", "'back\\slash' = 1\n"},
        {"tab\tname", "'tab\tname' = 1\n"},
        {"caf\xC3\xA9", "'caf\xC3\xA9' = 1\n"},
    };
    for (const Case& c : cases) {
        Doc d(parse_cst("a = 1\n"));
        ASSERT_NE(d.d, nullptr);
        const teptris_node* root = teptris_document_root(d.d);
        const size_t nlen = strlen(c.name);
        ASSERT_EQ(teptris_node_table_rename_key(d.d, root, "a", 1, c.name, nlen),
                  TEPTRIS_OK)
            << c.name;
        const std::string preserved = emit_preserving(d.d);
        EXPECT_EQ(preserved, c.want) << c.name;
        ASSERT_NE(member(root, c.name), nullptr) << c.name;
        EXPECT_EQ(member(root, "a"), nullptr) << c.name;
        expect_canonical_agrees(preserved, d.d);
        /* the emitted key decodes back to the same name */
        Doc back(parse_cst(preserved, 0));
        ASSERT_NE(back.d, nullptr) << c.name;
        ASSERT_NE(member(teptris_document_root(back.d), c.name), nullptr) << c.name;
    }
}

TEST(Cst, RenameKeyDottedLinesAndQuotedComponents) {
    const std::string src = "[d]\n"
                            "a.b = 1  # keep\n"
                            "a.c.d = 2\n"
                            "\"q.k\".e = 3\n"
                            "sp . last = 4\n"
                            "\"esc\\tpre\".z = 5\n"
                            "\"x.y\" = 6\n";
    Doc d(parse_cst(src));
    ASSERT_NE(d.d, nullptr);
    const teptris_node* t = path(d.d, "d");
    ASSERT_NE(t, nullptr);
    ASSERT_EQ(teptris_node_table_rename_key(d.d, path(d.d, "d", "a"), "b", 1, "bb", 2),
              TEPTRIS_OK);
    ASSERT_EQ(teptris_node_table_rename_key(d.d, path(d.d, "d", "a", "c"), "d", 1, "dd", 2),
              TEPTRIS_OK);
    ASSERT_EQ(teptris_node_table_rename_key(d.d, path(d.d, "d", "q.k"), "e", 1, "e f", 3),
              TEPTRIS_OK);
    ASSERT_EQ(teptris_node_table_rename_key(d.d, path(d.d, "d", "sp"), "last", 4, "x.y", 3),
              TEPTRIS_OK);
    ASSERT_EQ(teptris_node_table_rename_key(d.d, path(d.d, "d", "esc\tpre"), "z", 1, "zz", 2),
              TEPTRIS_OK);
    ASSERT_EQ(teptris_node_table_rename_key(d.d, path(d.d, "d"), "x.y", 3, "z", 1),
              TEPTRIS_OK);
    const std::string want = "[d]\n"
                             "a.bb = 1  # keep\n"
                             "a.c.dd = 2\n"
                             "\"q.k\".'e f' = 3\n"
                             "sp . 'x.y' = 4\n"
                             "\"esc\\tpre\".zz = 5\n"
                             "z = 6\n";
    EXPECT_EQ(emit_preserving(d.d), want);
    /* the intermediate tables moved with their keys */
    EXPECT_NE(teptris_node_table_get(path(d.d, "d", "a"), "bb", 2), nullptr);
    EXPECT_EQ(teptris_node_table_get(path(d.d, "d", "a"), "b", 1), nullptr);
    EXPECT_NE(teptris_node_table_get(t, "z", 1), nullptr);
    expect_canonical_agrees(want, d.d);
}

TEST(Cst, RenameKeyInlineTableFreshAndValueReplace) {
    {
        const std::string src = "t = { a = 1, b = 2 }  # keep\nz = 0\n";
        Doc d(parse_cst(src));
        ASSERT_NE(d.d, nullptr);
        const teptris_node* t = path(d.d, "t");
        ASSERT_EQ(teptris_node_table_rename_key(d.d, t, "a", 1, "renamed", 7), TEPTRIS_OK);
        const std::string want = "t = {renamed = 1, b = 2}  # keep\nz = 0\n";
        EXPECT_EQ(emit_preserving(d.d), want);
        EXPECT_EQ(member(t, "a"), nullptr);
        EXPECT_NE(member(t, "renamed"), nullptr);
        expect_canonical_agrees(want, d.d);
    }
    {
        /* an inline table inside an array: the enclosing array re-emits */
        Doc d(parse_cst("t = [ {x = 1}, {x = 2} ]\nz = 0\n"));
        ASSERT_NE(d.d, nullptr);
        const teptris_node* second = teptris_node_array_at(path(d.d, "t"), 1);
        ASSERT_NE(second, nullptr);
        ASSERT_EQ(teptris_node_table_rename_key(d.d, second, "x", 1, "y", 1), TEPTRIS_OK);
        EXPECT_EQ(emit_preserving(d.d), "t = [{x = 1}, {y = 2}]\nz = 0\n");
        expect_canonical_agrees(emit_preserving(d.d), d.d);
    }
    {
        /* a fresh (inserted) key emits under its new name */
        Doc d(parse_cst("a = 1\n"));
        ASSERT_NE(d.d, nullptr);
        const teptris_node* root = teptris_document_root(d.d);
        ASSERT_EQ(teptris_node_table_set_value(d.d, root, "fresh", 5, "2", 1), TEPTRIS_OK);
        ASSERT_EQ(teptris_node_table_rename_key(d.d, root, "fresh", 5, "renamed", 7),
                  TEPTRIS_OK);
        EXPECT_EQ(emit_preserving(d.d), "a = 1\nrenamed = 2\n");
        EXPECT_EQ(member(root, "fresh"), nullptr);
        EXPECT_NE(member(root, "renamed"), nullptr);
        expect_canonical_agrees(emit_preserving(d.d), d.d);
    }
    {
        /* a fresh key in a section */
        Doc d(parse_cst("[t]\nx = 1\n"));
        ASSERT_NE(d.d, nullptr);
        const teptris_node* t = path(d.d, "t");
        ASSERT_EQ(teptris_node_table_set_value(d.d, t, "k", 1, "2", 1), TEPTRIS_OK);
        ASSERT_EQ(teptris_node_table_rename_key(d.d, t, "k", 1, "q", 1), TEPTRIS_OK);
        EXPECT_EQ(emit_preserving(d.d), "[t]\nx = 1\nq = 2\n");
        expect_canonical_agrees(emit_preserving(d.d), d.d);
    }
    {
        /* rename and value replacement compose on one statement */
        Doc d(parse_cst("a = 1  # c\n"));
        ASSERT_NE(d.d, nullptr);
        const teptris_node* root = teptris_document_root(d.d);
        ASSERT_EQ(teptris_node_set_value(d.d, member(root, "a"), "2", 1), TEPTRIS_OK);
        ASSERT_EQ(teptris_node_table_rename_key(d.d, root, "a", 1, "b", 1), TEPTRIS_OK);
        EXPECT_EQ(emit_preserving(d.d), "b = 2  # c\n");
        expect_canonical_agrees(emit_preserving(d.d), d.d);
    }
}

TEST(Cst, RenameKeyRejectionsAndNoop) {
    const std::string src = "a = 1\n"
                            "b = 2\n"
                            "arr = [ 1, 2 ]\n"
                            "[t]\n"
                            "x = 1\n"
                            "[[u]]\n"
                            "y = 2\n"
                            "[imp.sub]\n"
                            "z = 3\n";
    Doc d(parse_cst(src));
    ASSERT_NE(d.d, nullptr);
    const teptris_node* root = teptris_document_root(d.d);
    const teptris_node* t = path(d.d, "t");
    const teptris_node* imp = member(root, "imp");
    ASSERT_NE(t, nullptr);
    ASSERT_NE(imp, nullptr);

    /* absent key */
    EXPECT_EQ(teptris_node_table_rename_key(d.d, root, "nope", 4, "x", 1), TEPTRIS_ERR_STATE);
    /* collision with an existing key of the same table */
    EXPECT_EQ(teptris_node_table_rename_key(d.d, root, "a", 1, "b", 1), TEPTRIS_ERR_ARG);
    /* a section value is structure, not a key: [t], [[u]], implicit */
    EXPECT_EQ(teptris_node_table_rename_key(d.d, root, "t", 1, "q", 1), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_node_table_rename_key(d.d, root, "u", 1, "q", 1), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_node_table_rename_key(d.d, root, "imp", 3, "q", 1), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_node_table_rename_key(d.d, imp, "sub", 3, "q", 1), TEPTRIS_ERR_ARG);
    /* NULL / wrong-kind arguments */
    EXPECT_EQ(teptris_node_table_rename_key(nullptr, root, "a", 1, "b", 1), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_node_table_rename_key(d.d, nullptr, "a", 1, "b", 1), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_node_table_rename_key(d.d, root, nullptr, 1, "b", 1), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_node_table_rename_key(d.d, root, "a", 1, nullptr, 1), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_node_table_rename_key(d.d, member(root, "a"), "a", 1, "b", 1),
              TEPTRIS_ERR_ARG); /* scalar table argument */
    EXPECT_EQ(teptris_node_table_rename_key(d.d, member(root, "arr"), "a", 1, "b", 1),
              TEPTRIS_ERR_ARG); /* array table argument */
    /* invalid new_key: empty, control bytes, invalid UTF-8, embedded NUL */
    EXPECT_EQ(teptris_node_table_rename_key(d.d, root, "a", 1, "", 0), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_node_table_rename_key(d.d, root, "a", 1, "x\ny", 3), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_node_table_rename_key(d.d, root, "a", 1, "x\x01y", 3), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_node_table_rename_key(d.d, root, "a", 1, "x\x7fy", 3), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_node_table_rename_key(d.d, root, "a", 1, "x\xffy", 3), TEPTRIS_ERR_ARG);
    const std::string nul("x\0y", 3);
    EXPECT_EQ(teptris_node_table_rename_key(d.d, root, "a", 1, nul.data(), nul.size()),
              TEPTRIS_ERR_ARG);
    /* the table belongs to another document */
    Doc other(parse_cst("[q]\nz = 1\n"));
    ASSERT_NE(other.d, nullptr);
    EXPECT_EQ(teptris_node_table_rename_key(d.d, path(other.d, "q"), "z", 1, "w", 1),
              TEPTRIS_ERR_STATE);
    /* the document failed to parse */
    teptris_document* bad = nullptr;
    ASSERT_EQ(teptris_parse("a = \n", 5, nullptr, &bad), TEPTRIS_ERR_SYNTAX);
    Doc failed(bad);
    EXPECT_EQ(teptris_node_table_rename_key(failed.d, t, "x", 1, "y", 1), TEPTRIS_ERR_STATE);
    /* a rejected rename leaves the document untouched */
    EXPECT_EQ(emit_preserving(d.d), src);
    EXPECT_NE(member(root, "a"), nullptr);
    EXPECT_NE(member(root, "b"), nullptr);

    /* a dotted-key intermediate table is a section-like value: no */
    Doc dd(parse_cst("dotted.key = 1\n"));
    ASSERT_NE(dd.d, nullptr);
    EXPECT_EQ(teptris_node_table_rename_key(dd.d, teptris_document_root(dd.d), "dotted", 6,
                                            "x", 1),
              TEPTRIS_ERR_ARG);
    /* absent key with new_key == key is still ERR_STATE */
    EXPECT_EQ(teptris_node_table_rename_key(dd.d, teptris_document_root(dd.d), "nope", 4,
                                            "nope", 4),
              TEPTRIS_ERR_STATE);

    /* new_key == key is a no-op OK, source untouched */
    ASSERT_EQ(teptris_node_table_rename_key(d.d, root, "a", 1, "a", 1), TEPTRIS_OK);
    EXPECT_EQ(emit_preserving(d.d), src);
    Doc q(parse_cst("'a' = 1\n"));
    ASSERT_NE(q.d, nullptr);
    ASSERT_EQ(teptris_node_table_rename_key(q.d, teptris_document_root(q.d), "a", 1, "also",
                                            4),
              TEPTRIS_OK);
    EXPECT_EQ(emit_preserving(q.d), "also = 1\n"); /* quoted token replaced */
}

TEST(Cst, RenameKeyRemovedTableAndBuilder) {
    {
        /* a removed section's table is no longer part of the document */
        Doc d(parse_cst("[t]\nx = 1\n"));
        ASSERT_NE(d.d, nullptr);
        const teptris_node* t = path(d.d, "t");
        ASSERT_EQ(teptris_document_table_remove(d.d, t), TEPTRIS_OK);
        EXPECT_EQ(teptris_node_table_rename_key(d.d, t, "x", 1, "y", 1), TEPTRIS_ERR_STATE);
    }
    {
        /* builder document: rename updates the DOM, no source to edit */
        teptris_builder* b = teptris_builder_new();
        ASSERT_NE(b, nullptr);
        ASSERT_EQ(teptris_builder_put_integer(b, "a", 1, 1), TEPTRIS_OK);
        teptris_document* built = nullptr;
        ASSERT_EQ(teptris_builder_finish(b, &built), TEPTRIS_OK);
        teptris_builder_free(b);
        Doc d(built);
        const teptris_node* root = teptris_document_root(d.d);
        ASSERT_EQ(teptris_node_table_rename_key(d.d, root, "a", 1, "b", 1), TEPTRIS_OK);
        EXPECT_EQ(emit_toml(d.d), "b = 1\n");
        EXPECT_EQ(member(root, "a"), nullptr);
        EXPECT_NE(member(root, "b"), nullptr);
    }
}

TEST(Cst, RemoveSectionWithKeysAndNestedSubtrees) {
    const std::string src = "# top\n"
                            "root = 0\n"
                            "[a]\n"
                            "ka = 1  # ka comment\n"
                            "# between\n"
                            "kb = { x = 1 }\n"
                            "[a.b]\n"
                            "kc = 2\n"
                            "[a.b.c]\n"
                            "kd = 3\n"
                            "[z]\n"
                            "kz = 4\n";
    const uint32_t flags[2] = {0, TEPTRIS_OPT_CST};
    for (uint32_t flag : flags) {
        Doc d(parse_cst(src, flag));
        ASSERT_NE(d.d, nullptr);
        const teptris_node* root = teptris_document_root(d.d);
        const teptris_node* ztbl = path(d.d, "z");
        ASSERT_NE(ztbl, nullptr);
        ASSERT_EQ(teptris_document_table_remove(d.d, path(d.d, "a")), TEPTRIS_OK);
        /* headers and key/value lines drop whole lines (trailing
         * comment included); the standalone comment stays */
        const std::string want = "# top\n"
                                 "root = 0\n"
                                 "# between\n"
                                 "[z]\n"
                                 "kz = 4\n";
        EXPECT_EQ(emit_preserving(d.d), want);
        EXPECT_EQ(emit_preserving(d.d), want); /* idempotent */
        EXPECT_EQ(member(root, "a"), nullptr);
        ASSERT_NE(member(root, "z"), nullptr);
        int64_t v = 0;
        ASSERT_EQ(teptris_node_integer(member(root, "root"), &v), TEPTRIS_OK);
        EXPECT_EQ(v, 0);
        expect_canonical_agrees(want, d.d);
        /* removal is not idempotent on the handle */
        ASSERT_EQ(teptris_document_table_remove(d.d, ztbl), TEPTRIS_OK);
        EXPECT_EQ(teptris_document_table_remove(d.d, ztbl), TEPTRIS_ERR_STATE);
    }

    /* remove a nested section only: its subtree goes, the parent stays */
    {
        Doc d(parse_cst(src));
        ASSERT_NE(d.d, nullptr);
        ASSERT_EQ(teptris_document_table_remove(d.d, path(d.d, "a", "b")), TEPTRIS_OK);
        const std::string want = "# top\n"
                                 "root = 0\n"
                                 "[a]\n"
                                 "ka = 1  # ka comment\n"
                                 "# between\n"
                                 "kb = { x = 1 }\n"
                                 "[z]\n"
                                 "kz = 4\n";
        EXPECT_EQ(emit_preserving(d.d), want);
        EXPECT_EQ(path(d.d, "a", "b"), nullptr);
        EXPECT_NE(path(d.d, "a", "ka"), nullptr);
        expect_canonical_agrees(want, d.d);
    }

    /* remove the deepest section only */
    {
        Doc d(parse_cst(src));
        ASSERT_NE(d.d, nullptr);
        ASSERT_EQ(teptris_document_table_remove(d.d, path(d.d, "a", "b", "c")), TEPTRIS_OK);
        const std::string want = "# top\n"
                                 "root = 0\n"
                                 "[a]\n"
                                 "ka = 1  # ka comment\n"
                                 "# between\n"
                                 "kb = { x = 1 }\n"
                                 "[a.b]\n"
                                 "kc = 2\n"
                                 "[z]\n"
                                 "kz = 4\n";
        EXPECT_EQ(emit_preserving(d.d), want);
        expect_canonical_agrees(want, d.d);
    }
}

TEST(Cst, RemoveArrayOfTablesSubtrees) {
    {
        /* removing the parent section drops every descendant
         * [[array-of-tables]] element */
        const std::string src = "[a]\n"
                                "k = 1\n"
                                "[[a.b]]\n"
                                "x = 1\n"
                                "[[a.b]]\n"
                                "x = 2\n"
                                "[c]\n"
                                "y = 3\n";
        Doc d(parse_cst(src));
        ASSERT_NE(d.d, nullptr);
        ASSERT_EQ(teptris_document_table_remove(d.d, path(d.d, "a")), TEPTRIS_OK);
        EXPECT_EQ(emit_preserving(d.d), "[c]\ny = 3\n");
        EXPECT_EQ(member(teptris_document_root(d.d), "a"), nullptr);
        expect_canonical_agrees(emit_preserving(d.d), d.d);
    }
    {
        /* remove array-of-tables elements one at a time (lazy CST) */
        const std::string src = "[a]\n"
                                "k = 1\n"
                                "[[a.b]]\n"
                                "x = 1\n"
                                "y = { z = 2 }\n"
                                "[[a.b]]\n"
                                "x = 3\n";
        Doc d(parse_cst(src, 0));
        ASSERT_NE(d.d, nullptr);
        const teptris_node* a = path(d.d, "a");
        const teptris_node* b = member(a, "b");
        const teptris_node* e0 = teptris_node_array_at(b, 0);
        ASSERT_NE(e0, nullptr);
        ASSERT_EQ(teptris_document_table_remove(d.d, e0), TEPTRIS_OK);
        const std::string want1 = "[a]\n"
                                  "k = 1\n"
                                  "[[a.b]]\n"
                                  "x = 3\n";
        EXPECT_EQ(emit_preserving(d.d), want1);
        EXPECT_EQ(teptris_node_array_length(member(a, "b")), 1u);
        int64_t xv = 0;
        ASSERT_EQ(teptris_node_integer(member(teptris_node_array_at(member(a, "b"), 0), "x"),
                                       &xv),
                  TEPTRIS_OK);
        EXPECT_EQ(xv, 3);
        expect_canonical_agrees(want1, d.d);
        /* the removed element handle is no longer a document member */
        EXPECT_EQ(teptris_document_table_remove(d.d, e0), TEPTRIS_ERR_STATE);

        /* removing the last element empties the array: the entry goes */
        const teptris_node* e1 = teptris_node_array_at(member(a, "b"), 0);
        ASSERT_EQ(teptris_document_table_remove(d.d, e1), TEPTRIS_OK);
        EXPECT_EQ(member(a, "b"), nullptr);
        EXPECT_EQ(emit_preserving(d.d), "[a]\nk = 1\n");
        expect_canonical_agrees(emit_preserving(d.d), d.d);

        /* the explicit parent remains removable */
        ASSERT_EQ(teptris_document_table_remove(d.d, a), TEPTRIS_OK);
        EXPECT_EQ(emit_preserving(d.d), "");
        EXPECT_EQ(emit_toml(d.d), "");
    }
    {
        /* top-level array of tables, drained element by element */
        Doc d(parse_cst("[[t]]\nx = 1\n[[t]]\nx = 2\n"));
        ASSERT_NE(d.d, nullptr);
        const teptris_node* root = teptris_document_root(d.d);
        ASSERT_EQ(teptris_document_table_remove(d.d, teptris_node_array_at(member(root, "t"), 0)),
                  TEPTRIS_OK);
        EXPECT_EQ(emit_preserving(d.d), "[[t]]\nx = 2\n");
        expect_canonical_agrees(emit_preserving(d.d), d.d);
        ASSERT_EQ(teptris_document_table_remove(d.d, teptris_node_array_at(member(root, "t"), 0)),
                  TEPTRIS_OK);
        EXPECT_EQ(member(root, "t"), nullptr);
        EXPECT_EQ(emit_preserving(d.d), "");
        EXPECT_EQ(emit_toml(d.d), "");
    }
    {
        /* an implicit parent created by [[a.b]] is pruned with the last
         * element, so canonical and preserving emits agree */
        Doc d(parse_cst("[[a.b]]\nx = 1\n"));
        ASSERT_NE(d.d, nullptr);
        const teptris_node* root = teptris_document_root(d.d);
        const teptris_node* elem = teptris_node_array_at(member(path(d.d, "a"), "b"), 0);
        ASSERT_NE(elem, nullptr);
        ASSERT_EQ(teptris_document_table_remove(d.d, elem), TEPTRIS_OK);
        EXPECT_EQ(member(root, "a"), nullptr);
        EXPECT_EQ(emit_preserving(d.d), "");
        EXPECT_EQ(emit_toml(d.d), "");
    }
    {
        /* an implicit parent with a surviving sibling section stays */
        Doc d(parse_cst("[a.b]\nx = 1\n[a.c]\ny = 2\n"));
        ASSERT_NE(d.d, nullptr);
        ASSERT_EQ(teptris_document_table_remove(d.d, path(d.d, "a", "b")), TEPTRIS_OK);
        const std::string want = "[a.c]\ny = 2\n";
        EXPECT_EQ(emit_preserving(d.d), want);
        EXPECT_EQ(member(path(d.d, "a"), "b"), nullptr);
        EXPECT_NE(member(path(d.d, "a"), "c"), nullptr);
        expect_canonical_agrees(want, d.d);
    }
    {
        /* a sub-table of an array-of-tables element belongs to that
         * element only */
        Doc d(parse_cst("[[a]]\nx = 1\n[a.sub]\ny = 2\n[[a]]\nx = 3\n"));
        ASSERT_NE(d.d, nullptr);
        const teptris_node* root = teptris_document_root(d.d);
        const teptris_node* first = teptris_node_array_at(member(root, "a"), 0);
        ASSERT_NE(first, nullptr);
        ASSERT_EQ(teptris_document_table_remove(d.d, first), TEPTRIS_OK);
        EXPECT_EQ(emit_preserving(d.d), "[[a]]\nx = 3\n");
        EXPECT_EQ(teptris_node_array_length(member(root, "a")), 1u);
        expect_canonical_agrees(emit_preserving(d.d), d.d);
    }
    {
        /* the array node removes the whole [[items]] section */
        Doc d(parse_cst("[[items]]\nx = 1\n[[items]]\nx = 2\n[z]\nq = 3\n"));
        ASSERT_NE(d.d, nullptr);
        const teptris_node* root = teptris_document_root(d.d);
        const teptris_node* items = member(root, "items");
        ASSERT_NE(items, nullptr);
        ASSERT_EQ(teptris_document_table_remove(d.d, items), TEPTRIS_OK);
        const std::string want = "[z]\nq = 3\n";
        EXPECT_EQ(emit_preserving(d.d), want);
        EXPECT_EQ(member(root, "items"), nullptr);
        EXPECT_EQ(teptris_document_table_remove(d.d, items), TEPTRIS_ERR_STATE);
        expect_canonical_agrees(want, d.d);
    }
    {
        /* a nested [[a.b]] array node removes only that section */
        Doc d(parse_cst("[a]\nk = 1\n[[a.b]]\nx = 1\n[[a.b]]\nx = 2\n[c]\ny = 3\n"));
        ASSERT_NE(d.d, nullptr);
        const teptris_node* root = teptris_document_root(d.d);
        ASSERT_EQ(teptris_document_table_remove(d.d, member(path(d.d, "a"), "b")),
                  TEPTRIS_OK);
        const std::string want = "[a]\nk = 1\n[c]\ny = 3\n";
        EXPECT_EQ(emit_preserving(d.d), want);
        EXPECT_EQ(member(path(d.d, "a"), "b"), nullptr);
        EXPECT_NE(member(path(d.d, "a"), "k"), nullptr);
        expect_canonical_agrees(want, d.d);
    }
    {
        /* a sole [[a.b]] array node prunes its implicit parent */
        Doc d(parse_cst("[[a.b]]\nx = 1\n"));
        ASSERT_NE(d.d, nullptr);
        const teptris_node* root = teptris_document_root(d.d);
        ASSERT_EQ(teptris_document_table_remove(d.d, member(path(d.d, "a"), "b")),
                  TEPTRIS_OK);
        EXPECT_EQ(member(root, "a"), nullptr);
        EXPECT_EQ(emit_preserving(d.d), "");
        EXPECT_EQ(emit_toml(d.d), "");
    }
}

TEST(Cst, RemoveSectionRejectionsAndBuilder) {
    const std::string src = "[t]\n"
                            "x = 1\n"
                            "inline = { a = 1 }\n"
                            "arr = [1, 2]\n"
                            "[[u]]\n"
                            "y = 2\n"
                            "[imp.sub]\n"
                            "z = 3\n";
    Doc d(parse_cst(src));
    ASSERT_NE(d.d, nullptr);
    const teptris_node* root = teptris_document_root(d.d);

    /* NULL and non-table arguments */
    EXPECT_EQ(teptris_document_table_remove(nullptr, path(d.d, "t")), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_document_table_remove(d.d, nullptr), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_document_table_remove(d.d, path(d.d, "t", "x")), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_document_table_remove(d.d, path(d.d, "t", "arr")), TEPTRIS_ERR_ARG);
    /* root, inline tables, implicit parents */
    EXPECT_EQ(teptris_document_table_remove(d.d, root), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_document_table_remove(d.d, path(d.d, "t", "inline")), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_document_table_remove(d.d, path(d.d, "imp")), TEPTRIS_ERR_ARG);
    /* a dotted-key intermediate has no header to remove */
    Doc dd(parse_cst("dotted.key = 1\n"));
    ASSERT_NE(dd.d, nullptr);
    EXPECT_EQ(teptris_document_table_remove(dd.d, path(dd.d, "dotted")), TEPTRIS_ERR_ARG);
    /* a table from another document */
    Doc other(parse_cst("[q]\nz = 1\n"));
    ASSERT_NE(other.d, nullptr);
    EXPECT_EQ(teptris_document_table_remove(d.d, path(other.d, "q")), TEPTRIS_ERR_STATE);
    /* failed parse document */
    teptris_document* bad = nullptr;
    ASSERT_EQ(teptris_parse("a = \n", 5, nullptr, &bad), TEPTRIS_ERR_SYNTAX);
    Doc failed(bad);
    EXPECT_EQ(teptris_document_table_remove(failed.d, path(other.d, "q")), TEPTRIS_ERR_STATE);
    /* every rejection left the source untouched */
    EXPECT_EQ(emit_preserving(d.d), src);

    /* the accepted ones still work on the same document */
    ASSERT_EQ(teptris_document_table_remove(d.d, path(d.d, "imp", "sub")), TEPTRIS_OK);
    EXPECT_EQ(member(root, "imp"), nullptr); /* empty implicit parent pruned */
    ASSERT_EQ(teptris_document_table_remove(d.d, path(d.d, "t")), TEPTRIS_OK);
    const std::string want = "[[u]]\ny = 2\n";
    EXPECT_EQ(emit_preserving(d.d), want);
    expect_canonical_agrees(want, d.d);
    ASSERT_EQ(teptris_document_table_remove(d.d, teptris_node_array_at(member(root, "u"), 0)),
              TEPTRIS_OK);
    EXPECT_EQ(emit_preserving(d.d), "");
    EXPECT_EQ(emit_toml(d.d), "");

    /* builder document: DOM removal, canonical emit only */
    teptris_builder* b = teptris_builder_new();
    ASSERT_NE(b, nullptr);
    ASSERT_EQ(teptris_builder_put_integer(b, "a", 1, 1), TEPTRIS_OK);
    ASSERT_EQ(teptris_builder_open_table(b, "t", 1), TEPTRIS_OK);
    ASSERT_EQ(teptris_builder_put_integer(b, "k", 1, 9), TEPTRIS_OK);
    ASSERT_EQ(teptris_builder_close(b), TEPTRIS_OK);
    teptris_document* built = nullptr;
    ASSERT_EQ(teptris_builder_finish(b, &built), TEPTRIS_OK);
    teptris_builder_free(b);
    Doc bd(built);
    const teptris_node* broot = teptris_document_root(bd.d);
    const teptris_node* bt = member(broot, "t");
    ASSERT_NE(bt, nullptr);
    ASSERT_EQ(teptris_document_table_remove(bd.d, bt), TEPTRIS_OK);
    EXPECT_EQ(emit_toml(bd.d), "a = 1\n");
    EXPECT_EQ(member(broot, "t"), nullptr);
    EXPECT_EQ(teptris_document_table_remove(bd.d, bt), TEPTRIS_ERR_STATE);
    char* buf = nullptr;
    size_t len = 0;
    EXPECT_EQ(teptris_document_emit_preserving(bd.d, &buf, &len), TEPTRIS_ERR_STATE);
}

TEST(Cst, RemoveSectionCrlfAndMultiline) {
    const std::string src = "[a]\r\n"
                            "m = \"\"\"\r\n"
                            "line\r\n"
                            "\"\"\"  # t\r\n"
                            "[[a.b]]\r\n"
                            "x = 1\r\n"
                            "[c]\r\n"
                            "k = 2\r\n";
    Doc d(parse_cst(src));
    ASSERT_NE(d.d, nullptr);
    ASSERT_EQ(teptris_document_table_remove(d.d, path(d.d, "a")), TEPTRIS_OK);
    const std::string want = "[c]\r\nk = 2\r\n";
    EXPECT_EQ(emit_preserving(d.d), want);
    expect_canonical_agrees(want, d.d);
}

TEST(Cst, LargeSingleTableEmitFindsEntriesByValue) {
    /* fuzz_cst timeout regression: the rename check looked up each
     * keyvalue's entry by scanning the owner table (O(n^2) for a single
     * table with tens of thousands of keys — the 452 KB datetime_heavy
     * seed spent 6.3 s under sanitizers). Emit must stay linear and the
     * rename splice must still find the right entry for its value. */
    const int kKeys = 12000;
    std::string src;
    for (int i = 0; i < kKeys; i++) {
        src += "k" + std::to_string(i) + " = " + std::to_string(i) + "\n";
    }
    Doc d(parse_cst(src));
    ASSERT_NE(d.d, nullptr);
    const teptris_node* root = teptris_document_root(d.d);
    ASSERT_EQ(teptris_node_table_rename_key(d.d, root, "k11999", 6, "last", 4), TEPTRIS_OK);
    ASSERT_EQ(teptris_node_table_rename_key(d.d, root, "k5999", 5, "mid", 3), TEPTRIS_OK);
    std::string want = src;
    const std::string from_mid = "k5999 = 5999\n";
    const std::string from_last = "k11999 = 11999\n";
    size_t p = want.find(from_mid);
    ASSERT_NE(p, std::string::npos);
    want.replace(p, from_mid.size(), "mid = 5999\n");
    p = want.find(from_last);
    ASSERT_NE(p, std::string::npos);
    want.replace(p, from_last.size(), "last = 11999\n");
    const std::string got = emit_preserving(d.d);
    EXPECT_EQ(got, want);
    EXPECT_EQ(emit_preserving(d.d), want); /* idempotent */
    expect_canonical_agrees(want, d.d);
}
