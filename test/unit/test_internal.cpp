#include <cstdint>

#include "teptris/memory/arena.h"
#include "teptris/teptris.h"
#include "teptris/version.h"

#include "util.hpp"

TEST(Arena, AllocAlignsAndDistincts)
{
    teptris_arena a;
    teptris_arena_init(&a);
    void *p1 = teptris_arena_alloc(&a, 1);
    void *p2 = teptris_arena_alloc(&a, 24);
    ASSERT_NE(p1, nullptr);
    ASSERT_NE(p2, nullptr);
    EXPECT_NE(p1, p2);
    EXPECT_EQ((uintptr_t)p1 % 16, 0u);
    EXPECT_EQ((uintptr_t)p2 % 16, 0u);
    teptris_arena_destroy(&a);
}

TEST(Arena, TryGrowTailOnly)
{
    teptris_arena a;
    teptris_arena_init(&a);
    char *p1 = (char *)teptris_arena_alloc(&a, 8);
    char *p2 = (char *)teptris_arena_alloc(&a, 8);
    /* p1 is not the tail: growth must fail */
    EXPECT_EQ(teptris_arena_try_grow(&a, p1, 8, 16), nullptr);
    /* p2 is the tail: growth in place */
    EXPECT_EQ(teptris_arena_try_grow(&a, p2, 8, 16), (void *)p2);
    /* non-growth shrink is rejected */
    EXPECT_EQ(teptris_arena_try_grow(&a, p2, 16, 8), nullptr);
    teptris_arena_destroy(&a);
}

TEST(Arena, LargeAllocationGetsOwnBlock)
{
    teptris_arena a;
    teptris_arena_init(&a);
    void *big = teptris_arena_alloc(&a, 10u * 1024u * 1024u);
    ASSERT_NE(big, nullptr);
    memset(big, 0xAB, 10u * 1024u * 1024u);
    void *small = teptris_arena_alloc(&a, 4);
    EXPECT_NE(small, nullptr);
    teptris_arena_destroy(&a);
}

TEST(Arena, ReserveSizesTheFirstBlock)
{
    /* a small document gets a document-sized first block (floor 4 KiB)
     * instead of the 64 KiB default: the malloc/free of that block is a
     * fixed per-parse cost that dominated small parses */
    teptris_arena a;
    teptris_arena_init(&a);
    teptris_arena_reserve(&a, 2048);
    ASSERT_NE(teptris_arena_alloc(&a, 16), nullptr);
    ASSERT_NE(a.head, nullptr);
    EXPECT_EQ(a.head->cap, 4096u);
    teptris_arena_destroy(&a);

    teptris_arena b;
    teptris_arena_init(&b);
    teptris_arena_reserve(&b, 8192);
    ASSERT_NE(teptris_arena_alloc(&b, 16), nullptr);
    ASSERT_NE(b.head, nullptr);
    EXPECT_EQ(b.head->cap, 8192u);
    teptris_arena_destroy(&b);

    /* at or above the default block size the default is kept */
    teptris_arena c;
    teptris_arena_init(&c);
    teptris_arena_reserve(&c, 64u * 1024u);
    ASSERT_NE(teptris_arena_alloc(&c, 16), nullptr);
    ASSERT_NE(c.head, nullptr);
    EXPECT_EQ(c.head->cap, 64u * 1024u);
    teptris_arena_destroy(&c);
}

TEST(Api, VersionAndStatusStrings)
{
    EXPECT_STREQ(teptris_version_string(), TEPTRIS_VERSION_STRING);
    EXPECT_STREQ(teptris_status_string(TEPTRIS_OK), "ok");
    EXPECT_STREQ(teptris_status_string(TEPTRIS_ERR_SYNTAX), "syntax error");
}

TEST(Api, EmptyDocumentIsEmptyTable)
{
    teptris_document *doc = parse_ok("");
    ASSERT_NE(doc, nullptr);
    DocGuard g(doc);
    const teptris_node *root = teptris_document_root(doc);
    ASSERT_NE(root, nullptr);
    EXPECT_EQ(teptris_node_kind(root), TEPTRIS_TABLE);
    EXPECT_EQ(teptris_node_table_length(root), 0u);
    EXPECT_EQ(emit_json(doc), "{}");
}

TEST(Api, NullGuards)
{
    teptris_document *doc = nullptr;
    EXPECT_EQ(teptris_parse("a=1", 3, nullptr, &doc), TEPTRIS_OK);
    DocGuard g(doc);
    EXPECT_EQ(teptris_node_table_get(nullptr, "a", 1), nullptr);
    teptris_view v;
    const teptris_node *root = teptris_document_root(doc);
    const teptris_node *a = get(root, "a");
    ASSERT_NE(a, nullptr);
    EXPECT_EQ(teptris_node_integer(get(root, "nope"), nullptr), TEPTRIS_ERR_ARG);
    EXPECT_EQ(teptris_node_string(a, &v), TEPTRIS_ERR_ARG); /* int is not string */
    teptris_document_free(nullptr); /* no crash */
}
