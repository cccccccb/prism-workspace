#include "prism/protocols/fs.hpp"
#include "prism/svc/service_module.hpp"
#include "session_grants.hpp"

#include <array>
#include <chrono>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_map>
#include <utility>
#include <vector>

namespace prism::svc {

namespace {

static bool PathWithinRoot(const std::filesystem::path &candidate,
                           const std::filesystem::path &root)
{
    std::error_code ec;
    const auto canon_root = std::filesystem::weakly_canonical(root, ec);
    if (ec) {
        return false;
    }

    const auto canon_target = std::filesystem::weakly_canonical(candidate, ec);
    if (ec) {
        return false;
    }

    auto r_it = canon_root.begin();
    auto t_it = canon_target.begin();
    for (; r_it != canon_root.end(); ++r_it, ++t_it) {
        if (t_it == canon_target.end() || *r_it != *t_it) {
            return false;
        }
    }

    return true;
}

class SandboxPathGuard {
public:
    explicit SandboxPathGuard(std::filesystem::path root) : root_(std::move(root))
    {
    }

    void GrantPath(const std::string &app_id, const std::filesystem::path &abs_path,
                   bool allow_write)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        std::error_code ec;
        const auto canon = std::filesystem::weakly_canonical(abs_path, ec);
        if (ec || !canon.is_absolute()) {
            return;
        }

        auto &entries = grants_[app_id];
        for (auto &grant : entries) {
            if (grant.path == canon) {
                grant.allow_write = grant.allow_write || allow_write;
                return;
            }
        }
        entries.push_back({canon, allow_write});
    }

    bool Resolve(const PeerIdentity &peer, std::string_view raw_path, bool require_write,
                 std::filesystem::path &out) const
    {
        if (raw_path.empty() || raw_path.size() > 4096) {
            return false;
        }

        const std::filesystem::path requested(raw_path);
        if (peer.privileged && requested.is_absolute()) {
            out = requested;
            return true;
        }

        if (!requested.is_absolute()) {
            if (peer.app_id.empty()) {
                return false;
            }
            const std::filesystem::path app_root = root_ / peer.app_id;
            const std::filesystem::path candidate = app_root / requested;
            if (!PathWithinRoot(candidate, app_root)) {
                return false;
            }
            out = candidate;
            return true;
        }

        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = grants_.find(peer.app_id);
        if (it == grants_.end()) {
            return false;
        }

        for (const auto &grant : it->second) {
            if (require_write && !grant.allow_write) {
                continue;
            }

            if (PathWithinRoot(requested, grant.path)) {
                out = requested;
                return true;
            }
        }

        return false;
    }

private:
    struct PathGrant {
        std::filesystem::path path;
        bool allow_write{false};
    };

    std::filesystem::path root_;
    mutable std::mutex mutex_;
    std::unordered_map<std::string, std::vector<PathGrant>> grants_;
};

struct FsReadState {
    ServiceResponder *responder{nullptr};
    ClientId client_id{0};
    std::uint64_t req_id{0};
    std::uint32_t method_id{static_cast<std::uint32_t>(proto::fs::Method::ReadText)};
    std::filesystem::path path;
    bool no_follow{false};
    proto::fs::ReadTextReply reply;
    Status status{Status::Ok};
};

struct FsReadRunner {
    std::shared_ptr<FsReadState> state;

    void operator()() const
    {
        if (state->no_follow) {
            std::string data;
            std::uint64_t mtime_ms = 0;
            if (!ReadFileNoFollowBounded(state->path, PRISM_SVC_MAX_PAYLOAD_BYTES - 4096U, data,
                                         mtime_ms, state->status)) {
                return;
            }
            state->reply.size_bytes = data.size();
            state->reply.mtime_ms = mtime_ms;
            state->reply.content = std::move(data);
            return;
        }

        std::ifstream in(state->path, std::ios::binary);
        if (!in.is_open()) {
            state->status = Status::NotFound;
            return;
        }

        std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (data.size() > PRISM_SVC_MAX_PAYLOAD_BYTES - 4096) {
            state->status = Status::InvalidArgument;
            return;
        }

        state->reply.size_bytes = data.size();
        state->reply.mtime_ms = QueryFileMtimeMs(state->path);
        state->reply.content = std::move(data);
    }
};

struct FsReadCompletion {
    std::shared_ptr<FsReadState> state;

