#include "report/report_manager.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <optional>
#include <spawn.h>
#include <sstream>
#include <sys/wait.h>
#include <unordered_set>
#include <utility>
#include <vector>

extern char** environ;

namespace {

ReportResult reportError(std::string message) {
    return {false, "REP: " + std::move(message)};
}

std::string fixedString(const char* value, std::size_t size) {
    const char* end = std::find(value, value + size, '\0');
    return std::string(value, end);
}

std::string htmlEscape(const std::string& value) {
    std::string result;
    for (const char character : value) {
        if (character == '&') {
            result += "&amp;";
        } else if (character == '<') {
            result += "&lt;";
        } else if (character == '>') {
            result += "&gt;";
        } else if (character == '"') {
            result += "&quot;";
        } else if (character == '\'') {
            result += "&#39;";
        } else {
            result.push_back(character);
        }
    }
    return result;
}

std::string formatTime(std::time_t value) {
    std::array<char, 32> buffer{};
    const std::tm* local = std::localtime(&value);
    if (!local || std::strftime(buffer.data(), buffer.size(), "%d/%m/%Y %H:%M:%S", local) == 0) {
        return "Sin fecha";
    }
    return buffer.data();
}

void addRow(std::ostringstream& dot, const std::string& name, const std::string& value) {
    dot << "<TR><TD ALIGN=\"LEFT\"><B>" << htmlEscape(name)
        << "</B></TD><TD ALIGN=\"LEFT\">" << htmlEscape(value) << "</TD></TR>";
}

std::string percentage(double value) {
    std::ostringstream output;
    output << std::fixed << std::setprecision(2) << value << "%";
    return output.str();
}

}

ReportResult ReportManager::executeRep(
    const commands::Command& command,
    const MountManager& mountManager
) const {
    if (command.name != "rep") {
        return reportError("el comando recibido no es válido");
    }

    const std::unordered_set<std::string> allowed{"name", "path", "id", "path_file_ls"};
    const std::unordered_set<std::string> reportNames{
        "mbr", "disk", "inode", "block", "bm_inode", "bm_block", "tree", "sb", "file", "ls"
    };
    std::string name;
    std::string outputPath;
    std::string id;
    std::string internalPath;

    for (const commands::Parameter& parameter : command.parameters) {
        if (allowed.find(parameter.name) == allowed.end()) {
            return reportError("el parámetro -" + parameter.name + " no es reconocido");
        }
        if (!parameter.value) {
            return reportError("el parámetro -" + parameter.name + " requiere un valor");
        }
        if (parameter.name == "name") {
            name = commands::lower(*parameter.value);
        } else if (parameter.name == "path") {
            outputPath = *parameter.value;
        } else if (parameter.name == "id") {
            id = *parameter.value;
        } else {
            internalPath = *parameter.value;
        }
    }

    if (name.empty()) {
        return reportError("falta el parámetro obligatorio -name");
    }
    if (outputPath.empty()) {
        return reportError("falta el parámetro obligatorio -path");
    }
    if (id.empty()) {
        return reportError("falta el parámetro obligatorio -id");
    }
    if (reportNames.find(name) == reportNames.end()) {
        return reportError("el nombre del reporte no es reconocido");
    }
    if (!internalPath.empty() && name != "file" && name != "ls") {
        return reportError("-path_file_ls solo se admite en los reportes file y ls");
    }

    const auto mounted = mountManager.findById(id);
    if (!mounted) {
        return reportError("no existe una partición montada con el id indicado");
    }
    if (name == "mbr" || name == "disk") {
        const auto mbr = diskManager_.readMbr(mounted->path);
        if (!mbr) {
            return reportError("no fue posible leer el MBR del disco montado");
        }
        if (name == "mbr") {
            return render(createMbrDot(*mbr, mounted->path), outputPath);
        }
        return render(createDiskDot(*mbr, mounted->path), outputPath);
    }

    const FilesystemReportContent report = filesystemReportBuilder_.build(
        name,
        *mounted,
        internalPath
    );
    if (!report.success) {
        return reportError(report.message);
    }
    return report.text
        ? writeText(report.content, outputPath)
        : render(report.content, outputPath);
}

