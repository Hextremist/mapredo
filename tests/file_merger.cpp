#include <cstdio>
#include <fstream>
#include <sstream>

#include <gtest/gtest.h>

#include "file_merger.h"

template <class T>
static void check_merge (bool reverse, const char* first, const char* second,
                         const char* expected)
{
    struct reducer : mapredo::mapreducer<T>
    {
        void map (char*, int, mapredo::mcollector&) override { FAIL(); }
        void reduce (T, mapredo::valuelist<T>&, mapredo::rcollector&) override
        {
            FAIL();
        }
    } plugin;

    std::ofstream ("merge_first") << first;
    std::ofstream ("merge_second") << second;
    file_merger merger (plugin, {"merge_first", "merge_second"}, ".", 0, 3);

    // Inspect the intermediate run before the final reducer sees it.
    const auto saved = settings::instance();
    settings::instance().set_reverse_sort (reverse);
    auto files = merger.merge_to_files();
    settings::instance() = saved;

    ASSERT_FALSE (merger.exception_ptr());
    ASSERT_EQ (1u, files.size());
    std::ifstream input (files.front());
    std::ostringstream result;
    result << input.rdbuf();
    EXPECT_EQ (expected, result.str());
    input.close();
    EXPECT_EQ (0, std::remove (files.front().c_str()));
}

TEST(file_merger, reverse_strings)
{
    check_merge<char*> (true, "z\na\n", "b\n", "z\nb\na\n");
}

TEST(file_merger, fractional_keys)
{
    check_merge<double> (false, "0.25\tA\n0.75\tC\n", "0.5\tB\n",
                         "0.25\tA\n0.5\tB\n0.75\tC\n");
}

TEST(file_merger, integer_difference_wider_than_int)
{
    check_merge<int64_t> (false, "0\n4294967297\n", "1\n", "0\n1\n4294967297\n");
}

TEST(file_merger, wide_integer_range)
{
    check_merge<int64_t> (false, "-9223372036854775808\n9223372036854775807\n",
                          "-9223372036854775807\n",
                          "-9223372036854775808\n-9223372036854775807\n"
                          "9223372036854775807\n");
}
