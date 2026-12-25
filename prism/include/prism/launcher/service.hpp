#pragma once
#include "prism/runtime/session_task_budget.hpp"
#include <csignal>
#include <filesystem>
#include <memory>
#include <string>

namespace prism::launcher {
struct ServiceConfig {
    std::filesystem::path apps_root, host, themes_root, autostart_dir;
    std::string theme_id{"glass"}, color_scheme{"dark"};
    std::string socket_name{"launcher.sock"}, wayland;
    int wm_fd{-1}, parent_pid{};
    bool autostart{};
    unsigned pool_size{1}, max_workers{24}, startup_timeout_ms{15000};
    runtime::TaskBudgetConfig load_budget;
};

class Service {
public:
    explicit Service(ServiceConfig config);
    ~Service();
    Service(const Service &) = delete;
    Service &operator=(const Service &) = delete;
    int Run(const volatile std::sig_atomic_t &stopping, int signal_fd = -1);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace prism::launcher
