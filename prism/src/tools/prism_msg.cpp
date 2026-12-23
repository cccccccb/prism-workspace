#include "prism/sdk/launch_client.hpp"
#include "prism/theme/compiler.hpp"
#include "prism/theme/motion_compiler.hpp"
#include <chrono>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <nlohmann/json.hpp>
#include <sstream>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {
struct IpcError {
    std::string status{"error"};
    std::string message;
};

void to_json(nlohmann::json &json, const IpcError &error)
{
    json = {{"status", error.status}, {"message", error.message}};
}

std::string ErrorResponse(std::string message)
{
    return nlohmann::json(IpcError{"error", std::move(message)}).dump();
}

struct ThemeReply {
    std::string status;
    std::uint64_t generation{};
    std::string id;
    std::string name;
    std::string color_scheme;
    std::string motion_id;
    std::string motion_override;
    std::string detail;
};

void to_json(nlohmann::json &json, const ThemeReply &reply)
{
    json = {{"status", reply.status},
            {"generation", reply.generation},
            {"id", reply.id},
            {"name", reply.name},
            {"color_scheme", reply.color_scheme},
            {"motion_id", reply.motion_id},
            {"motion_override", reply.motion_override},
            {"detail", reply.detail}};
}

struct PaletteSummary {
    std::string id;
    std::string polarity;
    std::string contrast;
};

struct ThemeSummary {
    std::string id;
    std::string name;
    std::string extends_id;
    std::string motion_id;
    std::string icon_theme;
    std::vector<PaletteSummary> palettes;
    std::string source_root;
};

void to_json(nlohmann::json &json, const PaletteSummary &p)
{
    json = {{"id", p.id}, {"polarity", p.polarity}, {"contrast", p.contrast}};
}

void to_json(nlohmann::json &json, const ThemeSummary &t)
{
    json = {{"id", t.id},
            {"name", t.name},
            {"extends", t.extends_id},
            {"motion", t.motion_id},
            {"icon_theme", t.icon_theme},
            {"palettes", t.palettes},
            {"source_root", t.source_root}};
}

int HandleListThemes()
{
    const auto roots = prism::theme::DefaultThemeSearchRoots();
    const auto themes = prism::theme::ListThemes(roots);
    std::vector<ThemeSummary> summaries;
    summaries.reserve(themes.size());
    for (const auto &t : themes) {
        ThemeSummary item{t.id,         t.name, t.extends_id.value_or(""), t.motion_id,
                          t.icon_theme, {},     t.source_root.string()};
        item.palettes.reserve(t.palettes.size());
        for (const auto &p : t.palettes) {
            item.palettes.push_back(
                {p.id, p.polarity == prism::contracts::ThemePolarity::Light ? "light" : "dark",
                 p.contrast == prism::contracts::ThemeContrast::High ? "high" : "normal"});
        }
        summaries.push_back(std::move(item));
    }
    std::cout << nlohmann::json(summaries).dump() << '\n';
    return 0;
}

struct MotionSummary {
    std::string id;
    std::string extends_id;
    bool reduced_motion{false};
    std::vector<std::string> transitions;
    std::vector<std::string> choreographies;
    std::string source_root;
};

void to_json(nlohmann::json &json, const MotionSummary &m)
{
    json = {{"id", m.id},
            {"extends", m.extends_id},
            {"reduced_motion", m.reduced_motion},
            {"transitions", m.transitions},
            {"choreographies", m.choreographies},
            {"source_root", m.source_root}};
}

int HandleListMotions()
{
    const auto roots = prism::theme::DefaultMotionSearchRoots();
    auto motions = prism::theme::ListMotions(roots);
    std::vector<MotionSummary> summaries;
    summaries.reserve(motions.size());
    for (auto &m : motions) {
        summaries.push_back({std::move(m.id),
                             m.extends_id ? std::move(*m.extends_id) : std::string{},
                             m.reduced_motion, std::move(m.transitions),
                             std::move(m.choreographies), m.source_root.string()});
    }
    std::cout << nlohmann::json(summaries).dump() << '\n';
    return 0;
}
} // namespace

