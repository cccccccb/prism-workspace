#include "prism/svc/service_module.hpp"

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

static std::uint64_t FileTimeMs(const std::filesystem::path &path)
{
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) {
        return 0;
    }

    return static_cast<std::uint64_t>(st.st_mtim.tv_sec) * 1000ULL +
           static_cast<std::uint64_t>(st.st_mtim.tv_nsec) / 1000000ULL;
}

static bool WriteFileAtomically(const std::filesystem::path &target, std::string_view content,
                                bool create_parents)
{
    std::error_code ec;
    if (create_parents && target.has_parent_path()) {
        std::filesystem::create_directories(target.parent_path(), ec);
        if (ec) {
            return false;
        }
    }

    const auto now_ns = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path temp_path =
        target.string() + ".prismtmp." + std::to_string(::getpid()) + "." + std::to_string(now_ns);

    ScopedFd fd(::open(temp_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600));
    if (!fd) {
        return false;
    }

    std::size_t written = 0;
    while (written < content.size()) {
        const ssize_t n = ::write(fd.Get(), content.data() + written, content.size() - written);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            ::unlink(temp_path.c_str());
            return false;
        }
        written += static_cast<std::size_t>(n);
    }

    if (::fsync(fd.Get()) != 0) {
        ::unlink(temp_path.c_str());
        return false;
    }

    fd.Reset();
    if (::rename(temp_path.c_str(), target.c_str()) != 0) {
        ::unlink(temp_path.c_str());
        return false;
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
    std::filesystem::path path;
    FsReadTextReplyDto reply;
    Status status{Status::Ok};
};

struct FsReadRunner {
    std::shared_ptr<FsReadState> state;

    void operator()() const
    {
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
        state->reply.mtime_ms = FileTimeMs(state->path);
        state->reply.content = std::move(data);
    }
};

struct FsReadCompletion {
    std::shared_ptr<FsReadState> state;

    void operator()() const
    {
        if (state->status != Status::Ok) {
            const ErrorDetailDto err{"Failed to read file"};
            state->responder->Reply(state->client_id, state->req_id, ServiceId::Fs,
                                    static_cast<std::uint32_t>(FsMethod::ReadText), state->status,
                                    EncodeDto(err));
            return;
        }

        state->responder->Reply(state->client_id, state->req_id, ServiceId::Fs,
                                static_cast<std::uint32_t>(FsMethod::ReadText), Status::Ok,
                                EncodeDto(state->reply));
    }
};

struct FsWriteState {
    ServiceResponder *responder{nullptr};
    ClientId client_id{0};
    std::uint64_t req_id{0};
    std::filesystem::path path;
    std::string content;
    bool create_parents{true};
    FsWriteAtomicReplyDto reply;
    bool ok{false};
};

struct FsWriteRunner {
    std::shared_ptr<FsWriteState> state;

    void operator()() const
    {
        if (!WriteFileAtomically(state->path, state->content, state->create_parents)) {
            return;
        }

        state->reply.bytes_written = state->content.size();
        state->reply.mtime_ms = FileTimeMs(state->path);
        state->ok = true;
    }
};

struct FsWriteCompletion {
    std::shared_ptr<FsWriteState> state;

    void operator()() const
    {
        if (!state->ok) {
            const ErrorDetailDto err{"Atomic file write failed"};
            state->responder->Reply(state->client_id, state->req_id, ServiceId::Fs,
                                    static_cast<std::uint32_t>(FsMethod::WriteAtomic),
                                    Status::InternalError, EncodeDto(err));
            return;
        }

        state->responder->Reply(state->client_id, state->req_id, ServiceId::Fs,
                                static_cast<std::uint32_t>(FsMethod::WriteAtomic), Status::Ok,
                                EncodeDto(state->reply));
    }
};

struct FsStatState {
    ServiceResponder *responder{nullptr};
    ClientId client_id{0};
    std::uint64_t req_id{0};
    std::filesystem::path path;
    FsStatReplyDto reply;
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
        state->reply.mtime_ms = FileTimeMs(state->path);
    }
};

struct FsStatCompletion {
    std::shared_ptr<FsStatState> state;

    void operator()() const
    {
        state->responder->Reply(state->client_id, state->req_id, ServiceId::Fs,
                                static_cast<std::uint32_t>(FsMethod::Stat), Status::Ok,
                                EncodeDto(state->reply));
    }
};

struct FsListDirState {
    ServiceResponder *responder{nullptr};
    ClientId client_id{0};
    std::uint64_t req_id{0};
    std::filesystem::path path;
    FsListDirReplyDto reply;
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
            FsDirEntryDto dto;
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
            const ErrorDetailDto err{"Directory not found"};
            state->responder->Reply(state->client_id, state->req_id, ServiceId::Fs,
                                    static_cast<std::uint32_t>(FsMethod::ListDir), state->status,
                                    EncodeDto(err));
            return;
        }

        state->responder->Reply(state->client_id, state->req_id, ServiceId::Fs,
                                static_cast<std::uint32_t>(FsMethod::ListDir), Status::Ok,
                                EncodeDto(state->reply));
    }
};

