#pragma once

#include "commands/command_parser.hpp"
#include "disk/disk_structures.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

struct DiskResult {
    bool success{};
    std::string message;
    bool requiresConfirmation{};
};

class DiskManager {
public:
    DiskResult executeMkdisk(const commands::Command& command) const;
    DiskResult executeRmdisk(const commands::Command& command) const;
    DiskResult executeFdisk(
        const commands::Command& command,
        bool partitionMounted = false,
        bool deletionConfirmed = false
    ) const;
    bool isPartitionDeletion(const commands::Command& command) const;
    std::optional<MBR> readMbr(const std::string& path) const;
    std::vector<std::pair<int, EBR>> readLogicalPartitions(
        const std::string& path,
        const Partition& extended
    ) const;
    bool markPartitionMounted(
        const std::string& path,
        int partitionIndex,
        int correlative,
        const std::string& id
    ) const;
    bool markPartitionUnmounted(const std::string& path, int partitionIndex) const;

private:
    DiskResult createDisk(
        long long size,
        char unit,
        char fit,
        const std::string& path
    ) const;
    DiskResult removeDisk(const std::string& path) const;
    DiskResult createPartition(
        long long size,
        char unit,
        char type,
        char fit,
        const std::string& path,
        const std::string& name
    ) const;
    DiskResult resizePartition(
        long long amount,
        char unit,
        const std::string& path,
        const std::string& name
    ) const;
    DiskResult deletePartition(
        const std::string& path,
        const std::string& name,
        bool full,
        bool confirmed
    ) const;
};