    void operator()() const
    {
        if (state->status != Status::Ok) {
            const proto::ErrorDetail err{"Failed to read file"};
            state->responder->Reply(state->client_id, state->req_id, proto::fs::kServiceId,
                                    state->method_id, state->status, proto::EncodeDto(err));
            return;
        }

        state->responder->Reply(state->client_id, state->req_id, proto::fs::kServiceId,
                                state->method_id, Status::Ok, proto::EncodeDto(state->reply));
    }
};

struct FsWriteState {
    ServiceResponder *responder{nullptr};
    ClientId client_id{0};
    std::uint64_t req_id{0};
    std::uint32_t method_id{static_cast<std::uint32_t>(proto::fs::Method::WriteAtomic)};
    std::filesystem::path path;
    std::string content;
    bool create_parents{true};
    bool reject_symlink_target{false};
    proto::fs::WriteAtomicReply reply;
    bool ok{false};
};

struct FsWriteRunner {
    std::shared_ptr<FsWriteState> state;

    void operator()() const
    {
        if (!WriteFileAtomicallySafe(state->path, state->content, state->create_parents,
                                     state->reject_symlink_target)) {
            return;
        }

        state->reply.bytes_written = state->content.size();
        state->reply.mtime_ms = QueryFileMtimeMs(state->path);
        state->ok = true;
    }
};

struct FsWriteCompletion {
    std::shared_ptr<FsWriteState> state;

    void operator()() const
    {
        if (!state->ok) {
            const proto::ErrorDetail err{"Atomic file write failed"};
            state->responder->Reply(state->client_id, state->req_id, proto::fs::kServiceId,
                                    state->method_id, Status::InternalError, proto::EncodeDto(err));
            return;
        }

        state->responder->Reply(state->client_id, state->req_id, proto::fs::kServiceId,
                                state->method_id, Status::Ok, proto::EncodeDto(state->reply));
    }
};

struct FsStatState {
    ServiceResponder *responder{nullptr};
    ClientId client_id{0};
    std::uint64_t req_id{0};
    std::filesystem::path path;
    proto::fs::StatReply reply;
};

struct FsStatRunner {
    std::shared_ptr<FsStatState> state;

    void operator()() const
    {
        std::error_code ec;
        const auto st = std::filesystem::status(state->path, ec);
        if (ec || !std::filesystem::exists(st)) {
            return;
        }

        state->reply.exists = true;
        state->reply.is_directory = std::filesystem::is_directory(st);
        state->reply.is_regular_file = std::filesystem::is_regular_file(st);
        if (state->reply.is_regular_file) {
            state->reply.size_bytes = std::filesystem::file_size(state->path, ec);
        }
        state->reply.mtime_ms = QueryFileMtimeMs(state->path);
    }
};

struct FsStatCompletion {
    std::shared_ptr<FsStatState> state;

    void operator()() const
    {
        state->responder->Reply(state->client_id, state->req_id, proto::fs::kServiceId,
                                static_cast<std::uint32_t>(proto::fs::Method::Stat), Status::Ok,
                                proto::EncodeDto(state->reply));
    }
};

struct FsListDirState {
    ServiceResponder *responder{nullptr};
    ClientId client_id{0};
    std::uint64_t req_id{0};
    std::uint32_t method_id{static_cast<std::uint32_t>(proto::fs::Method::ListDir)};
    std::filesystem::path path;
    proto::fs::ListDirReply reply;
    Status status{Status::Ok};
};

struct FsListDirRunner {
    std::shared_ptr<FsListDirState> state;

    void operator()() const
    {
        std::error_code ec;
        if (!std::filesystem::is_directory(state->path, ec)) {
            state->status = Status::NotFound;
            return;
        }

        for (const auto &entry : std::filesystem::directory_iterator(state->path, ec)) {
            proto::fs::DirEntry dto;
            dto.name = entry.path().filename().string();
            dto.is_directory = entry.is_directory(ec);
            if (!dto.is_directory) {
                dto.size_bytes = entry.file_size(ec);
            }
            state->reply.entries.push_back(std::move(dto));
        }
    }
};

struct FsListDirCompletion {
    std::shared_ptr<FsListDirState> state;

