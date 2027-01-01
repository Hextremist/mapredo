#include <algorithm>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "lookup.h"
#include "sorter.h"
#include "tmpfile_reader.h"
#include "valuelist.h"

TEST(lookup, compares_unsigned_keys_only)
{
    lookup prefix, same, longer, high;
    prefix.set_ptr ("a\tz\n", 1, 4);
    same.set_ptr ("a\tx\n", 1, 4);
    longer.set_ptr ("aa\tx\n", 2, 5);
    high.set_ptr ("\x80\tx\n", 1, 4);

    EXPECT_FALSE (prefix < same);
    EXPECT_FALSE (same < prefix);
    EXPECT_TRUE (prefix < longer);
    EXPECT_FALSE (longer < prefix);
    EXPECT_TRUE (longer < high);
    EXPECT_FALSE (high < longer);
}

TEST(sorter, reverse_numeric_order)
{
    sorter s (".", 0, 0, 4096, mapredo::base::INT64, true);
    s.add ("2\ttwo", 1, 5);
    s.add ("10\tten", 2, 6);
    s.flush();
    s.flush(); // an empty buffer must not produce another run
    auto files = s.grab_tmpfiles();
    ASSERT_EQ (1u, files.size());

    tmpfile_reader<int64_t> reader (files.front(), 0x20000, true);
    ASSERT_NE (nullptr, reader.next_key());
    EXPECT_EQ (10, *reader.next_key());
    EXPECT_STREQ ("ten", reader.get_next_value());
    ASSERT_NE (nullptr, reader.next_key());
    EXPECT_EQ (2, *reader.next_key());
    EXPECT_STREQ ("two", reader.get_next_value());
    EXPECT_EQ (nullptr, reader.next_key());
}

TEST(tmpfile_reader, reads_across_buffer_boundary)
{
    sorter s (".", 0, 0, 4096, mapredo::base::STRING, false);
    s.add ("b\ttwo", 1, 5);
    s.add ("a\tone", 1, 5);
    s.flush();
    auto files = s.grab_tmpfiles();
    ASSERT_EQ (1u, files.size());

    // Each line fits in the buffer, but the two lines together do not.
    tmpfile_reader<char*> reader (files.front(), 10, true);
    ASSERT_NE (nullptr, reader.next_key());
    EXPECT_STREQ ("a", *reader.next_key());
    EXPECT_STREQ ("one", reader.get_next_value());
    ASSERT_NE (nullptr, reader.next_key());
    EXPECT_STREQ ("b", *reader.next_key());
    EXPECT_STREQ ("two", reader.get_next_value());
    EXPECT_EQ (nullptr, reader.next_key());
}

TEST(valuelist, combines_equal_keys_across_runs)
{
    sorter s (".", 0, 0, 4096, mapredo::base::INT64, false);
    s.add ("7\ta", 1, 3);
    s.add ("7\tb", 1, 3);
    s.flush();
    s.add ("7\tc", 1, 3);
    s.flush();
    auto files = s.grab_tmpfiles();
    ASSERT_EQ (2u, files.size());

    data_reader_queue<int64_t> queue;
    // The valuelist iterator deletes readers as it exhausts them.
    for (const auto& name : files)
        queue.push (new tmpfile_reader<int64_t> (name, 0x20000, true));

    mapredo::valuelist<int64_t> values (queue);
    EXPECT_EQ (7, values.get_key());
    std::vector<std::string> group;
    for (const auto* value : values)
        group.emplace_back (value);
    std::sort (group.begin(), group.end());
    EXPECT_EQ ((std::vector<std::string>{"a", "b", "c"}), group);
    EXPECT_TRUE (queue.empty());
}
