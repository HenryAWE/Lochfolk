#include <gtest/gtest.h>
#include <lochfolk/path.hpp>
#include <algorithm>
#include <sstream>

TEST(Path, Constructor)
{
    auto ss_helper = [](const lochfolk::path& p)
    {
        std::stringstream ss;
        ss << p;
        return std::move(ss).str();
    };

    {
        lochfolk::path p;
        EXPECT_TRUE(p.empty());
        EXPECT_EQ(ss_helper(p), "");
    }

    {
        lochfolk::path p = "/data/a.txt";
        EXPECT_EQ(p.string(), "/data/a.txt");
        EXPECT_EQ(ss_helper(p), "\"/data/a.txt\"");
    }

    {
        lochfolk::path p = "audio/a.wav";
        EXPECT_EQ(p.string(), "audio/a.wav");
        EXPECT_EQ(ss_helper(p), "\"audio/a.wav\"");
    }

    {
        lochfolk::path p = "data";
        EXPECT_EQ(p.string(), "data");
        EXPECT_EQ(ss_helper(p), "\"data\"");
    }
}

TEST(Path, IsAbsolute)
{
    // Absolute-ness is purely syntactic: it only depends on the leading
    // separator. "." and ".." components are ordinary components and are
    // resolved by lexically_normal(), not by this query (cf. std::filesystem).
    {
        lochfolk::path p;
        EXPECT_FALSE(p.is_absolute());
    }

    {
        lochfolk::path p = "/data/a.txt";
        EXPECT_TRUE(p.is_absolute());
    }

    {
        lochfolk::path p = "audio/a.wav";
        EXPECT_FALSE(p.is_absolute());
    }

    {
        lochfolk::path p = "data";
        EXPECT_FALSE(p.is_absolute());
    }

    {
        lochfolk::path p = "/data/.";
        EXPECT_TRUE(p.is_absolute());
    }

    {
        lochfolk::path p = "/data/.hidden";
        EXPECT_TRUE(p.is_absolute());
    }

    {
        lochfolk::path p = "/data/..";
        EXPECT_TRUE(p.is_absolute());
    }

    {
        lochfolk::path p = "/data/..a.txt";
        EXPECT_TRUE(p.is_absolute());
    }

    {
        lochfolk::path p = "/a/../a/b";
        EXPECT_TRUE(p.is_absolute());
    }

    {
        lochfolk::path p = "/..";
        EXPECT_TRUE(p.is_absolute());
    }

    {
        lochfolk::path p = "..";
        EXPECT_FALSE(p.is_absolute());
    }
}

TEST(Path, Append)
{
    using namespace lochfolk::vfs_literals;

    {
        lochfolk::path p = "/data";
        p.append("audio/a.wav"_pv);

        EXPECT_EQ(p.string(), "/data/audio/a.wav");
        EXPECT_TRUE(p.is_absolute());
    }

    {
        lochfolk::path p = "/data";
        p.append("audio/a.wav");

        EXPECT_EQ(p.string(), "/data/audio/a.wav");
        EXPECT_TRUE(p.is_absolute());
    }

    {
        lochfolk::path p = "/data";
        p /= "audio/a.wav"_pv;

        EXPECT_EQ(p.string(), "/data/audio/a.wav");
        EXPECT_TRUE(p.is_absolute());
    }

    {
        lochfolk::path p = "/data";
        p /= "audio/a.wav";

        EXPECT_EQ(p.string(), "/data/audio/a.wav");
        EXPECT_TRUE(p.is_absolute());
    }
}

TEST(Path, AppendSelfAlias)
{
    using namespace lochfolk::vfs_literals;

    // Longer than the SSO buffer, so each append has to reallocate. In every
    // case below the argument refers into the path being modified and must be
    // snapshotted before m_str is grown.
    const std::string name = "abcdefghijklmnopqrstuvwxyz0123456789";

    {
        lochfolk::path p = name;
        p /= p;
        EXPECT_EQ(p.string(), name + "/" + name);
    }

    {
        lochfolk::path p = name;
        p.append(p);
        EXPECT_EQ(p.string(), name + "/" + name);
    }

    {
        lochfolk::path p = name + "/";
        p /= p;
        EXPECT_EQ(p.string(), name + "/" + name + "/");
    }

    {
        lochfolk::path p = name + "/tail";
        p /= p.view().parent_path();
        EXPECT_EQ(p.string(), name + "/tail/" + name);
    }

    {
        lochfolk::path p = name;
        p.append(p.view().filename());
        EXPECT_EQ(p.string(), name + "/" + name);
    }

    // An absolute argument replaces the path, even when it aliases *this.
    {
        lochfolk::path p = "/" + name;
        p /= p;
        EXPECT_EQ(p.string(), "/" + name);
    }

    {
        lochfolk::path p;
        p /= p;
        EXPECT_TRUE(p.empty());
    }
}

