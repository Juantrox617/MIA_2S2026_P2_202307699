#pragma once

#include "commands/command_parser.hpp"
#include "disk/disk_manager.hpp"
#include "mount/mount_manager.hpp"
#include "report/filesystem_report_builder.hpp"

#include <string>

struct ReportResult {
    bool success{};
    std::string message;
};

class ReportManager {
public:
    ReportResult executeRep(
        const commands::Command& command,
        const MountManager& mountManager
    ) const;

private:
    DiskManager diskManager_;
    FilesystemReportBuilder filesystemReportBuilder_;

    std::string createMbrDot(const MBR& mbr, const std::string& path) const;
    std::string createDiskDot(const MBR& mbr, const std::string& path) const;
    ReportResult render(
        const std::string& dotContent,
        const std::string& outputPath
    ) const;
    ReportResult writeText(
        const std::string& content,
        const std::string& outputPath
    ) const;
};