    void operator()() const
    {
        if (state->status != Status::Ok) {
            const proto::ErrorDetail err{"Directory not found"};
            state->responder->Reply(state->client_id, state->req_id, proto::fs::kServiceId,
                                    state->method_id, state->status, proto::EncodeDto(err));
            return;
        }

        state->responder->Reply(state->client_id, state->req_id, proto::fs::kServiceId,
                                state->method_id, Status::Ok, proto::EncodeDto(state->reply));
    }
};

bool PeerHasFsWrite(const PeerIdentity &peer) noexcept
{
    if (peer.privileged) {
        return true;
    }
    for (const auto &cap : peer.capabilities) {
        if (cap == PRISM_SVC_CAP_FS_WRITE) {
            return true;
        }
    }
    return false;
}

constexpr std::array<MethodDescriptor, 10> kFsMethods = {{
    {static_cast<std::uint32_t>(proto::fs::Method::ReadText), "fs.read_text", PRISM_SVC_CAP_FS_READ,
     RiskLevel::Low, CallMode::Unary, "{\"path\":\"string\"}",
     "{\"content\":\"string\",\"size_bytes\":\"uint64\"}",
     "Asynchronously read UTF-8 text from sandboxed app directory or granted path"},
    {static_cast<std::uint32_t>(proto::fs::Method::WriteAtomic), "fs.write_atomic",
     PRISM_SVC_CAP_FS_WRITE, RiskLevel::Medium, CallMode::Unary,
     "{\"path\":\"string\",\"content\":\"string\"}", "{\"bytes_written\":\"uint64\"}",
     "Atomically write UTF-8 text using temp file + fsync + rename"},
    {static_cast<std::uint32_t>(proto::fs::Method::Stat), "fs.stat", PRISM_SVC_CAP_FS_READ,
     RiskLevel::Low, CallMode::Unary, "{\"path\":\"string\"}",
     "{\"exists\":\"bool\",\"size_bytes\":\"uint64\"}", "Query metadata of a sandboxed path"},
    {static_cast<std::uint32_t>(proto::fs::Method::ListDir), "fs.list_dir", PRISM_SVC_CAP_FS_READ,
     RiskLevel::Low, CallMode::Unary, "{\"path\":\"string\"}", "{\"entries\":[]}",
     "List directory entries within app sandbox or granted directory"},
    {static_cast<std::uint32_t>(proto::fs::Method::OpenFd), "fs.open_fd", PRISM_SVC_CAP_FS_READ,
     RiskLevel::Medium, CallMode::Unary, "{\"path\":\"string\",\"writable\":\"bool\"}",
     "{\"size_bytes\":\"uint64\",\"writable\":\"bool\"}",
     "Open sandboxed file and deliver controlled file descriptor via SCM_RIGHTS"},
    {static_cast<std::uint32_t>(proto::fs::Method::GrantSessionPath), "fs.grant_session_path", "",
     RiskLevel::High, CallMode::Unary,
     "{\"app_id\":\"string\",\"absolute_path\":\"string\",\"allow_write\":\"bool\"}",
     "{\"granted\":\"bool\"}", "Privileged Host grant for a user-selected external path"},
    {static_cast<std::uint32_t>(proto::fs::Method::ReadGrantedText), "fs.read_granted_text",
     PRISM_SVC_CAP_FS_READ, RiskLevel::Low, CallMode::Unary,
     "{\"grant_id\":\"string\",\"sub_path\":\"string\"}",
     "{\"content\":\"string\",\"size_bytes\":\"uint64\"}",
     "Read UTF-8 text from a file_chooser session grant without exposing host paths"},
    {static_cast<std::uint32_t>(proto::fs::Method::WriteGrantedAtomic), "fs.write_granted_atomic",
     PRISM_SVC_CAP_FS_WRITE, RiskLevel::Medium, CallMode::Unary,
     "{\"grant_id\":\"string\",\"sub_path\":\"string\",\"content\":\"string\"}",
     "{\"bytes_written\":\"uint64\"}",
     "Atomically write UTF-8 text to a writable file_chooser session grant"},
    {static_cast<std::uint32_t>(proto::fs::Method::OpenGrantedFd), "fs.open_granted_fd",
     PRISM_SVC_CAP_FS_READ, RiskLevel::Medium, CallMode::Unary,
     "{\"grant_id\":\"string\",\"sub_path\":\"string\",\"writable\":\"bool\"}",
     "{\"size_bytes\":\"uint64\",\"writable\":\"bool\"}",
     "Open a granted file with O_NOFOLLOW and deliver FD via SCM_RIGHTS"},
    {static_cast<std::uint32_t>(proto::fs::Method::ListGrantedDir), "fs.list_granted_dir",
     PRISM_SVC_CAP_FS_READ, RiskLevel::Low, CallMode::Unary,
     "{\"grant_id\":\"string\",\"sub_path\":\"string\"}", "{\"entries\":[]}",
     "List entries inside a SelectFolder directory session grant"},
}};

class FsService final : public IServiceModule {
public:
    FsService(const std::filesystem::path &sandbox_root, std::shared_ptr<SessionGrantStore> grants)
        : guard_(sandbox_root),
          grants_(grants ? std::move(grants) : std::make_shared<SessionGrantStore>())
    {
    }

