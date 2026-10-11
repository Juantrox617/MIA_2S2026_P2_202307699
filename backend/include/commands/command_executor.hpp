#pragma once

#include "disk/disk_manager.hpp"
#include "filesystem/administrador_journal.hpp"
#include "filesystem/filesystem_manager.hpp"
#include "mount/mount_manager.hpp"
#include "report/report_manager.hpp"
#include "users/user_manager.hpp"

#include <functional>
#include <mutex>
#include <string>
#include <string_view>

namespace commands {

struct ExecutionResult {
    bool success{};
    std::string output;
    bool requiresConfirmation{};
};

class CommandExecutor {
public:
    ExecutionResult executeScript(std::string_view script, bool confirmDeletions = false);

private:
    FilesystemResult ejecutarConJournal(
        const Command& comando,
        const SessionInfo& sesion,
        const std::function<FilesystemResult()>& accion
    );

    DiskManager diskManager_;
    FilesystemManager filesystemManager_;
    MountManager mountManager_;
    ReportManager reportManager_;
    UserManager userManager_;
    AdministradorJournal administradorJournal_;
    std::mutex executionMutex_;
};

}
