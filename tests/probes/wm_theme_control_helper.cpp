#include "wm_theme_control_p.hpp"

#include "prism/launch/control_protocol.hpp"
#include "prism/launch/stream.hpp"
#include "prism/theme/compiler.hpp"

#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <fcntl.h>
#include <poll.h>
#include <sys/prctl.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {
using namespace prism;
using namespace prism::tests::wm_theme_control;
using Clock = std::chrono::steady_clock;

void Require(bool condition, std::string_view detail)
{
    if (!condition) {
        throw std::runtime_error(std::string(detail));
    }
}

class Descriptor {
public:
    explicit Descriptor(int fd) : fd_(fd)
    {
        Require(fd >= 0, "Cannot create helper descriptor");
    }

    ~Descriptor()
    {
        Close();
    }

    int Get() const
    {
        return fd_;
    }

    void Close()
    {
        if (fd_ >= 0) {
            close(fd_);
            fd_ = -1;
        }
    }

private:
    int fd_;
};

class Child {
public:
    ~Child()
    {
        Stop();
    }

    void Start(const std::filesystem::path &wm, int parent_fd, int child_fd,
               const sigset_t &original_signals)
    {
        const auto parent = getpid();
        const auto parent_name = std::to_string(parent);
        const auto descriptor = std::to_string(child_fd);
        const auto executable = wm.string();
        pid_ = fork();
        Require(pid_ >= 0, "Cannot fork controlled WM");
        if (pid_ == 0) {
            close(parent_fd);
            if (prctl(PR_SET_PDEATHSIG, SIGTERM) != 0 || getppid() != parent ||
                fcntl(child_fd, F_SETFD, 0) != 0 ||
                sigprocmask(SIG_SETMASK, &original_signals, nullptr) != 0) {
                _exit(126);
            }
            execl(executable.c_str(), executable.c_str(), "--control-fd", descriptor.c_str(),
                  "--parent-pid", parent_name.c_str(), static_cast<char *>(nullptr));
            _exit(127);
        }
    }

    int Pid() const
    {
        return pid_;
    }

    bool Reaped()
    {
        if (pid_ <= 0) {
            return true;
        }
        int status{};
        const auto result = waitpid(pid_, &status, WNOHANG);
        if (result == pid_ || (result < 0 && errno == ECHILD)) {
            pid_ = -1;
            return true;
        }
        return false;
    }

    bool Stop()
    {
        if (Reaped()) {
            return true;
        }
        if (stopping_) {
            return false;
        }
        stopping_ = true;
        kill(pid_, SIGTERM);
        const auto deadline = Clock::now() + std::chrono::seconds(2);
        while (!Reaped() && Clock::now() < deadline) {
            poll(nullptr, 0, 20);
        }
        if (!Reaped()) {
            kill(pid_, SIGKILL);
            const auto killed_deadline = Clock::now() + std::chrono::seconds(1);
            while (!Reaped() && Clock::now() < killed_deadline) {
                poll(nullptr, 0, 20);
            }
        }
        return Reaped();
    }

private:
    pid_t pid_{-1};
    bool stopping_{};
};

ThemeReceipt Receipt(const contracts::ThemeSnapshot &theme, std::uint64_t session, int pid)
{
    const auto *opening = contracts::FindMotion(theme.motion, "task.open");
    const auto *closing = contracts::FindMotion(theme.motion, "task.close");
    Require(opening && closing, "Compiled theme has no task timing");
    ThemeReceipt result;
    result.theme_id = theme.id;
    result.color_scheme = theme.color_scheme;
    result.theme_payload_sha256 = PayloadDigest(theme);
    result.generation = theme.generation;
    result.session = session;
    result.wm_pid = pid;
    result.applied = true;
    result.motion = {theme.motion.id, opening->duration_ms, closing->duration_ms,
                     theme.motion.task_geometry.has_value()};
    CheckReceipt(result);
    return result;
}

void Publish(const std::filesystem::path &path, const ThemeReceipt &receipt)
{
    const auto temporary = path.string() + ".pending";
    Descriptor fd(
        open(temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600));
    const auto bytes = nlohmann::json(receipt).dump(2) + '\n';
    Require(bytes.size() <= 4096, "Theme receipt exceeded its bound");
    std::size_t written{};
    while (written < bytes.size()) {
        const auto result = write(fd.Get(), bytes.data() + written, bytes.size() - written);
        if (result < 0 && errno == EINTR) {
            continue;
        }
        Require(result > 0, "Cannot write controlled WM theme receipt");
        written += static_cast<std::size_t>(result);
    }
    std::filesystem::rename(temporary, path);
}

class Controller {
public:
    Controller(launch::Stream &stream, Child &child, contracts::ThemeSnapshot theme,
               std::filesystem::path receipt)
        : stream_(stream), child_(child), theme_(std::move(theme)), receipt_(std::move(receipt))
    {
    }