TEST(Path, Concat)
{
    using namespace lochfolk::vfs_literals;

    {
        lochfolk::path p = "/a";
        EXPECT_EQ(&p.concat("b"), &p);
        EXPECT_EQ(p.string(), "/ab");

        p += "c";
        EXPECT_EQ(p.string(), "/abc");

        p.concat(lochfolk::path("/d"));
        EXPECT_EQ(p.string(), "/abc/d");

        p += lochfolk::path("/e");
        EXPECT_EQ(p.string(), "/abc/d/e");
    }

    // Raw concatenation never inserts a separator, unlike append().
    {
        lochfolk::path p = "dir";
        p += "file";
        EXPECT_EQ(p.string(), "dirfile");
    }

    {
        lochfolk::path p = "a";
        p += std::string("b");
        EXPECT_EQ(p.string(), "ab");
    }

    {
        lochfolk::path p = "a";
        std::string_view suffix = "bc";
        p += suffix;
        EXPECT_EQ(p.string(), "abc");
    }

    {
        lochfolk::path p;
        p += "abc";
        EXPECT_EQ(p.string(), "abc");
    }

    // Self-aliasing arguments must be snapshotted before m_str grows.
    const std::string name = "abcdefghijklmnopqrstuvwxyz0123456789";

    {
        lochfolk::path p = name;
        p.concat(p.string());
        EXPECT_EQ(p.string(), name + name);
    }

    {
        lochfolk::path p = name;
        p += p;
        EXPECT_EQ(p.string(), name + name);
    }

    {
        lochfolk::path p = name;
        p.concat(std::string_view(p).substr(0, 5));
        EXPECT_EQ(p.string(), name + name.substr(0, 5));
    }
}

TEST(Path, ParentPath)
{
    {
        lochfolk::path p = "/data/text/example.txt";
        p = p.parent_path();
        EXPECT_EQ(p.string(), "/data/text");
    }

    {
        lochfolk::path p = "/data/text/";
        p = p.parent_path();
        EXPECT_EQ(p.string(), "/data");
    }

    {
        lochfolk::path p = "/data";
        p = p.parent_path();
        EXPECT_EQ(p.string(), "/");
    }


    {
        lochfolk::path p = "/data/";
        p = p.parent_path();
        EXPECT_EQ(p.string(), "/");
    }


    {
        lochfolk::path p = "/";
        p = p.parent_path();
        EXPECT_EQ(p.string(), "/");
    }


    // If the path is relative and its parent cannot be determined, return itself.
    {
        lochfolk::path p = "data";
        EXPECT_FALSE(p.is_absolute());
        p = p.parent_path();
        EXPECT_EQ(p.string(), "data");
    }

    {
        lochfolk::path p = "data/example.txt";
        EXPECT_FALSE(p.is_absolute());
        p = p.parent_path();
        EXPECT_EQ(p.string(), "data");
    }

    // Trailing separators should not become part of the parent path.
    {
        lochfolk::path p = "data/";
        p = p.parent_path();
        EXPECT_EQ(p.string(), "data");
    }

    {
        lochfolk::path p = "data///";
        p = p.parent_path();
        EXPECT_EQ(p.string(), "data");
    }

    {
        lochfolk::path p = "/data///";
        p = p.parent_path();
        EXPECT_EQ(p.string(), "/");
    }
}

TEST(Path, Filename)
{
    using namespace lochfolk::vfs_literals;

    EXPECT_EQ("/foo/bar.txt"_pv.filename(), "bar.txt"_pv);
    EXPECT_EQ("/foo/.bar"_pv.filename(), ".bar"_pv);
    EXPECT_EQ("/foo/bar/"_pv.filename(), ""_pv);
    EXPECT_EQ("/"_pv.filename(), ""_pv);

    EXPECT_EQ(lochfolk::path("/foo/bar.txt").filename(), "bar.txt"_pv);
    EXPECT_EQ(lochfolk::path("/foo/.bar").filename(), ".bar"_pv);
    EXPECT_EQ(lochfolk::path("/foo/bar/").filename(), ""_pv);
    EXPECT_EQ(lochfolk::path("/").filename(), ""_pv);
}

TEST(Path, Extension)
{
    using namespace lochfolk::vfs_literals;

    EXPECT_EQ("/foo/bar.txt"_pv.extension(), ".txt"_pv);
    EXPECT_EQ("/foo/bar."_pv.extension(), "."_pv);
    EXPECT_EQ("/foo/bar"_pv.extension(), ""_pv);
    EXPECT_EQ("/foo/..bar"_pv.extension(), ".bar"_pv);
    EXPECT_EQ("/foo/.hidden"_pv.extension(), ""_pv);
}