static void PrintUsage(const char *prog)
{
    std::cout
        << "PrismWM IPC Controller (Swaymsg-like architecture)\n"
        << "Usage: " << prog << " [options] <command> [args...]\n\n"
        << "Options:\n"
        << "  -s <path>      Specify endpoint path (theme commands use the launcher socket) "
           "(default: $PRISMSOCK or $XDG_RUNTIME_DIR/prism-ipc.sock)\n"
        << "  -r, --raw      Output raw JSON response without formatting\n"
        << "  -h, --help     Show this help message\n\n"
        << "Commands:\n"
        << "  get_outputs, outputs            Get connected outputs, resolutions, and refresh "
           "rates\n"
        << "  set_mode <output> <w> <h> [hz]  Dynamically change output resolution and refresh "
           "rate\n"
        << "  get_status, status              Query compositor status, live FPS, and window "
           "metrics\n"
        << "  focus <left|right|up|down>      Geometric closest-neighbour focus navigation\n"
        << "  swap <left|right|up|down>       Geometric neighbour window swap\n"
        << "  workspace, ws [name]            Switch or query dynamic workspaces (1..N)\n"
        << "  layout <splith|splitv|tabbed|stacked|overview|split> Change container layout mode\n"
        << "  tree, get_tree                  Dump multi-level recursive container tree in JSON "
           "(Swaymsg-like)\n"
        << "  set_theme <id>                 Apply a DSL theme through the unified runtime\n"
        << "  set_color_scheme <palette>      Apply a global color palette (e.g. dark, light, "
           "high-contrast-dark)\n"
        << "  set_motion <id|theme>           Override the active motion pack (or 'theme' to "
           "follow the theme)\n"
        << "  get_theme                       Query the applied theme, palette, motion and "
           "generation\n"
        << "  list_themes                     List available themes and palettes across XDG and "
           "system roots\n"
        << "  list_motions                    List available motion packs across XDG and system "
           "roots\n"
        << "  fold [window_index]             Trigger smooth kinetic fold/unfold on tile "
           "(roll-up)\n"
        << "  fullscreen, monocle [win_index] Toggle kinetic fullscreen expansion / restore\n"
        << "  action <app_id> <action_name>   Send action event to application (e.g. "
           "player:toggle)\n"
        << "  ipc_test                        Run zero-copy shared memory IPC latency benchmark\n\n"
        << "Examples:\n"
        << "  " << prog << " get_outputs\n"
        << "  " << prog << " focus right\n"
        << "  " << prog << " swap left\n"
        << "  " << prog << " workspace 2\n"
        << "  " << prog << " layout tabbed\n"
        << "  " << prog << " tree\n"
        << "  " << prog << " fold 0\n"
        << "  " << prog << " fullscreen\n"
        << "  " << prog << " set_theme glass\n";
}

static std::string FindSocketPath(const std::string &custom_sock)
{
    if (!custom_sock.empty()) {
        return custom_sock;
    }

    const char *env_sock = getenv("PRISMSOCK");
    if (env_sock && access(env_sock, F_OK) == 0) {
        return env_sock;
    }

    const char *runtime_dir = getenv("XDG_RUNTIME_DIR");
    if (runtime_dir) {
        std::string p = std::string(runtime_dir) + "/prism-ipc.sock";
        if (access(p.c_str(), F_OK) == 0) {
            return p;
        }
    }

    std::string tmp_sock = "/tmp/prism-ipc-" + std::to_string(getuid()) + ".sock";
    if (access(tmp_sock.c_str(), F_OK) == 0) {
        return tmp_sock;
    }

    // Default fallback
    if (runtime_dir) {
        return std::string(runtime_dir) + "/prism-ipc.sock";
    }
    return tmp_sock;
}

