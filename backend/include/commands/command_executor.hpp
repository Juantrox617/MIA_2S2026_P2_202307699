#pragma once

#include "disk/disk_manager.hpp"
#include "filesystem/filesystem_manager.hpp"
#include "mount/mount_manager.hpp"
#include "report/report_manager.hpp"
#include "users/user_manager.hpp"

#include <mutex>
#include <string>
#include <string_view>

namespace commands {

struct ExecutionResult {
    bool success{};
    std::string output;
};

class CommandExecutor {
public:
    ExecutionResult executeScript(std::string_view script);

private:
    DiskManager diskManager_;
    FilesystemManager filesystemManager_;
    MountManager mountManager_;
    ReportManager reportManager_;
    UserManager userManager_;
    std::mutex executionMutex_;
};

}