std::string ReportManager::createMbrDot(const MBR& mbr, const std::string& path) const {
    std::ostringstream dot;
    dot << "digraph MBR {"
        << "graph [bgcolor=\"#0f172a\", pad=\"0.35\", nodesep=\"0.35\"];"
        << "node [shape=plain, fontname=\"Arial\"];"
        << "edge [color=\"#38bdf8\", penwidth=2];"
        << "mbr [label=<<TABLE BORDER=\"0\" CELLBORDER=\"1\" CELLSPACING=\"0\" "
        << "CELLPADDING=\"7\" COLOR=\"#38bdf8\" BGCOLOR=\"#e0f2fe\">"
        << "<TR><TD COLSPAN=\"2\" BGCOLOR=\"#38bdf8\"><B>MASTER BOOT RECORD</B></TD></TR>";
    addRow(dot, "mbr_tamano", std::to_string(mbr.mbr_tamano));
    addRow(dot, "mbr_fecha_creacion", formatTime(mbr.mbr_fecha_creacion));
    addRow(dot, "mbr_dsk_signature", std::to_string(mbr.mbr_dsk_signature));
    addRow(dot, "dsk_fit", std::string(1, mbr.dsk_fit));
    dot << "</TABLE>>];";

    for (int index = 0; index < 4; ++index) {
        const Partition& partition = mbr.mbr_partitions[index];
        if (partition.part_s <= 0) {
            continue;
        }
        const std::string node = "partition" + std::to_string(index);
        dot << node << " [label=<<TABLE BORDER=\"0\" CELLBORDER=\"1\" CELLSPACING=\"0\" "
            << "CELLPADDING=\"7\" COLOR=\"#64748b\" BGCOLOR=\"#f8fafc\">"
            << "<TR><TD COLSPAN=\"2\" BGCOLOR=\"#cbd5e1\"><B>PARTITION "
            << index + 1 << "</B></TD></TR>";
        addRow(dot, "part_status", std::string(1, partition.part_status));
        addRow(dot, "part_type", std::string(1, partition.part_type));
        addRow(dot, "part_fit", std::string(1, partition.part_fit));
        addRow(dot, "part_start", std::to_string(partition.part_start));
        addRow(dot, "part_s", std::to_string(partition.part_s));
        addRow(dot, "part_name", fixedString(partition.part_name, sizeof(partition.part_name)));
        addRow(dot, "part_correlative", std::to_string(partition.part_correlative));
        addRow(dot, "part_id", fixedString(partition.part_id, sizeof(partition.part_id)));
        dot << "</TABLE>>];mbr -> " << node << ";";

        if (partition.part_type == 'E') {
            const auto logicals = diskManager_.readLogicalPartitions(path, partition);
            std::string previous = node;
            for (std::size_t logicalIndex = 0; logicalIndex < logicals.size(); ++logicalIndex) {
                const EBR& ebr = logicals[logicalIndex].second;
                const std::string ebrNode = node + "ebr" + std::to_string(logicalIndex);
                dot << ebrNode << " [label=<<TABLE BORDER=\"0\" CELLBORDER=\"1\" CELLSPACING=\"0\" "
                    << "CELLPADDING=\"7\" COLOR=\"#f59e0b\" BGCOLOR=\"#fffbeb\">"
                    << "<TR><TD COLSPAN=\"2\" BGCOLOR=\"#fbbf24\"><B>EBR "
                    << logicalIndex + 1 << "</B></TD></TR>";
                addRow(dot, "part_mount", std::string(1, ebr.part_mount));
                addRow(dot, "part_fit", std::string(1, ebr.part_fit));
                addRow(dot, "part_start", std::to_string(ebr.part_start));
                addRow(dot, "part_s", std::to_string(ebr.part_s));
                addRow(dot, "part_next", std::to_string(ebr.part_next));
                addRow(dot, "part_name", fixedString(ebr.part_name, sizeof(ebr.part_name)));
                dot << "</TABLE>>];" << previous << " -> " << ebrNode << ";";
                previous = ebrNode;
            }
        }
    }
    dot << "}";
    return dot.str();
}