    ServiceDescriptor Descriptor() const noexcept override
    {
        return {proto::fs::kServiceId, proto::fs::kServiceName,
                "Sandboxed async file IO, atomic save, and SCM_RIGHTS fd broker", true, kFsMethods};
    }

    void HandleCall(const ServiceCallContext &ctx) override
    {
        using Method = proto::fs::Method;
        static constexpr std::array<std::pair<Method, MethodHandler>, 10> kHandlers = {{
            {Method::ReadText, &FsService::HandleReadText},
            {Method::WriteAtomic, &FsService::HandleWriteAtomic},
            {Method::Stat, &FsService::HandleStat},
            {Method::ListDir, &FsService::HandleListDir},
            {Method::OpenFd, &FsService::HandleOpenFd},
            {Method::GrantSessionPath, &FsService::HandleGrantPath},
            {Method::ReadGrantedText, &FsService::HandleReadGrantedText},
            {Method::WriteGrantedAtomic, &FsService::HandleWriteGrantedAtomic},
            {Method::OpenGrantedFd, &FsService::HandleOpenGrantedFd},
            {Method::ListGrantedDir, &FsService::HandleListGrantedDir},
        }};

        const auto method = static_cast<Method>(ctx.method_id);
        for (const auto &[key, handler] : kHandlers) {
            if (key == method) {
                (this->*handler)(ctx);
                return;
            }
        }

        ctx.ReplyError(Status::NotFound, "Unknown fs method");
    }

    void OnClientDisconnected(ClientId client_id) override
    {
        grants_->RevokeClient(client_id);
    }

private:
    using MethodHandler = void (FsService::*)(const ServiceCallContext &);

    void HandleReadText(const ServiceCallContext &ctx)
    {
        proto::fs::ReadText req;
        if (!proto::DecodeDto(ctx.payload, req)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid read_text request");
            return;
        }

        std::filesystem::path resolved;
        if (!guard_.Resolve(*ctx.peer, req.path, false, resolved)) {
            ctx.ReplyError(Status::PermissionDenied, "Path outside application sandbox");
            return;
        }

        auto state = std::make_shared<FsReadState>();
        state->responder = ctx.responder;
        state->client_id = ctx.client_id;
        state->req_id = ctx.req_id;
        state->path = std::move(resolved);

        if (!ctx.responder->Workers().Submit(FsReadRunner{state}, FsReadCompletion{state})) {
            ctx.ReplyError(Status::Busy, "Worker queue full");
        }
    }

    void HandleWriteAtomic(const ServiceCallContext &ctx)
    {
        proto::fs::WriteAtomic req;
        if (!proto::DecodeDto(ctx.payload, req)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid write_atomic request");
            return;
        }

        std::filesystem::path resolved;
        if (!guard_.Resolve(*ctx.peer, req.path, true, resolved)) {
            ctx.ReplyError(Status::PermissionDenied, "Write path outside application sandbox");
            return;
        }

        auto state = std::make_shared<FsWriteState>();
        state->responder = ctx.responder;
        state->client_id = ctx.client_id;
        state->req_id = ctx.req_id;
        state->path = std::move(resolved);
        state->content = std::move(req.content);
        state->create_parents = req.create_parents;

        if (!ctx.responder->Workers().Submit(FsWriteRunner{state}, FsWriteCompletion{state})) {
            ctx.ReplyError(Status::Busy, "Worker queue full");
        }
    }

    void HandleStat(const ServiceCallContext &ctx)
    {
        proto::fs::Stat req;
        if (!proto::DecodeDto(ctx.payload, req)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid stat request");
            return;
        }

        std::filesystem::path resolved;
        if (!guard_.Resolve(*ctx.peer, req.path, false, resolved)) {
            ctx.ReplyError(Status::PermissionDenied, "Path outside application sandbox");
            return;
        }

        auto state = std::make_shared<FsStatState>();
        state->responder = ctx.responder;
        state->client_id = ctx.client_id;
        state->req_id = ctx.req_id;
        state->path = std::move(resolved);

        if (!ctx.responder->Workers().Submit(FsStatRunner{state}, FsStatCompletion{state})) {
            ctx.ReplyError(Status::Busy, "Worker queue full");
        }
    }