TEST(Path, IteratorForward)
{
    using namespace lochfolk::vfs_literals;

    using traits = std::iterator_traits<lochfolk::path_view::const_iterator>;
    static_assert(std::is_convertible_v<traits::iterator_category, std::bidirectional_iterator_tag>);

    auto to_strs = [](const auto& p)
    {
        std::vector<std::string> result;
        for(auto&& i : p)
            result.push_back(i.string());
        return result;
    };

    {
        lochfolk::path_view p = ""_pv;

        EXPECT_TRUE(p.begin() == p.end());
        EXPECT_TRUE(to_strs(p).empty());
    }

    {
        lochfolk::path_view p;

        EXPECT_TRUE(p.begin() == p.end());
        EXPECT_TRUE(to_strs(p).empty());
    }

    {
        lochfolk::path_view p = "/data/text/example.txt"_pv;

        std::vector strs = to_strs(p);

        ASSERT_EQ(strs.size(), 4);
        EXPECT_EQ(strs[0], "/");
        EXPECT_EQ(strs[1], "data");
        EXPECT_EQ(strs[2], "text");
        EXPECT_EQ(strs[3], "example.txt");
    }

    {
        lochfolk::path_view p = "//data/text/example.txt"_pv;

        std::vector strs = to_strs(p);

        ASSERT_EQ(strs.size(), 4);
        EXPECT_EQ(strs[0], "/");
        EXPECT_EQ(strs[1], "data");
        EXPECT_EQ(strs[2], "text");
        EXPECT_EQ(strs[3], "example.txt");
    }

    {
        lochfolk::path_view p = "data/text/example.txt"_pv;

        std::vector strs = to_strs(p);

        ASSERT_EQ(strs.size(), 3);
        EXPECT_EQ(strs[0], "data");
        EXPECT_EQ(strs[1], "text");
        EXPECT_EQ(strs[2], "example.txt");
    }

    {
        lochfolk::path_view p = "data//text/example.txt"_pv;

        std::vector strs = to_strs(p);

        ASSERT_EQ(strs.size(), 3);
        EXPECT_EQ(strs[0], "data");
        EXPECT_EQ(strs[1], "text");
        EXPECT_EQ(strs[2], "example.txt");
    }

    {
        lochfolk::path_view p = "data//text/example.txt"_pv;

        std::vector<std::string> vec;
        std::transform(
            p.begin(),
            p.end(),
            std::back_inserter(vec),
            [](auto&& p)
            {
                return p.string();
            }
        );
        EXPECT_EQ(
            to_strs(p),
            vec
        );
    }
}

TEST(Path, IteratorDotComponents)
{
    using namespace lochfolk::vfs_literals;

    auto to_strs = [](const auto& p)
    {
        std::vector<std::string> result;
        for(auto&& i : p)
            result.push_back(i.string());
        return result;
    };

    // Absolute paths with "." / ".." components are still absolute and their
    // first component is the root directory, never an empty string. The
    // components themselves are preserved: folding is lexically_normal()'s
    // job, not the iterator's (matching std::filesystem::path).
    {
        lochfolk::path p = "/a/../a/b";

        EXPECT_TRUE(p.is_absolute());
        EXPECT_EQ(
            to_strs(p),
            (std::vector<std::string>{"/", "a", "..", "a", "b"})
        );
    }

    {
        lochfolk::path p = "/a/./b";

        EXPECT_TRUE(p.is_absolute());
        EXPECT_EQ(
            to_strs(p),
            (std::vector<std::string>{"/", "a", ".", "b"})
        );
    }

    {
        lochfolk::path p = "/..";

        EXPECT_TRUE(p.is_absolute());
        EXPECT_EQ(to_strs(p), (std::vector<std::string>{"/", ".."}));
    }

    {
        lochfolk::path p = "/a/..";

        EXPECT_TRUE(p.is_absolute());
        EXPECT_EQ(to_strs(p), (std::vector<std::string>{"/", "a", ".."}));
    }

    {
        lochfolk::path_view p = "/a/../b"_pv;

        EXPECT_TRUE(p.is_absolute());
        EXPECT_EQ(to_strs(p), (std::vector<std::string>{"/", "a", "..", "b"}));
    }
}