constexpr std::array<MethodDescriptor, 6> kFsMethods = {{
    {static_cast<std::uint32_t>(FsMethod::ReadText), "fs.read_text", PRISM_SVC_CAP_FS_READ,
     RiskLevel::Low, CallMode::Unary, "{\"path\":\"string\"}",
     "{\"content\":\"string\",\"size_bytes\":\"uint64\"}",
     "Asynchronously read UTF-8 text from sandboxed app directory or granted path"},
    {static_cast<std::uint32_t>(FsMethod::WriteAtomic), "fs.write_atomic", PRISM_SVC_CAP_FS_WRITE,
     RiskLevel::Medium, CallMode::Unary, "{\"path\":\"string\",\"content\":\"string\"}",
     "{\"bytes_written\":\"uint64\"}",
     "Atomically write UTF-8 text using temp file + fsync + rename"},
    {static_cast<std::uint32_t>(FsMethod::Stat), "fs.stat", PRISM_SVC_CAP_FS_READ, RiskLevel::Low,
     CallMode::Unary, "{\"path\":\"string\"}", "{\"exists\":\"bool\",\"size_bytes\":\"uint64\"}",
     "Query metadata of a sandboxed path"},
    {static_cast<std::uint32_t>(FsMethod::ListDir), "fs.list_dir", PRISM_SVC_CAP_FS_READ,
     RiskLevel::Low, CallMode::Unary, "{\"path\":\"string\"}", "{\"entries\":[]}",
     "List directory entries within app sandbox or granted directory"},
    {static_cast<std::uint32_t>(FsMethod::OpenFd), "fs.open_fd", PRISM_SVC_CAP_FS_READ,
     RiskLevel::Medium, CallMode::Unary, "{\"path\":\"string\",\"writable\":\"bool\"}",
     "{\"size_bytes\":\"uint64\",\"writable\":\"bool\"}",
     "Open sandboxed file and deliver controlled file descriptor via SCM_RIGHTS"},
    {static_cast<std::uint32_t>(FsMethod::GrantSessionPath), "fs.grant_session_path", "",
     RiskLevel::High, CallMode::Unary,
     "{\"app_id\":\"string\",\"absolute_path\":\"string\",\"allow_write\":\"bool\"}",
     "{\"granted\":\"bool\"}", "Privileged Host grant for a user-selected external path"},
}};

class FsService final : public IServiceModule {
public:
    explicit FsService(const std::filesystem::path &sandbox_root) : guard_(sandbox_root)
    {
    }

    ServiceDescriptor Descriptor() const noexcept override
    {
        return {ServiceId::Fs, ServiceName(ServiceId::Fs),
                "Sandboxed async file IO, atomic save, and SCM_RIGHTS fd broker", true, kFsMethods};
    }

    void HandleCall(const ServiceCallContext &ctx) override
    {
        static constexpr std::array<std::pair<FsMethod, MethodHandler>, 6> kHandlers = {{
            {FsMethod::ReadText, &FsService::HandleReadText},
            {FsMethod::WriteAtomic, &FsService::HandleWriteAtomic},
            {FsMethod::Stat, &FsService::HandleStat},
            {FsMethod::ListDir, &FsService::HandleListDir},
            {FsMethod::OpenFd, &FsService::HandleOpenFd},
            {FsMethod::GrantSessionPath, &FsService::HandleGrantPath},
        }};

        const auto method = static_cast<FsMethod>(ctx.method_id);
        for (const auto &[key, handler] : kHandlers) {
            if (key == method) {
                (this->*handler)(ctx);
                return;
            }
        }

        ctx.ReplyError(Status::NotFound, "Unknown fs method");
    }

private:
    using MethodHandler = void (FsService::*)(const ServiceCallContext &);

    void HandleReadText(const ServiceCallContext &ctx)
    {
        FsPathRequestDto req;
        if (!DecodeDto(ctx.payload, req)) {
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
        FsWriteAtomicRequestDto req;
        if (!DecodeDto(ctx.payload, req)) {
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
        FsPathRequestDto req;
        if (!DecodeDto(ctx.payload, req)) {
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
        FsPathRequestDto req;
        if (!DecodeDto(ctx.payload, req)) {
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
        FsPathRequestDto req;
        if (!DecodeDto(ctx.payload, req)) {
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

        FsOpenFdReplyDto reply{size, req.writable};
        ctx.ReplyDto(reply, fd.Get());
    }

    void HandleGrantPath(const ServiceCallContext &ctx)
    {
        FsGrantPathRequestDto req;
        if (!DecodeDto(ctx.payload, req) || req.app_id.empty() || req.absolute_path.empty()) {
            ctx.ReplyError(Status::InvalidArgument, "app_id and absolute_path are required");
            return;
        }

        guard_.GrantPath(req.app_id, req.absolute_path, req.allow_write);
        ctx.ReplyDto(FsGrantPathReplyDto{true});
    }

    SandboxPathGuard guard_;
};

} // namespace

std::unique_ptr<IServiceModule> CreateFsService(const std::filesystem::path &sandbox_root)
{
    return std::make_unique<FsService>(sandbox_root);
}

} // namespace prism::svc
