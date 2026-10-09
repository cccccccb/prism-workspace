#include "prism/runtime/dsl_source.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <sys/stat.h>
#include <unistd.h>
using namespace prism::runtime;

namespace {
template <typename F> void Reject(F operation, SourceErrorCode code)
{
    try {
        operation();
    } catch (const SourceError &error) {
        assert(error.Code() == code);
        return;
    }
    assert(false);
}

struct TempRoot {
    std::filesystem::path path =
        std::filesystem::temp_directory_path() / ("prism-source-" + std::to_string(getpid()));

    TempRoot()
    {
        assert(std::filesystem::create_directory(path));
    }

    ~TempRoot()
    {
        std::filesystem::remove_all(path);
    }
};

void Write(const std::filesystem::path &path, const std::string &bytes)
{
    std::ofstream output(path, std::ios::binary);
    output << bytes;
    assert(output.good());
}

void CheckMemoryAndPaths()
{
    assert(DigestHex(DigestContent("")) ==
           "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    assert(DigestHex(DigestContent("abc")) ==
           "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    assert(ParseDigestHex(DigestHex(DigestContent("中文"))) == DigestContent("中文"));
    Reject([] { ParseDigestHex(std::string(64, 'A')); }, SourceErrorCode::InvalidEncoding);
    assert(NormalizeSourcePath("./a/./b.prism") == "a/b.prism");
    assert(NormalizeSourcePath(".", true).empty());
    for (const auto path : {"", "/absolute", "a/../b", "a//b", "a/", "a\\b", "a%2fb", "res://a",
                            "a#Main", "a?query"}) {
        Reject([path] { NormalizeSourcePath(path); }, SourceErrorCode::InvalidPath);
    }
    Reject([] { NormalizeSourcePath(std::string("a\0b", 3)); }, SourceErrorCode::InvalidPath);
    for (const std::string &bytes :
         {std::string("\xc0\x80"), std::string("\xed\xa0\x80"), std::string("\xf4\x90\x80\x80"),
          std::string("\xe4"), std::string("\0", 1)}) {
        assert(!ValidSourceUtf8(bytes));
    }
    assert(ValidSourceUtf8("ASCII 中文 😀"));
    auto files = std::map<std::string, std::string>{{"a.prism", "Text(\"中文\")"}};
    MemorySourceProvider provider({"memory-a"}, files);
    files["a.prism"] = "mutated";
    const auto lease = provider.Read("./a.prism");
    assert(lease->path == "a.prism" && lease->uri == "memory://source/a.prism");
    assert(lease->bytes == "Text(\"中文\")" && lease->digest == DigestContent(lease->bytes));
    Reject([&provider] { provider.Read("missing"); }, SourceErrorCode::Missing);
    std::stop_source cancelled;
    cancelled.request_stop();
    Reject([&] { provider.Read("a.prism", cancelled.get_token()); }, SourceErrorCode::Cancelled);
    Reject(
        [] {
            MemorySourceProvider p({"large"},
                                   {{"x", std::string(SourceProvider::max_bytes + 1, 'x')}});
            p.Read("x");
        },
        SourceErrorCode::Budget);
    Reject([] { MemorySourceProvider p({"dup"}, {{"./x", "a"}, {"x", "b"}}); },
           SourceErrorCode::InvalidPath);
    MemorySourceProvider bad({"bad"}, {{"x", "\xff"}});
    Reject([&] { bad.Read("x"); }, SourceErrorCode::InvalidEncoding);
}

void CheckDirectory()
{
    TempRoot root;
    std::filesystem::create_directory(root.path / "ui");
    Write(root.path / "ui/Main.prism", "Text(\"owned\")");
    DirectorySourceProvider provider({"directory-a"}, root.path.string());
    const auto old = provider.Read("./ui/Main.prism");
    Write(root.path / "ui/Main.prism", "Text(\"new\")");
    assert(old->bytes == "Text(\"owned\")");
    assert(provider.Read("ui/Main.prism")->digest != old->digest);
    std::filesystem::create_symlink("ui/Main.prism", root.path / "link");
    std::filesystem::create_directory_symlink("ui", root.path / "alias");
    Reject([&] { provider.Read("link"); }, SourceErrorCode::Io);
    Reject([&] { provider.Read("alias/Main.prism"); }, SourceErrorCode::Io);
    assert(mkfifo((root.path / "fifo").c_str(), 0600) == 0);
    Reject([&] { provider.Read("fifo"); }, SourceErrorCode::Io);
    Reject([&] { provider.Read("ui"); }, SourceErrorCode::Io);
    Write(root.path / "large", std::string(SourceProvider::max_bytes + 1, 'x'));
    Reject([&] { provider.Read("large"); }, SourceErrorCode::Budget);
    Write(root.path / "invalid", std::string("x\0x", 3));
    Reject([&] { provider.Read("invalid"); }, SourceErrorCode::InvalidEncoding);
    const auto renamed = root.path / "renamed-ui";
    std::filesystem::rename(root.path / "ui", renamed);
    // Removed file paths fail; a renamed root descriptor is also rejected.
    Reject([&] { provider.Read("ui/Main.prism"); }, SourceErrorCode::Missing);
    DirectorySourceProvider nested({"nested"}, renamed.string());
    std::filesystem::rename(renamed, root.path / "moved-ui");
    Reject([&] { nested.Read("Main.prism"); }, SourceErrorCode::Changed);
}
} // namespace

int main()
{
    CheckMemoryAndPaths();
    CheckDirectory();
}
