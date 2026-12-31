/* LSP protocol layer (issue #278): JSON DOM parse/serialize and
 * Content-Length framing (lsp_message_read / lsp_message_write) — the
 * wire contract the CLI LSP session tests exercise end to end. */
#include <cstdio>
#include <cstring>
#include <string>

#include <gtest/gtest.h>

#include "lsp_proto.h"

namespace {

std::string read_all_file(FILE* f) {
    long pos = ftell(f);
    rewind(f);
    std::string s;
    char buf[512];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        s.append(buf, n);
    }
    fseek(f, pos, SEEK_SET);
    return s;
}

FILE* file_with(const std::string& bytes) {
    FILE* f = tmpfile();
    if (f == nullptr) {
        return nullptr;
    }
    if (!bytes.empty()) {
        fwrite(bytes.data(), 1, bytes.size(), f);
    }
    rewind(f);
    return f;
}

std::string str(const lsp_buf& b) {
    return std::string(b.data != nullptr ? b.data : "", b.len);
}

} // namespace

TEST(LspProtoBuf, AppendAndJsonString) {
    lsp_buf b;
    lsp_buf_init(&b);
    lsp_buf_puts(&b, "ab");
    lsp_buf_append(&b, "cde", 2);
    lsp_buf_putc(&b, '!');
    EXPECT_EQ(str(b), "abcd!");
    EXPECT_EQ(b.data[b.len], '\0');

    lsp_buf_reset(&b);
    lsp_buf_put_json_string(&b, "a\"b\\c\n\t\x01", 8);
    EXPECT_EQ(str(b), "\"a\\\"b\\\\c\\n\\t\\u0001\"");

    lsp_buf_reset(&b);
    lsp_buf_put_uint(&b, 0);
    lsp_buf_putc(&b, ',');
    lsp_buf_put_uint(&b, 1234567890ULL);
    EXPECT_EQ(str(b), "0,1234567890");

    lsp_buf_reset(&b);
    lsp_buf_put_json_cstr(&b, "plain \xc3\xa9");
    EXPECT_EQ(str(b), "\"plain \xc3\xa9\"");
    lsp_buf_free(&b);
}

TEST(LspProtoJson, ParseObjectAndAccessors) {
    const char* src = "{\"a\": 1, \"b\": [true, false, null, -2.5e3], "
                      "\"s\": \"x\\n\\u00e9\\ud83d\\ude00\", \"o\": {\"k\": \"v\"}}";
    lsp_json* v = lsp_json_parse(src, strlen(src));
    ASSERT_NE(v, nullptr);
    EXPECT_EQ(lsp_json_kind_of(v), LSP_JSON_OBJECT);

    const char* raw = nullptr;
    size_t rlen = 0;
    ASSERT_EQ(lsp_json_number_raw(lsp_json_obj_get(v, "a"), &raw, &rlen), 1);
    EXPECT_EQ(std::string(raw, rlen), "1");

    const lsp_json* b = lsp_json_obj_get(v, "b");
    ASSERT_EQ(lsp_json_arr_len(b), 4u);
    int bv = -1;
    ASSERT_EQ(lsp_json_bool(lsp_json_arr_at(b, 0), &bv), 1);
    EXPECT_EQ(bv, 1);
    ASSERT_EQ(lsp_json_bool(lsp_json_arr_at(b, 1), &bv), 1);
    EXPECT_EQ(bv, 0);
    EXPECT_EQ(lsp_json_kind_of(lsp_json_arr_at(b, 2)), LSP_JSON_NULL);
    ASSERT_EQ(lsp_json_number_raw(lsp_json_arr_at(b, 3), &raw, &rlen), 1);
    EXPECT_EQ(std::string(raw, rlen), "-2.5e3");
    EXPECT_EQ(lsp_json_arr_at(b, 4), nullptr);
    EXPECT_EQ(lsp_json_bool(lsp_json_arr_at(b, 2), &bv), 0);

    const char* s = nullptr;
    size_t slen = 0;
    ASSERT_EQ(lsp_json_string(lsp_json_obj_get(v, "s"), &s, &slen), 1);
    EXPECT_EQ(std::string(s, slen), "x\n\xc3\xa9\xf0\x9f\x98\x80");

    const char* k = nullptr;
    size_t klen = 0;
    ASSERT_EQ(lsp_json_string(lsp_json_obj_get(lsp_json_obj_get(v, "o"), "k"), &k, &klen), 1);
    EXPECT_EQ(std::string(k, klen), "v");
    EXPECT_EQ(lsp_json_obj_get(v, "missing"), nullptr);
    EXPECT_EQ(lsp_json_obj_get(lsp_json_arr_at(b, 0), "a"), nullptr);
    lsp_json_free(v);
}

