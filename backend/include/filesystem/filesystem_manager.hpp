#pragma once

#include "auth/session.hpp"
#include "commands/command_parser.hpp"
#include "disk/disk_structures.hpp"
#include "explorer/estructuras_explorador.hpp"
#include "mount/mount_manager.hpp"

#include <optional>
#include <string>

struct FilesystemResult {
    bool success{};
    std::string message;
};

struct FileReadResult {
    bool success{};
    std::string message;
    std::string content;
    Inode inode{};
    int inodeIndex{-1};
};

struct BitmapsPerdida {
    std::string inodos;
    std::string bloques;
};

struct ResultadoPerdida {
    bool success{};
    std::string message;
    std::string id;
    BitmapsPerdida antes;
    BitmapsPerdida despues;
};

class FilesystemManager {
public:
    ResultadoExplorador explorar(const MountedPartition& particion, const SessionInfo& sesion,
        const std::string& ruta) const;
    ResultadoPerdida executeLoss(
        const commands::Command& command,
        const MountManager& mountManager
    ) const;
    FilesystemResult executeMkfs(
        const commands::Command& command,
        const MountManager& mountManager
    ) const;
    std::optional<Superblock> readSuperblock(
        const MountedPartition& partition
    ) const;
    FileReadResult readFile(
        const MountedPartition& partition,
        const std::string& path
    ) const;
    FilesystemResult writeFile(
        const MountedPartition& partition,
        int inodeIndex,
        const std::string& content
    ) const;
    FilesystemResult executeCat(
        const commands::Command& command,
        const MountManager& mountManager,
        const SessionInfo& session
    ) const;
    FilesystemResult executeMkfile(
        const commands::Command& command,
        const MountManager& mountManager,
        const SessionInfo& session
    ) const;
    FilesystemResult executeMkdir(
        const commands::Command& command,
        const MountManager& mountManager,
        const SessionInfo& session
    ) const;
    FilesystemResult executeRemove(
        const commands::Command& command,
        const MountManager& mountManager,
        const SessionInfo& session
    ) const;
    FilesystemResult executeRename(
        const commands::Command& command,
        const MountManager& mountManager,
        const SessionInfo& session
    ) const;
    FilesystemResult executeCopy(
        const commands::Command& command,
        const MountManager& mountManager,
        const SessionInfo& session
    ) const;
    FilesystemResult executeMove(
        const commands::Command& command,
        const MountManager& mountManager,
        const SessionInfo& session
    ) const;
    FilesystemResult executeFind(
        const commands::Command& command,
        const MountManager& mountManager,
        const SessionInfo& session
    ) const;
    FilesystemResult executeChown(
        const commands::Command& command,
        const MountManager& mountManager,
        const SessionInfo& session,
        int nuevoUid
    ) const;

private:
    FilesystemResult formatearParticion(
        const MountedPartition& partition,
        int tipoSistema
    ) const;
    bool canRead(const Inode& inode, const SessionInfo& session) const;
    bool updateAccessTime(
        const MountedPartition& partition,
        const Superblock& superblock,
        int inodeIndex,
        Inode inode
    ) const;
};