    void HandleListDir(const ServiceCallContext &ctx)
    {
        proto::fs::ListDir req;
        if (!proto::DecodeDto(ctx.payload, req)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid list_dir request");
            return;
        }

        std::filesystem::path resolved;
        if (!guard_.Resolve(*ctx.peer, req.path, false, resolved)) {
            ctx.ReplyError(Status::PermissionDenied, "Directory outside application sandbox");
            return;
        }

        auto state = std::make_shared<FsListDirState>();
        state->responder = ctx.responder;
        state->client_id = ctx.client_id;
        state->req_id = ctx.req_id;
        state->path = std::move(resolved);

        if (!ctx.responder->Workers().Submit(FsListDirRunner{state}, FsListDirCompletion{state})) {
            ctx.ReplyError(Status::Busy, "Worker queue full");
        }
    }

    void HandleOpenFd(const ServiceCallContext &ctx)
    {
        proto::fs::OpenFd req;
        if (!proto::DecodeDto(ctx.payload, req)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid open_fd request");
            return;
        }

        if (req.writable && !ctx.peer->privileged) {
            bool has_write = false;
            for (const auto &cap : ctx.peer->capabilities) {
                if (cap == PRISM_SVC_CAP_FS_WRITE) {
                    has_write = true;
                    break;
                }
            }

            if (!has_write) {
                ctx.ReplyError(Status::PermissionDenied, "Missing fs.write capability");
                return;
            }
        }

        std::filesystem::path resolved;
        if (!guard_.Resolve(*ctx.peer, req.path, req.writable, resolved)) {
            ctx.ReplyError(Status::PermissionDenied, "Path outside application sandbox");
            return;
        }

        const int open_flags = (req.writable ? O_RDWR : O_RDONLY) | O_CLOEXEC;
        ScopedFd fd(::open(resolved.c_str(), open_flags));
        if (!fd) {
            ctx.ReplyError(Status::NotFound, "Unable to open requested file");
            return;
        }

        struct stat st{};
        std::uint64_t size = 0;
        if (::fstat(fd.Get(), &st) == 0 && st.st_size > 0) {
            size = static_cast<std::uint64_t>(st.st_size);
        }

        proto::fs::OpenFdReply reply{size, req.writable};
        ctx.ReplyDto(reply, fd.Get());
    }

    void HandleGrantPath(const ServiceCallContext &ctx)
    {
        proto::fs::GrantSessionPath req;
        if (!proto::DecodeDto(ctx.payload, req) || req.app_id.empty() ||
            req.absolute_path.empty()) {
            ctx.ReplyError(Status::InvalidArgument, "app_id and absolute_path are required");
            return;
        }

        guard_.GrantPath(req.app_id, req.absolute_path, req.allow_write);
        ctx.ReplyDto(proto::fs::GrantSessionPathReply{true});
    }

    void HandleReadGrantedText(const ServiceCallContext &ctx)
    {
        proto::fs::ReadGrantedText req;
        if (!proto::DecodeDto(ctx.payload, req) || req.grant_id.empty()) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid read_granted_text request");
            return;
        }

        ResolvedFileGrant resolved;
        if (!grants_->ResolveGrant(*ctx.peer, ctx.client_id, req.grant_id, req.sub_path, false,
                                   false, resolved) ||
            resolved.is_directory) {
            ctx.ReplyError(Status::PermissionDenied, "Invalid or unauthorized file grant");
            return;
        }

        auto state = std::make_shared<FsReadState>();
        state->responder = ctx.responder;
        state->client_id = ctx.client_id;
        state->req_id = ctx.req_id;
        state->method_id = static_cast<std::uint32_t>(proto::fs::Method::ReadGrantedText);
        state->path = std::move(resolved.path);
        state->no_follow = true;

        if (!ctx.responder->Workers().Submit(FsReadRunner{state}, FsReadCompletion{state})) {
            ctx.ReplyError(Status::Busy, "Worker queue full");
        }
    }

