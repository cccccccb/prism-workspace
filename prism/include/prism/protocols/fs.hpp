#pragma once

#include "prism/protocols/common.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace prism::proto::fs {

inline constexpr std::string_view kServiceName = "prism.fs";
inline constexpr svc::ServiceId kServiceId = svc::ServiceIdFromName(kServiceName);

enum class Method : std::uint32_t {
    ReadText = 1,
    WriteAtomic = 2,
    Stat = 3,
    ListDir = 4,
    OpenFd = 5,
    GrantSessionPath = 6,
    ReadGrantedText = 7,
    WriteGrantedAtomic = 8,
    OpenGrantedFd = 9,
    ListGrantedDir = 10,
};

struct ReadTextReply {
    std::string content;
    std::uint64_t size_bytes{0};
    std::uint64_t mtime_ms{0};
};

struct ReadText {
    static constexpr std::string_view kServiceName = fs::kServiceName;
    static constexpr svc::ServiceId kServiceId = fs::kServiceId;
    static constexpr std::string_view kMethodName = "fs.read_text";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::ReadText);
    using Reply = ReadTextReply;

    std::string path;
    bool writable{false};
};

struct WriteAtomicReply {
    std::uint64_t bytes_written{0};
    std::uint64_t mtime_ms{0};
};

struct WriteAtomic {
    static constexpr std::string_view kServiceName = fs::kServiceName;
    static constexpr svc::ServiceId kServiceId = fs::kServiceId;
    static constexpr std::string_view kMethodName = "fs.write_atomic";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::WriteAtomic);
    using Reply = WriteAtomicReply;

    std::string path;
    std::string content;
    bool create_parents{true};
};

struct StatReply {
    bool exists{false};
    bool is_directory{false};
    bool is_regular_file{false};
    std::uint64_t size_bytes{0};
    std::uint64_t mtime_ms{0};
};

struct Stat {
    static constexpr std::string_view kServiceName = fs::kServiceName;
    static constexpr svc::ServiceId kServiceId = fs::kServiceId;
    static constexpr std::string_view kMethodName = "fs.stat";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::Stat);
    using Reply = StatReply;

    std::string path;
    bool writable{false};
};

struct DirEntry {
    std::string name;
    bool is_directory{false};
    std::uint64_t size_bytes{0};
};

struct ListDirReply {
    std::vector<DirEntry> entries;
};

struct ListDir {
    static constexpr std::string_view kServiceName = fs::kServiceName;
    static constexpr svc::ServiceId kServiceId = fs::kServiceId;
    static constexpr std::string_view kMethodName = "fs.list_dir";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::ListDir);
    using Reply = ListDirReply;

    std::string path;
    bool writable{false};
};

struct OpenFdReply {
    std::uint64_t size_bytes{0};
    bool writable{false};
};

struct OpenFd {
    static constexpr std::string_view kServiceName = fs::kServiceName;
    static constexpr svc::ServiceId kServiceId = fs::kServiceId;
    static constexpr std::string_view kMethodName = "fs.open_fd";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::OpenFd);
    using Reply = OpenFdReply;

    std::string path;
    bool writable{false};
};

struct GrantSessionPathReply {
    bool granted{false};
};

struct GrantSessionPath {
    static constexpr std::string_view kServiceName = fs::kServiceName;
    static constexpr svc::ServiceId kServiceId = fs::kServiceId;
    static constexpr std::string_view kMethodName = "fs.grant_session_path";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::GrantSessionPath);
    using Reply = GrantSessionPathReply;

    std::string app_id;
    std::string absolute_path;
    bool allow_write{false};
};

struct ReadGrantedText {
    static constexpr std::string_view kServiceName = fs::kServiceName;
    static constexpr svc::ServiceId kServiceId = fs::kServiceId;
    static constexpr std::string_view kMethodName = "fs.read_granted_text";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::ReadGrantedText);
    using Reply = ReadTextReply;

    std::string grant_id{};
    std::string sub_path{};
    bool writable{false};
};

struct WriteGrantedAtomic {
    static constexpr std::string_view kServiceName = fs::kServiceName;
    static constexpr svc::ServiceId kServiceId = fs::kServiceId;
    static constexpr std::string_view kMethodName = "fs.write_granted_atomic";
    static constexpr std::uint32_t kMethodId =
        static_cast<std::uint32_t>(Method::WriteGrantedAtomic);
    using Reply = WriteAtomicReply;

    std::string grant_id{};
    std::string sub_path{};
    std::string content{};
    bool create_parents{false};
};

struct OpenGrantedFd {
    static constexpr std::string_view kServiceName = fs::kServiceName;
    static constexpr svc::ServiceId kServiceId = fs::kServiceId;
    static constexpr std::string_view kMethodName = "fs.open_granted_fd";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::OpenGrantedFd);
    using Reply = OpenFdReply;

    std::string grant_id{};
    std::string sub_path{};
    bool writable{false};
};

struct ListGrantedDir {
    static constexpr std::string_view kServiceName = fs::kServiceName;
    static constexpr svc::ServiceId kServiceId = fs::kServiceId;
    static constexpr std::string_view kMethodName = "fs.list_granted_dir";
    static constexpr std::uint32_t kMethodId = static_cast<std::uint32_t>(Method::ListGrantedDir);
    using Reply = ListDirReply;

    std::string grant_id{};
    std::string sub_path{};
    bool writable{false};
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ReadTextReply, content, size_bytes, mtime_ms)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ReadText, path, writable)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WriteAtomicReply, bytes_written, mtime_ms)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WriteAtomic, path, content, create_parents)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(StatReply, exists, is_directory, is_regular_file,
                                                size_bytes, mtime_ms)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Stat, path, writable)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(DirEntry, name, is_directory, size_bytes)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ListDirReply, entries)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ListDir, path, writable)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(OpenFdReply, size_bytes, writable)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(OpenFd, path, writable)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(GrantSessionPathReply, granted)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(GrantSessionPath, app_id, absolute_path,
                                                allow_write)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ReadGrantedText, grant_id, sub_path, writable)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WriteGrantedAtomic, grant_id, sub_path, content,
                                                create_parents)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(OpenGrantedFd, grant_id, sub_path, writable)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ListGrantedDir, grant_id, sub_path, writable)

} // namespace prism::proto::fs
