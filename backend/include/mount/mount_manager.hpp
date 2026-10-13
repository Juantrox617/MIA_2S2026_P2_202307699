#pragma once

#include "commands/command_parser.hpp"
#include "disk/disk_manager.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

struct MountResult {
    bool success{};
    std::string message;
};

struct MountedPartition {
    std::string id;
    std::string path;
    std::string name;
    int start{};
    int size{};
    char type{};
};

class MountManager {
public:
    MountResult executeMount(const commands::Command& command);
    MountResult executeUnmount(const commands::Command& command);
    MountResult executeMounted(const commands::Command& command) const;
    std::optional<MountedPartition> findById(const std::string& id) const;
    const std::vector<MountedPartition>& listarMontajes() const;
    bool isDiskMounted(const std::string& path) const;
    bool isPartitionMounted(const std::string& path, const std::string& name) const;

private:
    DiskManager diskManager_;
    std::vector<MountedPartition> mountedPartitions_;
    std::vector<std::pair<std::string, char>> diskLetters_;
};