    void HandleWriteGrantedAtomic(const ServiceCallContext &ctx)
    {
        proto::fs::WriteGrantedAtomic req;
        if (!proto::DecodeDto(ctx.payload, req) || req.grant_id.empty()) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid write_granted_atomic request");
            return;
        }

        ResolvedFileGrant resolved;
        if (!grants_->ResolveGrant(*ctx.peer, ctx.client_id, req.grant_id, req.sub_path, true,
                                   false, resolved) ||
            resolved.is_directory) {
            ctx.ReplyError(Status::PermissionDenied, "Invalid or non-writable file grant");
            return;
        }

        auto state = std::make_shared<FsWriteState>();
        state->responder = ctx.responder;
        state->client_id = ctx.client_id;
        state->req_id = ctx.req_id;
        state->method_id = static_cast<std::uint32_t>(proto::fs::Method::WriteGrantedAtomic);
        state->path = std::move(resolved.path);
        state->content = std::move(req.content);
        state->create_parents = !req.sub_path.empty() && req.create_parents;
        state->reject_symlink_target = true;

        if (!ctx.responder->Workers().Submit(FsWriteRunner{state}, FsWriteCompletion{state})) {
            ctx.ReplyError(Status::Busy, "Worker queue full");
        }
    }

    void HandleOpenGrantedFd(const ServiceCallContext &ctx)
    {
        proto::fs::OpenGrantedFd req;
        if (!proto::DecodeDto(ctx.payload, req) || req.grant_id.empty()) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid open_granted_fd request");
            return;
        }

        if (req.writable && !PeerHasFsWrite(*ctx.peer)) {
            ctx.ReplyError(Status::PermissionDenied, "Missing fs.write capability");
            return;
        }

        ResolvedFileGrant resolved;
        if (!grants_->ResolveGrant(*ctx.peer, ctx.client_id, req.grant_id, req.sub_path,
                                   req.writable, false, resolved) ||
            resolved.is_directory) {
            ctx.ReplyError(Status::PermissionDenied, "Invalid or unauthorized file grant");
            return;
        }

        int open_flags = (req.writable ? O_RDWR : O_RDONLY) | O_CLOEXEC | O_NOFOLLOW;
        if (req.writable && resolved.allow_create) {
            open_flags |= O_CREAT;
        }

        ScopedFd fd(::open(resolved.path.c_str(), open_flags, 0644));
        if (!fd) {
            const Status st =
                (errno == ELOOP || errno == EACCES) ? Status::PermissionDenied : Status::NotFound;
            ctx.ReplyError(st, "Unable to open granted file");
            return;
        }

        struct stat st{};
        if (::fstat(fd.Get(), &st) != 0 || !S_ISREG(st.st_mode)) {
            ctx.ReplyError(Status::PermissionDenied, "Granted target is not a regular file");
            return;
        }

        const std::uint64_t size = st.st_size > 0 ? static_cast<std::uint64_t>(st.st_size) : 0ULL;
        ctx.ReplyDto(proto::fs::OpenFdReply{size, req.writable}, fd.Get());
    }

    void HandleListGrantedDir(const ServiceCallContext &ctx)
    {
        proto::fs::ListGrantedDir req;
        if (!proto::DecodeDto(ctx.payload, req) || req.grant_id.empty()) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid list_granted_dir request");
            return;
        }

        ResolvedFileGrant resolved;
        if (!grants_->ResolveGrant(*ctx.peer, ctx.client_id, req.grant_id, req.sub_path, false,
                                   true, resolved)) {
            ctx.ReplyError(Status::PermissionDenied, "Invalid or unauthorized directory grant");
            return;
        }

        auto state = std::make_shared<FsListDirState>();
        state->responder = ctx.responder;
        state->client_id = ctx.client_id;
        state->req_id = ctx.req_id;
        state->method_id = static_cast<std::uint32_t>(proto::fs::Method::ListGrantedDir);
        state->path = std::move(resolved.path);

        if (!ctx.responder->Workers().Submit(FsListDirRunner{state}, FsListDirCompletion{state})) {
            ctx.ReplyError(Status::Busy, "Worker queue full");
        }
    }

    SandboxPathGuard guard_;
    std::shared_ptr<SessionGrantStore> grants_;
};

} // namespace

std::unique_ptr<IServiceModule> CreateFsService(const std::filesystem::path &sandbox_root,
                                                std::shared_ptr<SessionGrantStore> grants)
{
    return std::make_unique<FsService>(sandbox_root, std::move(grants));
}

} // namespace prism::svc