TEST(Path, IteratorBackward)
{
    using namespace lochfolk::vfs_literals;

    auto to_strs = [](const auto& p)
    {
        std::vector<std::string> result;
        auto it = p.end();
        while(it != p.begin())
        {
            --it;
            result.push_back((*it).string());
        }
        return result;
    };

    {
        lochfolk::path_view p = "/data/text/example.txt"_pv;

        std::vector strs = to_strs(p);

        ASSERT_EQ(strs.size(), 4);
        EXPECT_EQ(strs[0], "example.txt");
        EXPECT_EQ(strs[1], "text");
        EXPECT_EQ(strs[2], "data");
        EXPECT_EQ(strs[3], "/");
    }

    {
        lochfolk::path_view p = "//data/text/example.txt"_pv;

        std::vector strs = to_strs(p);

        ASSERT_EQ(strs.size(), 4);
        EXPECT_EQ(strs[0], "example.txt");
        EXPECT_EQ(strs[1], "text");
        EXPECT_EQ(strs[2], "data");
        EXPECT_EQ(strs[3], "/");
    }

    {
        lochfolk::path p = "//data/text/example.txt";

        std::vector strs = to_strs(p);

        ASSERT_EQ(strs.size(), 4);
        EXPECT_EQ(strs[0], "example.txt");
        EXPECT_EQ(strs[1], "text");
        EXPECT_EQ(strs[2], "data");
        EXPECT_EQ(strs[3], "/");
    }

    {
        lochfolk::path_view p = "data/text/example.txt"_pv;

        std::vector strs = to_strs(p);

        ASSERT_EQ(strs.size(), 3);
        EXPECT_EQ(strs[0], "example.txt");
        EXPECT_EQ(strs[1], "text");
        EXPECT_EQ(strs[2], "data");
    }

    {
        lochfolk::path_view p = "data/text//example.txt"_pv;

        std::vector strs = to_strs(p);

        ASSERT_EQ(strs.size(), 3);
        EXPECT_EQ(strs[0], "example.txt");
        EXPECT_EQ(strs[1], "text");
        EXPECT_EQ(strs[2], "data");
    }

    {
        lochfolk::path p = "data/text//example.txt";

        std::vector strs = to_strs(p);

        ASSERT_EQ(strs.size(), 3);
        EXPECT_EQ(strs[0], "example.txt");
        EXPECT_EQ(strs[1], "text");
        EXPECT_EQ(strs[2], "data");
    }

    {
        lochfolk::path_view p = "data//text/example.txt"_pv;

        std::vector<std::string> vec;
        std::transform(
            p.rbegin(),
            p.rend(),
            std::back_inserter(vec),
            [](auto&& p)
            {
                return p.string();
            }
        );
        EXPECT_EQ(
            to_strs(p),
            vec
        );
    }
}

TEST(Path, LexicallyNormal)
{
    using namespace lochfolk::vfs_literals;

    auto check_lex_normal = [](const lochfolk::path& p, lochfolk::path_view expected)
    {
        EXPECT_EQ(
            p.lexically_normal(),
            expected
        ) << "p = "
          << std::string_view(p);
    };

    check_lex_normal("", ""_pv);
    check_lex_normal(".hidden", ".hidden"_pv);
    check_lex_normal(".hidden/a", ".hidden/a"_pv);

    check_lex_normal("./a", "a"_pv);
    check_lex_normal("a/./b/..", "a/"_pv);
    check_lex_normal("a/./b/../", "a/"_pv);
    check_lex_normal("/usr//////lib", "/usr/lib"_pv);

    check_lex_normal("a/..", "."_pv);
    check_lex_normal("/a/../b/", "/b/"_pv);
    check_lex_normal("../a", "../a"_pv);
    check_lex_normal("../a/", "../a/"_pv);
    check_lex_normal("../a////", "../a/"_pv);

    check_lex_normal("../.a", "../.a"_pv);
    check_lex_normal("../..a", "../..a"_pv);
    check_lex_normal("../...a", "../...a"_pv);
    check_lex_normal("../..a/", "../..a/"_pv);
    check_lex_normal("../...a/", "../...a/"_pv);
    check_lex_normal("../..a////", "../..a/"_pv);

    // Unresolved ".." components must be preserved instead of swallowed.
    check_lex_normal("../..", "../.."_pv);
    check_lex_normal("../..//", "../.."_pv);
    check_lex_normal("../../", "../.."_pv);
    check_lex_normal("../", ".."_pv);
    check_lex_normal("a/../../../b", "../../b"_pv);
    check_lex_normal("../a/../..", "../.."_pv);
    check_lex_normal("../a/b/../../..", "../.."_pv);

    // Cancelling a component must not introduce a stray separator or turn a
    // relative path into an absolute one.
    check_lex_normal("a/..//b", "b"_pv);
    check_lex_normal("a/..//", "."_pv);
    check_lex_normal("/../a", "/a"_pv);
    check_lex_normal("/../", "/"_pv);
    check_lex_normal("/a/..//b", "/b"_pv);
    check_lex_normal("/a/../../b", "/b"_pv);
}

int main(int argc, char* argv[])
{
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
