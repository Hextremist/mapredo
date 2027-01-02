#include <algorithm>
#include <functional>
#include <set>
#include <string>

#include <gtest/gtest.h>

#include "sorter_buffer.h"

TEST(sorter_buffer, scans_ordered_runs_once)
{
    sorter_buffer buffer (0x10000, 3.0);
    for (size_t count : {0, 1, 64, 65})
    {
        buffer.clear();
        for (size_t i = 0; i < count; ++i)
        {
            std::string row = std::to_string(900 - i / 2) + "\tsame";
            buffer.add (row.data(), 3, row.size());
        }

        size_t comparisons = 0;
        buffer.sort ([&](const lookup& left, const lookup& right) {
            ++comparisons;
            return right < left;
        });
        EXPECT_EQ (count ? count - 1 : 0, comparisons);
    }
}

TEST(sorter_buffer, detects_each_adjacent_inversion)
{
    sorter_buffer buffer (0x10000, 3.0);
    for (const std::string ordered : {"abcdefg", "abcdefgh"})
    {
        for (size_t i = 1; i < ordered.size(); ++i)
        {
            buffer.clear();
            std::string keys = ordered;
            std::swap (keys[i - 1], keys[i]);
            for (char key : keys) buffer.add (&key, 1, 1);

            buffer.sort (std::less<lookup>());
            for (size_t j = 0; j < ordered.size(); ++j)
            {
                EXPECT_EQ (ordered[j], *buffer.lookup()[j].keyvalue());
            }
        }
    }
}

TEST(sorter_buffer, sorts_equal_keys_with_distinct_values)
{
    sorter_buffer buffer (0x10000, 3.0);
    std::multiset<std::string> expected;
    for (int i = 0; i < 128; ++i)
    {
        // Equal lengths force the check to look beyond the key.
        const std::string row = "key\t" + std::to_string(1000 + i);
        buffer.add (row.data(), 3, row.size());
        expected.insert (row + '\n');
    }

    size_t comparisons = 0;
    buffer.sort ([&](const lookup& left, const lookup& right) {
        ++comparisons;
        return left < right;
    });
    // A scan alone would make exactly one comparison per adjacent pair.
    EXPECT_GT (comparisons, expected.size() - 1);

    std::multiset<std::string> actual;
    for (size_t i = 0; i < buffer.lookup_used(); ++i)
    {
        const auto& entry = buffer.lookup()[i];
        actual.emplace (entry.keyvalue(), entry.size());
    }
    EXPECT_EQ (expected, actual);
}