std::string ReportManager::createDiskDot(const MBR& mbr, const std::string& path) const {
    struct Segment {
        std::string name;
        int size{};
        std::string color;
        std::string detail;
    };

    std::vector<Partition> partitions;
    for (const Partition& partition : mbr.mbr_partitions) {
        if (partition.part_s > 0) {
            partitions.push_back(partition);
        }
    }
    std::sort(partitions.begin(), partitions.end(), [](const Partition& left, const Partition& right) {
        return left.part_start < right.part_start;
    });

    std::vector<Segment> segments;
    segments.push_back({"MBR", static_cast<int>(sizeof(MBR)), "#38bdf8", ""});
    int cursor = static_cast<int>(sizeof(MBR));
    for (const Partition& partition : partitions) {
        if (partition.part_start > cursor) {
            segments.push_back({"LIBRE", partition.part_start - cursor, "#e2e8f0", ""});
        }
        const std::string type = partition.part_type == 'E' ? "EXTENDIDA" : "PRIMARIA";
        std::string detail;
        if (partition.part_type == 'E') {
            const auto logicals = diskManager_.readLogicalPartitions(path, partition);
            for (std::size_t index = 0; index < logicals.size(); ++index) {
                if (index > 0) {
                    detail += " | ";
                }
                detail += "EBR + LÓGICA ";
                detail += fixedString(logicals[index].second.part_name, sizeof(logicals[index].second.part_name));
            }
            if (logicals.empty()) {
                detail = "Sin particiones lógicas";
            }
        }
        segments.push_back({
            type + " " + fixedString(partition.part_name, sizeof(partition.part_name)),
            partition.part_s,
            partition.part_type == 'E' ? "#fbbf24" : "#4ade80",
            detail
        });
        cursor = partition.part_start + partition.part_s;
    }
    if (cursor < mbr.mbr_tamano) {
        segments.push_back({"LIBRE", mbr.mbr_tamano - cursor, "#e2e8f0", ""});
    }

    std::ostringstream dot;
    dot << "digraph DISK {"
        << "graph [bgcolor=\"#0f172a\", pad=\"0.4\"];"
        << "node [shape=plain, fontname=\"Arial\"];"
        << "disk [label=<<TABLE BORDER=\"0\" CELLBORDER=\"1\" CELLSPACING=\"0\" "
        << "CELLPADDING=\"12\" COLOR=\"#334155\"><TR>";
    double accumulatedPercentage = 0.0;
    for (std::size_t index = 0; index < segments.size(); ++index) {
        const Segment& segment = segments[index];
        double displayedPercentage{};
        if (index + 1 == segments.size()) {
            displayedPercentage = 100.0 - accumulatedPercentage;
        } else {
            const double rawPercentage = static_cast<double>(segment.size) * 100.0
                / static_cast<double>(mbr.mbr_tamano);
            displayedPercentage = std::round(rawPercentage * 100.0) / 100.0;
            accumulatedPercentage += displayedPercentage;
        }
        dot << "<TD BGCOLOR=\"" << segment.color << "\"><B>"
            << htmlEscape(segment.name) << "</B><BR/>"
            << htmlEscape(percentage(displayedPercentage)) << "<BR/>"
            << segment.size << " bytes";
        if (!segment.detail.empty()) {
            dot << "<BR/><FONT POINT-SIZE=\"9\">" << htmlEscape(segment.detail) << "</FONT>";
        }
        dot << "</TD>";
    }
    dot << "</TR></TABLE>>];}";
    return dot.str();
}

ReportResult ReportManager::render(
    const std::string& dotContent,
    const std::string& outputPath
) const {
    const std::filesystem::path output(outputPath);
    std::string format = commands::lower(output.extension().string());
    if (!format.empty() && format.front() == '.') {
        format.erase(format.begin());
    }
    if (format != "png" && format != "jpg" && format != "jpeg"
        && format != "pdf" && format != "svg") {
        return reportError("la extensión de salida debe ser PNG, JPG, PDF o SVG");
    }

    std::error_code filesystemError;
    if (!output.parent_path().empty()) {
        std::filesystem::create_directories(output.parent_path(), filesystemError);
    }
    if (filesystemError) {
        return reportError("no fue posible crear la carpeta del reporte");
    }

    const std::filesystem::path dotPath = output.string() + ".tmp.dot";
    {
        std::ofstream dotFile(dotPath, std::ios::trunc);
        if (!dotFile || !(dotFile << dotContent)) {
            return reportError("no fue posible escribir la descripción de Graphviz");
        }
    }

    std::string formatArgument = "-T" + format;
    std::string dotExecutable = "dot";
    std::string dotPathText = dotPath.string();
    std::string outputPathText = output.string();
    std::array<char*, 6> arguments{
        dotExecutable.data(),
        formatArgument.data(),
        dotPathText.data(),
        const_cast<char*>("-o"),
        outputPathText.data(),
        nullptr
    };

    pid_t process{};
    const int spawnResult = posix_spawnp(
        &process,
        dotExecutable.c_str(),
        nullptr,
        nullptr,
        arguments.data(),
        environ
    );
    int status{};
    const bool rendered = spawnResult == 0
        && waitpid(process, &status, 0) == process
        && WIFEXITED(status)
        && WEXITSTATUS(status) == 0;
    std::filesystem::remove(dotPath, filesystemError);

    if (!rendered || !std::filesystem::is_regular_file(output, filesystemError)) {
        std::filesystem::remove(output, filesystemError);
        return reportError("Graphviz no está instalado o no pudo generar el reporte");
    }
    return {true, "REP: reporte generado correctamente en " + outputPath};
}

ReportResult ReportManager::writeText(
    const std::string& content,
    const std::string& outputPath
) const {
    const std::filesystem::path output(outputPath);
    std::error_code filesystemError;
    if (!output.parent_path().empty()) {
        std::filesystem::create_directories(output.parent_path(), filesystemError);
    }
    if (filesystemError) {
        return reportError("no fue posible crear la carpeta del reporte");
    }
    std::ofstream file(output, std::ios::binary | std::ios::trunc);
    if (!file || !(file << content)) {
        return reportError("no fue posible escribir el reporte de texto");
    }
    file.close();
    if (!file.good()) {
        return reportError("no fue posible finalizar el reporte de texto");
    }
    return {true, "REP: reporte generado correctamente en " + outputPath};
}
