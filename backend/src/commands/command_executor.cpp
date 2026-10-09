#include "commands/command_executor.hpp"

#include "commands/command_parser.hpp"

#include <sstream>

namespace commands {

ExecutionResult CommandExecutor::executeScript(std::string_view script, bool confirmDeletions) {
    const std::lock_guard<std::mutex> lock(executionMutex_);
    const std::vector<ParsedLine> lines = parseScript(script);
    if (!confirmDeletions) {
        std::ostringstream pending;
        for (const auto& line : lines) {
            if (line.kind != ParsedLine::Kind::Command
                || !diskManager_.isPartitionDeletion(line.command)) {
                continue;
            }
            std::string name;
            std::string path;
            std::string mode;
            for (const auto& parameter : line.command.parameters) {
                if (!parameter.value) {
                    continue;
                }
                if (parameter.name == "name") {
                    name = *parameter.value;
                } else if (parameter.name == "path") {
                    path = *parameter.value;
                } else if (parameter.name == "delete") {
                    mode = commands::lower(*parameter.value);
                }
            }
            if (!name.empty() && !path.empty()) {
                pending << "\nPartición: " << name << " | Disco: " << path
                        << " | Modo: " << mode;
            }
        }
        if (!pending.str().empty()) {
            return {
                false,
                "Confirme las eliminaciones de particiones antes de ejecutar el script:"
                    + pending.str(),
                true
            };
        }
    }
    std::ostringstream output;
    bool success = true;

    for (std::size_t index = 0; index < lines.size(); ++index) {
        const ParsedLine& line = lines[index];

        if (line.kind == ParsedLine::Kind::Comment) {
            output << line.text;
        } else if (line.kind == ParsedLine::Kind::Command) {
            if (line.command.name == "mkdisk") {
                const DiskResult result = diskManager_.executeMkdisk(line.command);
                output << result.message;
                success = result.success && success;
            } else if (line.command.name == "rmdisk") {
                const DiskResult result = diskManager_.executeRmdisk(line.command);
                output << result.message;
                success = result.success && success;
            } else if (line.command.name == "fdisk") {
                std::string path;
                std::string name;
                for (const auto& parameter : line.command.parameters) {
                    if (parameter.value && parameter.name == "path") {
                        path = *parameter.value;
                    } else if (parameter.value && parameter.name == "name") {
                        name = *parameter.value;
                    }
                }
                const DiskResult result = diskManager_.executeFdisk(
                    line.command,
                    mountManager_.isPartitionMounted(path, name),
                    confirmDeletions
                );
                output << result.message;
                success = result.success && success;
            } else if (line.command.name == "mount") {
                const MountResult result = mountManager_.executeMount(line.command);
                output << result.message;
                success = result.success && success;
            } else if (line.command.name == "unmount") {
                const auto session = userManager_.activeSession();
                std::string id;
                for (const auto& parameter : line.command.parameters) {
                    if (parameter.name == "id" && parameter.value) {
                        id = commands::lower(*parameter.value);
                    }
                }
                const MountResult result = mountManager_.executeUnmount(line.command);
                output << result.message;
                success = result.success && success;
                if (result.success && session && commands::lower(session->mountId) == id) {
                    Command logout;
                    logout.name = "logout";
                    const auto ended = userManager_.execute(
                        logout, mountManager_, filesystemManager_
                    );
                    output << '\n' << ended.message;
                }
            } else if (line.command.name == "mounted") {
                const MountResult result = mountManager_.executeMounted(line.command);
                output << result.message;
                success = result.success && success;
            } else if (line.command.name == "mkfs") {
                const FilesystemResult result = filesystemManager_.executeMkfs(
                    line.command,
                    mountManager_
                );
                output << result.message;
                success = result.success && success;
            } else if (line.command.name == "cat") {
                if (!userManager_.activeSession()) {
                    output << "CAT: debe iniciar sesión antes de ejecutar este comando";
                    success = false;
                } else {
                    const FilesystemResult result = filesystemManager_.executeCat(
                        line.command,
                        mountManager_,
                        *userManager_.activeSession()
                    );
                    output << result.message;
                    success = result.success && success;
                }
            } else if (line.command.name == "mkfile") {
                if (!userManager_.activeSession()) {
                    output << "MKFILE: debe iniciar sesión antes de ejecutar este comando";
                    success = false;
                } else {
                    const FilesystemResult result = filesystemManager_.executeMkfile(
                        line.command,
                        mountManager_,
                        *userManager_.activeSession()
                    );
                    output << result.message;
                    success = result.success && success;
                }
            } else if (line.command.name == "mkdir") {
                if (!userManager_.activeSession()) {
                    output << "MKDIR: debe iniciar sesión antes de ejecutar este comando";
                    success = false;
                } else {
                    const FilesystemResult result = filesystemManager_.executeMkdir(
                        line.command,
                        mountManager_,
                        *userManager_.activeSession()
                    );
                    output << result.message;
                    success = result.success && success;
                }
            } else if (line.command.name == "login" || line.command.name == "logout"
                || line.command.name == "mkgrp" || line.command.name == "rmgrp"
                || line.command.name == "mkusr" || line.command.name == "rmusr"
                || line.command.name == "chgrp") {
                const UserResult result = userManager_.execute(
                    line.command,
                    mountManager_,
                    filesystemManager_
                );
                output << result.message;
                success = result.success && success;
            } else if (line.command.name == "rep") {
                const ReportResult result = reportManager_.executeRep(line.command, mountManager_);
                output << result.message;
                success = result.success && success;
            } else {
                output << "Error en línea " << line.command.line
                       << ": el comando " << line.command.name << " no es reconocido";
                success = false;
            }
        } else if (line.kind == ParsedLine::Kind::Error) {
            output << "Error en línea " << line.command.line << ": " << line.text;
            success = false;
        }

        if (index + 1 < lines.size()) {
            output << '\n';
        }
    }

    return {success, output.str()};
}

}