    void Drain()
    {
        for (const auto &frame : stream_.Receive()) {
            const auto message = launch::DecodeControl(frame);
            if (!session_) {
                Require(message.type == launch::ControlType::Ready && message.success &&
                            message.permit.session &&
                            message.permit.pid == static_cast<std::uint32_t>(child_.Pid()),
                        "Controlled WM did not send an authenticated Ready receipt");
                session_ = message.permit.session;
                launch::ControlMessage install;
                install.type = launch::ControlType::InstallTheme;
                install.permit.session = session_;
                install.theme = theme_;
                Require(stream_.Queue(launch::EncodeControl(install)),
                        "Cannot queue controlled WM theme installation");
            } else {
                Require(message.permit.session == session_, "Controlled WM changed session");
                if (message.type == launch::ControlType::ThemeApplied) {
                    Require(!ready_ && message.theme_applied.generation == theme_.generation &&
                                message.theme_applied.success,
                            "Controlled WM rejected or mismatched the theme installation");
                    Publish(receipt_, Receipt(theme_, session_, child_.Pid()));
                    ready_ = true;
                }
            }
        }
        stream_.Flush();
        Require(!stream_.Closed(), "Controlled WM control channel closed unexpectedly");
    }

    bool Ready() const
    {
        return ready_;
    }

private:
    launch::Stream &stream_;
    Child &child_;
    contracts::ThemeSnapshot theme_;
    std::filesystem::path receipt_;
    std::uint64_t session_{};
    bool ready_{};
};

void Run(const std::filesystem::path &wm, const std::filesystem::path &resources,
         const std::filesystem::path &receipt)
{
    Require(wm.is_absolute() && resources.is_absolute() && receipt.is_absolute() &&
                !std::filesystem::exists(receipt),
            "Controlled WM requires absolute paths and a fresh receipt destination");
    const auto theme = theme::LoadTheme(resources / "themes", "square", 1, "light");
    Require(theme.motion.task_geometry && theme.motion.task_geometry->panel_projection &&
                theme.motion.task_geometry->panel_projection->rotate_x_degrees != 0,
            "Controlled WM theme lacks a nonzero panel projection");

    sigset_t blocked{}, original{};
    sigemptyset(&blocked);
    sigaddset(&blocked, SIGTERM);
    sigaddset(&blocked, SIGINT);
    Require(sigprocmask(SIG_BLOCK, &blocked, &original) == 0, "Cannot block helper stop signals");
    const auto parent = getppid();
    Require(parent > 1 && prctl(PR_SET_PDEATHSIG, SIGTERM) == 0 && getppid() == parent,
            "Controlled WM helper lost its parent");
    Descriptor signals(signalfd(-1, &blocked, SFD_NONBLOCK | SFD_CLOEXEC));
    int pair[2]{};
    Require(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) == 0,
            "Cannot create controlled WM socketpair");
    launch::Stream stream(pair[0], launch::ControlFrameSize);
    Descriptor child_endpoint(pair[1]);
    Child child;
    child.Start(wm, stream.Fd(), child_endpoint.Get(), original);
    // The helper must release its copy so WM exit produces control EOF.
    child_endpoint.Close();
    Controller controller(stream, child, theme, receipt);
    const auto deadline = Clock::now() + std::chrono::seconds(15);
    for (;;) {
        Require(controller.Ready() || Clock::now() < deadline,
                "Controlled WM theme installation timed out");
        std::array<pollfd, 2> fds{
            {{signals.Get(), POLLIN, 0},
             {stream.Fd(), short(POLLIN | (stream.WantsWrite() ? POLLOUT : 0)), 0}}};
        const int timeout = stream.HasCompleteFrame() ? 0 : (controller.Ready() ? -1 : 100);
        const auto result = poll(fds.data(), fds.size(), timeout);
        if (result < 0 && errno == EINTR) {
            continue;
        }
        Require(result >= 0, "Controlled WM poll failed");
        if (fds[0].revents & POLLIN) {
            signalfd_siginfo signal{};
            Require(read(signals.Get(), &signal, sizeof(signal)) == sizeof(signal),
                    "Cannot consume controlled WM stop signal");
            Require(child.Stop(), "Controlled WM did not reap within its shutdown bound");
            return;
        }
        Require(!child.Reaped(), "Controlled WM exited before helper shutdown");
        if (fds[1].revents || stream.HasCompleteFrame()) {
            controller.Drain();
        }
    }
}

} // namespace

int main(int argc, char **argv)
{
    if (argc != 4) {
        std::fputs("Usage: wm_theme_control_helper WM RESOURCE_ROOT RECEIPT\n", stderr);
        return 2;
    }
    try {
        Run(argv[1], argv[2], argv[3]);
    } catch (const std::exception &error) {
        std::fprintf(stderr, "Controlled WM theme helper: %s\n", error.what());
        return 1;
    }
}