TEST(LspProtoJson, ParseEscapesAndEmbeddedNul) {
    /* "a\u0000b" keeps its NUL and length */
    const char* src = "{\"a\\u0000b\":\"\\u0000\"}";
    lsp_json* v = lsp_json_parse(src, strlen(src));
    ASSERT_NE(v, nullptr);
    /* the key contains a NUL, so a C-string lookup cannot see it */
    EXPECT_EQ(lsp_json_obj_get(v, "a"), nullptr);
    lsp_buf b;
    lsp_buf_init(&b);
    lsp_json_write(&b, v);
    EXPECT_EQ(str(b), "{\"a\\u0000b\":\"\\u0000\"}");
    lsp_buf_free(&b);
    lsp_json_free(v);
}

TEST(LspProtoJson, DuplicateKeyReturnsLast) {
    const char* src = "{\"k\":1,\"k\":2}";
    lsp_json* v = lsp_json_parse(src, strlen(src));
    ASSERT_NE(v, nullptr);
    const char* raw = nullptr;
    size_t rlen = 0;
    ASSERT_EQ(lsp_json_number_raw(lsp_json_obj_get(v, "k"), &raw, &rlen), 1);
    EXPECT_EQ(std::string(raw, rlen), "2");
    lsp_json_free(v);
}

TEST(LspProtoJson, RejectsMalformed) {
    const char* bad[] = {
        "",
        "{",
        "{\"a\":}",
        "{\"a\":1,}",
        "[1,]",
        "{\"a\" 1}",
        "01",
        "+1",
        "1.",
        ".5",
        "\"unterminated",
        "\"bad\\qescape\"",
        "\"\\ud800\"",      /* lone high surrogate */
        "\"\\udc00\"",      /* lone low surrogate */
        "\"raw\nnewline\"", /* raw control byte */
        "{} trailing",
        "tru",
    };
    for (const char* s : bad) {
        lsp_json* v = lsp_json_parse(s, strlen(s));
        EXPECT_EQ(v, nullptr) << "should reject: " << s;
        lsp_json_free(v);
    }
}

TEST(LspProtoJson, WriteRoundTrip) {
    const char* src = "{\"a\":[1,2.5,true,false,null],\"s\":\"line\\n\\\"q\\\"\\u0001\","
                      "\"e\":{}}";
    lsp_json* v = lsp_json_parse(src, strlen(src));
    ASSERT_NE(v, nullptr);
    lsp_buf b;
    lsp_buf_init(&b);
    lsp_json_write(&b, v);
    EXPECT_EQ(str(b), src);
    lsp_buf_free(&b);
    lsp_json_free(v);
}

TEST(LspProtoFraming, WriteExactBytesAndReadBack) {
    FILE* f = tmpfile();
    ASSERT_NE(f, nullptr);
    ASSERT_EQ(lsp_message_write(f, "{\"x\":1}", 7), 0);
    ASSERT_EQ(lsp_message_write(f, "", 0), 0);
    rewind(f);
    EXPECT_EQ(read_all_file(f), "Content-Length: 7\r\n\r\n{\"x\":1}"
                                "Content-Length: 0\r\n\r\n");
    EXPECT_EQ(fseek(f, 0, SEEK_SET), 0);

    char* body = nullptr;
    size_t len = 0;
    ASSERT_EQ(lsp_message_read(f, &body, &len), 1);
    EXPECT_EQ(std::string(body, len), "{\"x\":1}");
    EXPECT_EQ(len, 7u);
    EXPECT_EQ(body[len], '\0');
    free(body);

    body = nullptr;
    len = 99;
    ASSERT_EQ(lsp_message_read(f, &body, &len), 1);
    EXPECT_EQ(std::string(body, len), "");
    EXPECT_EQ(len, 0u);
    free(body);

    body = nullptr;
    EXPECT_EQ(lsp_message_read(f, &body, &len), 0); /* clean EOF */
    fclose(f);
}

