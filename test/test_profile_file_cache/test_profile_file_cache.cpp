// ProfileFileCache.h: a kept text is the last one put, a changed file is never served from the old text, the limit holds.
#include <display/core/ProfileFileCache.h>
#include <string>
#include <unity.h>

void setUp() {}
void tearDown() {}

namespace {
void *noMemory(size_t) { return nullptr; }

std::string textOf(const ProfileFileCache &cache, const char *id) {
    const auto *entry = cache.find(id);
    return entry == nullptr ? "(none)" : std::string(entry->text(), entry->size);
}

bool put(ProfileFileCache &cache, const char *id, const std::string &text) { return cache.put(id, text.data(), text.size()); }
} // namespace

void test_texts_are_kept_per_id() {
    ProfileFileCache cache(malloc);
    TEST_ASSERT_NULL(cache.find("flush"));
    TEST_ASSERT_TRUE(put(cache, "flush", "{\"a\":1}"));
    TEST_ASSERT_TRUE(put(cache, "flush2", "{\"b\":22}"));
    TEST_ASSERT_EQUAL_STRING("{\"a\":1}", textOf(cache, "flush").c_str());
    TEST_ASSERT_EQUAL_STRING("{\"b\":22}", textOf(cache, "flush2").c_str());
    TEST_ASSERT_NULL(cache.find("flus"));
}

void test_a_new_text_replaces_the_old_one() {
    ProfileFileCache cache(malloc);
    put(cache, "a", std::string(100, 'x'));
    const size_t before = cache.bytes();
    put(cache, "a", std::string(40, 'y'));
    TEST_ASSERT_EQUAL_STRING(std::string(40, 'y').c_str(), textOf(cache, "a").c_str());
    TEST_ASSERT_EQUAL(before - 60, cache.bytes());
}

void test_erased_files_are_gone_and_the_others_stay() {
    ProfileFileCache cache(malloc);
    for (const char *id : {"a", "b", "c"})
        put(cache, id, id);
    cache.erase("b"); // in the middle
    cache.erase("b"); // again, and one that never existed
    cache.erase("d");
    TEST_ASSERT_NULL(cache.find("b"));
    TEST_ASSERT_EQUAL_STRING("a", textOf(cache, "a").c_str());
    TEST_ASSERT_EQUAL_STRING("c", textOf(cache, "c").c_str());
    cache.erase("c"); // the first and the last link
    cache.erase("a");
    TEST_ASSERT_EQUAL(0, cache.bytes());
}

void test_past_the_limit_nothing_is_kept_not_even_the_old_text() {
    ProfileFileCache cache(malloc, 400);
    TEST_ASSERT_TRUE(put(cache, "a", std::string(100, 'x')));
    TEST_ASSERT_TRUE(put(cache, "b", std::string(100, 'y')));
    TEST_ASSERT_FALSE(put(cache, "a", std::string(1000, 'z')));
    TEST_ASSERT_NULL(cache.find("a"));
    TEST_ASSERT_NOT_NULL(cache.find("b"));
    TEST_ASSERT_TRUE(put(cache, "c", std::string(100, 'w'))); // the space of the dropped text is free again
    TEST_ASSERT_TRUE(cache.bytes() <= 400);
}

void test_without_memory_nothing_is_kept() {
    ProfileFileCache cache(noMemory);
    TEST_ASSERT_FALSE(put(cache, "a", "text"));
    TEST_ASSERT_NULL(cache.find("a"));
    TEST_ASSERT_EQUAL(0, cache.bytes());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_texts_are_kept_per_id);
    RUN_TEST(test_a_new_text_replaces_the_old_one);
    RUN_TEST(test_erased_files_are_gone_and_the_others_stay);
    RUN_TEST(test_past_the_limit_nothing_is_kept_not_even_the_old_text);
    RUN_TEST(test_without_memory_nothing_is_kept);
    return UNITY_END();
}
