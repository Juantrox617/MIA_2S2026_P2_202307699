#pragma once

#include "mount/mount_manager.hpp"

#include <string>

struct FilesystemReportContent {
    bool success{};
    bool text{};
    std::string content;
    std::string message;
};

class FilesystemReportBuilder {
public:
    FilesystemReportContent build(
        const std::string& name,
        const MountedPartition& partition,
        const std::string& internalPath
    ) const;
};