TEST(LspProtoFraming, AcceptsCaseExtraHeadersAndLf) {
    /* lower-case header name, an extra Content-Type header, LF-only
     * line endings (CMake script files are written this way on some
     * platforms) */
    std::string msg = "content-length: 5\n"
                      "Content-Type: application/vscode-jsonrpc; charset=utf-8\n"
                      "\n"
                      "hello";
    FILE* f = file_with(msg);
    ASSERT_NE(f, nullptr);
    char* body = nullptr;
    size_t len = 0;
    ASSERT_EQ(lsp_message_read(f, &body, &len), 1);
    EXPECT_EQ(std::string(body, len), "hello");
    free(body);
    fclose(f);

    /* CRLF with whitespace around the value and an unknown header */
    msg = "Content-Length:  5 \r\nX-Other: 1\r\n\r\nhello";
    f = file_with(msg);
    ASSERT_NE(f, nullptr);
    body = nullptr;
    len = 0;
    ASSERT_EQ(lsp_message_read(f, &body, &len), 1);
    EXPECT_EQ(std::string(body, len), "hello");
    free(body);
    fclose(f);
}

TEST(LspProtoFraming, RejectsMalformedFrames) {
    const char* bad[] = {
        "Content-Length: 5\r\n\r\nhel",       /* truncated body */
        "Content-Length: 5\r\n",              /* EOF in headers */
        "Content-Type: text/plain\r\n\r\n{}", /* missing length */
        "Content-Length: abc\r\n\r\n",        /* non-numeric */
        "Content-Length: -1\r\n\r\n",         /* negative */
        "Content-Length: 1\r\n\r\nabcd",      /* body length 1, ok? */
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        FILE* f = file_with(bad[i]);
        ASSERT_NE(f, nullptr);
        char* body = nullptr;
        size_t len = 0;
        int r = lsp_message_read(f, &body, &len);
        if (i + 1 == sizeof bad / sizeof bad[0]) {
            /* a trailing body is simply the NEXT frame's garbage: the
             * first read succeeds and the leftover is rejected next */
            ASSERT_EQ(r, 1);
            EXPECT_EQ(std::string(body, len), "a");
            free(body);
            body = nullptr;
            EXPECT_EQ(lsp_message_read(f, &body, &len), -1);
        } else {
            EXPECT_EQ(r, -1) << "case " << i << ": " << bad[i];
            free(body);
        }
        fclose(f);
    }

    /* a header line with no colon */
    FILE* f = file_with("NoColonHere\r\n\r\n{}");
    ASSERT_NE(f, nullptr);
    char* body = nullptr;
    size_t len = 0;
    EXPECT_EQ(lsp_message_read(f, &body, &len), -1);
    free(body);
    fclose(f);

    /* a clean empty input is EOF, not an error */
    f = tmpfile();
    ASSERT_NE(f, nullptr);
    body = nullptr;
    EXPECT_EQ(lsp_message_read(f, &body, &len), 0);
    fclose(f);
}

TEST(LspProtoFraming, BodyMayContainNulBytes) {
    std::string msg("Content-Length: 3\r\n\r\na", 22);
    msg.push_back('\0');
    msg.push_back('b');
    FILE* f = tmpfile();
    ASSERT_NE(f, nullptr);
    fwrite(msg.data(), 1, msg.size(), f);
    rewind(f);
    char* body = nullptr;
    size_t len = 0;
    ASSERT_EQ(lsp_message_read(f, &body, &len), 1);
    EXPECT_EQ(len, 3u);
    EXPECT_EQ(body[0], 'a');
    EXPECT_EQ(body[1], '\0');
    EXPECT_EQ(body[2], 'b');
    EXPECT_EQ(body[3], '\0');
    free(body);
    fclose(f);
}