static std::string SendIpcCommand(const std::string &sock_path, const std::string &cmd_line)
{
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        return ErrorResponse("Failed to create socket: " + std::string(strerror(errno)));
    }

    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, sock_path.c_str(), sizeof(addr.sun_path) - 1);

    if (connect(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) < 0) {
        std::string err = strerror(errno);
        close(fd);
        return ErrorResponse("Failed to connect to PrismWM IPC socket '" + sock_path + "': " + err);
    }

    std::string to_send = cmd_line + "\n";
    ssize_t written = write(fd, to_send.data(), to_send.size());
    if (written < 0) {
        close(fd);
        return ErrorResponse("Failed to write to socket");
    }

    std::string response;
    char buf[2048];
    while (true) {
        ssize_t n = read(fd, buf, sizeof(buf) - 1);
        if (n <= 0) {
            break;
        }
        buf[n] = '\0';
        response.append(buf, n);
    }
    close(fd);
    return response;
}

int main(int argc, char *argv[])
{
    std::string custom_sock;
    bool raw_output = false;
    std::vector<std::string> cmd_args;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "-s" && i + 1 < argc) {
            custom_sock = argv[++i];
        } else if (arg == "-r" || arg == "--raw") {
            raw_output = true;
            (void)raw_output;
        } else if (arg == "-h" || arg == "--help") {
            PrintUsage(argv[0]);
            return 0;
        } else {
            cmd_args.push_back(arg);
        }
    }

    if (cmd_args.empty()) {
        PrintUsage(argv[0]);
        return 1;
    }

    if (cmd_args.front() == "list_themes") {
        return HandleListThemes();
    }
    if (cmd_args.front() == "list_motions") {
        return HandleListMotions();
    }

    if (cmd_args.front() == "set_theme" || cmd_args.front() == "theme" ||
        cmd_args.front() == "get_theme" || cmd_args.front() == "set_color_scheme" ||
        cmd_args.front() == "set_motion") {
        const bool query = cmd_args.front() == "get_theme" ||
                           (cmd_args.front() == "theme" && cmd_args.size() == 1);
        if (cmd_args.size() != (query ? 1u : 2u)) {
            PrintUsage(argv[0]);
            return 2;
        }
        prism::sdk::LaunchClient client(custom_sock);
        const bool scheme = cmd_args.front() == "set_color_scheme";
        const bool motion = cmd_args.front() == "set_motion";
        const auto request = client.SelectTheme(
            query || scheme || motion ? std::string{} : cmd_args[1],
            scheme ? cmd_args[1] : std::string{}, motion ? cmd_args[1] : std::string{});
        if (!request) {
            std::cerr << "Cannot connect to the theme owner (launcher socket)\n";
            return 1;
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(12);
        while (client.Connected() && std::chrono::steady_clock::now() < deadline) {
            client.Pump(100);
            for (auto &event : client.TakeThemeEvents()) {
                if (event.request == request) {
                    using prism::contracts::ThemeStatus;
                    const auto status = event.status == ThemeStatus::Rejected  ? "rejected"
                                        : event.status == ThemeStatus::Current ? "current"
                                                                               : "applied";
                    std::cout << nlohmann::json(ThemeReply{status, event.generation, event.id,
                                                           event.name, event.color_scheme,
                                                           event.motion_id, event.motion_override,
                                                           event.detail})
                                     .dump()
                              << '\n';
                    return event.status == ThemeStatus::Rejected ? 1 : 0;
                }
            }
        }
        std::cerr << "Theme acknowledgement timed out or connection closed\n";
        return 1;
    }

    std::string sock_path = FindSocketPath(custom_sock);

    std::ostringstream ss;
    for (size_t i = 0; i < cmd_args.size(); ++i) {
        if (i > 0) {
            ss << " ";
        }
        ss << cmd_args[i];
    }
    std::string cmd_line = ss.str();

    std::string response = SendIpcCommand(sock_path, cmd_line);

    // If raw requested or JSON parse not needed, print as-is
    std::cout << response;
    if (response.empty() || response.back() != '\n') {
        std::cout << "\n";
    }

    return 0;
}
