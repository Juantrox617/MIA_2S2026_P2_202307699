#pragma once

#include "auth/session.hpp"
#include "commands/command_parser.hpp"
#include "filesystem/filesystem_manager.hpp"
#include "mount/mount_manager.hpp"

#include <optional>
#include <string>

struct UserResult {
    bool success{};
    std::string message;
};

class UserManager {
public:
    UserResult execute(
        const commands::Command& command,
        const MountManager& mountManager,
        const FilesystemManager& filesystemManager
    );
    const std::optional<SessionInfo>& activeSession() const;
    std::optional<int> buscarIdUsuario(
        const MountedPartition& particion,
        const FilesystemManager& sistema,
        const std::string& usuario,
        std::string& error
    ) const;

private:
    UserResult executeLogin(
        const commands::Command& command,
        const MountManager& mountManager,
        const FilesystemManager& filesystemManager
    );
    UserResult executeLogout(const commands::Command& command);
    UserResult executeMkgrp(
        const commands::Command& command,
        const MountManager& mountManager,
        const FilesystemManager& filesystemManager
    );
    UserResult executeRmgrp(
        const commands::Command& command,
        const MountManager& mountManager,
        const FilesystemManager& filesystemManager
    );
    UserResult executeMkusr(
        const commands::Command& command,
        const MountManager& mountManager,
        const FilesystemManager& filesystemManager
    );
    UserResult executeRmusr(
        const commands::Command& command,
        const MountManager& mountManager,
        const FilesystemManager& filesystemManager
    );
    UserResult executeChgrp(
        const commands::Command& command,
        const MountManager& mountManager,
        const FilesystemManager& filesystemManager
    );

    std::optional<SessionInfo> session_;
};
