#include "prism/runtime/resource_pack.hpp"
#include <cerrno>
#include <fcntl.h>
#include <filesystem>
#include <iostream>
#include <nlohmann/json.hpp>
#include <unistd.h>

namespace {
using namespace prism::runtime;

struct Report {
    std::size_t entries{}, directories{}, bytes{};
    std::string index_sha256;
};

void to_json(nlohmann::json &json, const Report &report)
{
    json = nlohmann::json{{"entries", report.entries},
                          {"directories", report.directories},
                          {"bytes", report.bytes},
                          {"index_sha256", report.index_sha256}};
}

class NewOutput {
public:
    explicit NewOutput(std::filesystem::path target)
        : target_(std::move(target)),
          temporary_(target_.string() + ".tmp-" + std::to_string(getpid()))
    {
        fd_ = open(temporary_.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd_ < 0) {
            throw std::runtime_error("Cannot create resource pack temporary output");
        }
    }

    ~NewOutput()
    {
        if (fd_ >= 0) {
            close(fd_);
        }
        if (!temporary_.empty()) {
            unlink(temporary_.c_str());
        }
    }

    NewOutput(const NewOutput &) = delete;
    NewOutput &operator=(const NewOutput &) = delete;

    void Commit(std::string_view bytes)
    {
        std::size_t done{};
        while (done < bytes.size()) {
            const auto count = write(fd_, bytes.data() + done, bytes.size() - done);
            if (count < 0 && errno == EINTR) {
                continue;
            }
            if (count <= 0) {
                throw std::runtime_error("Resource pack output write failed");
            }
            done += static_cast<std::size_t>(count);
        }
        if (fsync(fd_) || link(temporary_.c_str(), target_.c_str())) {
            throw std::runtime_error("Cannot publish resource pack; output must not already exist");
        }
        if (unlink(temporary_.c_str())) {
            throw std::runtime_error("Cannot remove resource pack temporary name");
        }
        temporary_.clear();
    }

private:
    std::filesystem::path target_;
    std::string temporary_;
    int fd_{-1};
};

std::filesystem::path Absolute(const char *value)
{
    return std::filesystem::absolute(value).lexically_normal();
}

void Print(const ResourcePackProvider &pack)
{
    std::cout << nlohmann::json(Report{pack.Index().entries.size(), pack.Index().directories.size(),
                                       pack.Size(), DigestHex(pack.ContainerDigest())})
                     .dump()
              << '\n';
}
} // namespace

int main(int argc, char **argv)
{
    try {
        if (argc == 5 && std::string_view(argv[1]) == "build") {
            const auto spec_path = Absolute(argv[3]);
            DirectorySourceProvider input({"pack-spec"}, spec_path.parent_path().string());
            const auto spec =
                DecodeResourcePackSpec(input.Read(spec_path.filename().string())->bytes);
            const auto bytes = BuildResourcePackFromDirectory(Absolute(argv[2]).string(), spec);
            const auto pack = ResourcePackProvider::Embed({"pack-output-check"}, bytes);
            pack->VerifyAll();
            NewOutput output(Absolute(argv[4]));
            output.Commit(bytes);
            Print(*pack);
            return 0;
        }
        if (argc == 3 && std::string_view(argv[1]) == "verify") {
            const auto pack =
                ResourcePackProvider::OpenFile({"pack-verify"}, Absolute(argv[2]).string());
            pack->VerifyAll();
            Print(*pack);
            return 0;
        }
        std::cerr << "Usage: prism-resource-pack build ROOT SPEC OUTPUT\n"
                     "       prism-resource-pack verify PACK\n";
        return 2;
    } catch (const std::exception &error) {
        std::cerr << "prism-resource-pack: " << error.what() << '\n';
        return 1;
    }
}
