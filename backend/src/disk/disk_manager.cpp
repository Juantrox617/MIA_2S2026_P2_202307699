#include "disk/disk_manager.hpp"

#include "disk/inicializador_disco.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <unordered_set>
#include <utility>

namespace {

std::optional<long long> parsePositiveInteger(const std::string& text) {
    long long value{};
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size() || value <= 0) {
        return std::nullopt;
    }
    return value;
}

DiskResult error(std::string message) {
    return {false, "MKDISK: " + std::move(message)};
}

DiskResult removeError(std::string message) {
    return {false, "RMDISK: " + std::move(message)};
}

DiskResult partitionError(std::string message) {
    return {false, "FDISK: " + std::move(message)};
}

std::string fixedString(const char* value, std::size_t size) {
    const char* end = std::find(value, value + size, '\0');
    return std::string(value, end);
}

void copyFixed(char* destination, std::size_t size, const std::string& value) {
    std::fill(destination, destination + size, '\0');
    std::memcpy(destination, value.data(), std::min(size, value.size()));
}

struct Gap {
    int start{};
    int size{};
};

std::optional<Gap> selectGap(std::vector<Gap> gaps, int requested, char fit) {
    gaps.erase(
        std::remove_if(gaps.begin(), gaps.end(), [requested](const Gap& gap) {
            return gap.size < requested;
        }),
        gaps.end()
    );
    if (gaps.empty()) {
        return std::nullopt;
    }
    if (fit == 'B') {
        return *std::min_element(gaps.begin(), gaps.end(), [](const Gap& left, const Gap& right) {
            return left.size < right.size;
        });
    }
    if (fit == 'W') {
        return *std::max_element(gaps.begin(), gaps.end(), [](const Gap& left, const Gap& right) {
            return left.size < right.size;
        });
    }
    return *std::min_element(gaps.begin(), gaps.end(), [](const Gap& left, const Gap& right) {
        return left.start < right.start;
    });
}

bool writeAt(std::fstream& disk, int position, const void* value, std::size_t size) {
    disk.clear();
    disk.seekp(position);
    disk.write(static_cast<const char*>(value), static_cast<std::streamsize>(size));
    disk.flush();
    return disk.good();
}

}

DiskResult DiskManager::executeMkdisk(const commands::Command& command) const {
    if (command.name != "mkdisk") {
        return error("el comando recibido no es válido");
    }

    const std::unordered_set<std::string> allowed{"size", "fit", "unit", "path"};
    std::optional<long long> size;
    std::string path;
    char unit = 'M';
    char fit = 'F';

    for (const commands::Parameter& parameter : command.parameters) {
        if (allowed.find(parameter.name) == allowed.end()) {
            return error("el parámetro -" + parameter.name + " no es reconocido");
        }
        if (!parameter.value) {
            return error("el parámetro -" + parameter.name + " requiere un valor");
        }

        if (parameter.name == "size") {
            size = parsePositiveInteger(*parameter.value);
            if (!size) {
                return error("el tamaño debe ser un número entero mayor que cero");
            }
        } else if (parameter.name == "path") {
            path = *parameter.value;
        } else if (parameter.name == "unit") {
            const std::string value = commands::lower(*parameter.value);
            if (value != "k" && value != "m") {
                return error("la unidad debe ser K o M");
            }
            unit = value == "k" ? 'K' : 'M';
        } else if (parameter.name == "fit") {
            const std::string value = commands::lower(*parameter.value);
            if (value != "bf" && value != "ff" && value != "wf") {
                return error("el ajuste debe ser BF, FF o WF");
            }
            fit = value.front() == 'b' ? 'B' : value.front() == 'w' ? 'W' : 'F';
        }
    }

    if (!size) {
        return error("falta el parámetro obligatorio -size");
    }
    if (path.empty()) {
        return error("falta el parámetro obligatorio -path");
    }

    return createDisk(*size, unit, fit, path);
}

DiskResult DiskManager::createDisk(
    long long size,
    char unit,
    char fit,
    const std::string& path
) const {
    const long long multiplier = unit == 'K' ? 1024LL : 1024LL * 1024LL;
    if (size > std::numeric_limits<int>::max() / multiplier) {
        return error("el tamaño excede la capacidad admitida por el MBR");
    }
    const int sizeBytes = static_cast<int>(size * multiplier);
    if (sizeBytes < static_cast<int>(sizeof(MBR))) {
        return error("el tamaño no permite almacenar el MBR");
    }

    const std::filesystem::path diskPath(path);
    if (commands::lower(diskPath.extension().string()) != ".mia") {
        return error("el archivo debe tener extensión .mia");
    }
    if (std::filesystem::exists(diskPath)) {
        return error("ya existe un archivo en la ruta indicada");
    }

    std::error_code filesystemError;
    const std::filesystem::path parent = diskPath.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, filesystemError);
    }
    if (filesystemError) {
        return error("no fue posible crear las carpetas de la ruta");
    }

    std::ofstream disk(diskPath, std::ios::binary | std::ios::trunc);
    if (!disk) {
        return error("no fue posible crear el archivo");
    }

    const std::array<char, 1024> zeroBuffer{};
    int remaining = sizeBytes;
    while (remaining > 0) {
        const int amount = std::min(remaining, static_cast<int>(zeroBuffer.size()));
        disk.write(zeroBuffer.data(), amount);
        if (!disk) {
            disk.close();
            std::filesystem::remove(diskPath, filesystemError);
            return error("no fue posible completar la escritura del archivo");
        }
        remaining -= amount;
    }

    const MBR mbr = crearMbrInicial(sizeBytes, fit);
    disk.seekp(0);
    disk.write(reinterpret_cast<const char*>(&mbr), sizeof(mbr));
    disk.flush();
    const bool writeSucceeded = disk.good();
    disk.close();

    if (!writeSucceeded || std::filesystem::file_size(diskPath, filesystemError) != static_cast<std::uintmax_t>(sizeBytes)) {
        std::filesystem::remove(diskPath, filesystemError);
        return error("no fue posible verificar el tamaño final del disco");
    }

    return {true, "MKDISK: disco creado correctamente en " + path};
}

DiskResult DiskManager::executeRmdisk(const commands::Command& command) const {
    if (command.name != "rmdisk") {
        return removeError("el comando recibido no es válido");
    }

    std::string path;
    for (const commands::Parameter& parameter : command.parameters) {
        if (parameter.name != "path") {
            return removeError("el parámetro -" + parameter.name + " no es reconocido");
        }
        if (!parameter.value) {
            return removeError("el parámetro -path requiere un valor");
        }
        path = *parameter.value;
    }

    if (path.empty()) {
        return removeError("falta el parámetro obligatorio -path");
    }
    return removeDisk(path);
}

DiskResult DiskManager::removeDisk(const std::string& path) const {
    const std::filesystem::path diskPath(path);
    if (commands::lower(diskPath.extension().string()) != ".mia") {
        return removeError("el archivo debe tener extensión .mia");
    }

    std::error_code filesystemError;
    if (!std::filesystem::is_regular_file(diskPath, filesystemError) || filesystemError) {
        return removeError("el disco no existe");
    }

    std::ifstream disk(diskPath, std::ios::binary);
    MBR mbr{};
    if (!disk.read(reinterpret_cast<char*>(&mbr), sizeof(mbr))) {
        return removeError("el archivo no contiene un MBR válido");
    }
    disk.close();

    const std::uintmax_t physicalSize = std::filesystem::file_size(diskPath, filesystemError);
    if (filesystemError || mbr.mbr_tamano < static_cast<int>(sizeof(MBR))
        || physicalSize != static_cast<std::uintmax_t>(mbr.mbr_tamano)) {
        return removeError("el tamaño del archivo no coincide con su MBR");
    }

    if (!std::filesystem::remove(diskPath, filesystemError) || filesystemError) {
        return removeError("no fue posible eliminar el disco");
    }

    return {true, "RMDISK: disco eliminado correctamente de " + path};
}

std::optional<MBR> DiskManager::readMbr(const std::string& path) const {
    std::ifstream disk(path, std::ios::binary);
    MBR mbr{};
    if (!disk.read(reinterpret_cast<char*>(&mbr), sizeof(mbr))) {
        return std::nullopt;
    }

    std::error_code filesystemError;
    const std::uintmax_t physicalSize = std::filesystem::file_size(path, filesystemError);
    if (filesystemError || mbr.mbr_tamano < static_cast<int>(sizeof(MBR))
        || physicalSize != static_cast<std::uintmax_t>(mbr.mbr_tamano)) {
        return std::nullopt;
    }
    return mbr;
}

std::vector<std::pair<int, EBR>> DiskManager::readLogicalPartitions(
    const std::string& path,
    const Partition& extended
) const {
    std::vector<std::pair<int, EBR>> logicals;
    if (extended.part_type != 'E' || extended.part_s <= static_cast<int>(sizeof(EBR))) {
        return logicals;
    }

    std::ifstream disk(path, std::ios::binary);
    int position = extended.part_start;
    const int extendedEnd = extended.part_start + extended.part_s;
    while (position >= extended.part_start
        && position + static_cast<int>(sizeof(EBR)) <= extendedEnd) {
        EBR ebr{};
        disk.clear();
        disk.seekg(position);
        if (!disk.read(reinterpret_cast<char*>(&ebr), sizeof(ebr))) {
            logicals.clear();
            return logicals;
        }
        if (ebr.part_s > 0) {
            if (ebr.part_start != position + static_cast<int>(sizeof(EBR))
                || ebr.part_start + ebr.part_s > extendedEnd) {
                logicals.clear();
                return logicals;
            }
            logicals.emplace_back(position, ebr);
        }
        if (ebr.part_next == -1) {
            break;
        }
        if (ebr.part_next <= position || ebr.part_next >= extendedEnd) {
            logicals.clear();
            return logicals;
        }
        position = ebr.part_next;
    }
    return logicals;
}

bool DiskManager::isPartitionDeletion(const commands::Command& command) const {
    if (command.name != "fdisk") {
        return false;
    }
    for (const auto& parameter : command.parameters) {
        if (parameter.name == "size" || parameter.name == "add" || parameter.name == "delete") {
            return parameter.name == "delete" && parameter.value
                && (commands::lower(*parameter.value) == "fast"
                    || commands::lower(*parameter.value) == "full");
        }
    }
    return false;
}

DiskResult DiskManager::executeFdisk(
    const commands::Command& command,
    bool partitionMounted,
    bool deletionConfirmed
) const {
    if (command.name != "fdisk") {
        return partitionError("el comando recibido no es válido");
    }

    const std::unordered_set<std::string> allowed{
        "size", "unit", "path", "type", "fit", "name", "add", "delete"
    };
    const commands::Parameter* operation = nullptr;
    for (const auto& parameter : command.parameters) {
        if (allowed.find(parameter.name) == allowed.end()) {
            return partitionError("el parámetro -" + parameter.name + " no es reconocido");
        }
        if (!operation && (parameter.name == "size"
            || parameter.name == "add" || parameter.name == "delete")) {
            operation = &parameter;
        }
    }
    if (!operation) {
        return partitionError("se requiere -size, -add o -delete");
    }

    std::optional<long long> size;
    long long amount = 0;
    bool full = false;
    std::string path;
    std::string name;
    char unit = 'K';
    char type = 'P';
    char fit = 'W';

    for (const commands::Parameter& parameter : command.parameters) {
        if ((&parameter != operation && (parameter.name == "size"
            || parameter.name == "add" || parameter.name == "delete"))
            || (operation->name != "size"
                && (parameter.name == "type" || parameter.name == "fit"))
            || (operation->name == "delete" && parameter.name == "unit")) {
            continue;
        }
        if (!parameter.value) {
            return partitionError("el parámetro -" + parameter.name + " requiere un valor");
        }

        const std::string value = commands::lower(*parameter.value);
        if (parameter.name == "size") {
            size = parsePositiveInteger(*parameter.value);
            if (!size) {
                return partitionError("el tamaño debe ser un número entero mayor que cero");
            }
        } else if (parameter.name == "add") {
            std::string_view text(*parameter.value);
            if (!text.empty() && text.front() == '+') {
                text.remove_prefix(1);
                if (text.empty() || text.front() < '0' || text.front() > '9') {
                    return partitionError("-add debe ser un entero distinto de cero");
                }
            }
            const auto result = std::from_chars(text.data(), text.data() + text.size(), amount);
            if (text.empty() || result.ec != std::errc{}
                || result.ptr != text.data() + text.size() || amount == 0) {
                return partitionError("-add debe ser un entero distinto de cero");
            }
        } else if (parameter.name == "delete") {
            if (value != "fast" && value != "full") {
                return partitionError("-delete debe ser fast o full");
            }
            full = value == "full";
        } else if (parameter.name == "path") {
            path = *parameter.value;
        } else if (parameter.name == "name") {
            name = *parameter.value;
        } else if (parameter.name == "unit") {
            if (value != "b" && value != "k" && value != "m") {
                return partitionError("la unidad debe ser B, K o M");
            }
            unit = value == "b" ? 'B' : value == "m" ? 'M' : 'K';
        } else if (parameter.name == "type") {
            if (value != "p" && value != "e" && value != "l") {
                return partitionError("el tipo debe ser P, E o L");
            }
            type = static_cast<char>(std::toupper(static_cast<unsigned char>(value.front())));
        } else if (parameter.name == "fit") {
            if (value != "bf" && value != "ff" && value != "wf") {
                return partitionError("el ajuste debe ser BF, FF o WF");
            }
            fit = value.front() == 'b' ? 'B' : value.front() == 'f' ? 'F' : 'W';
        }
    }

    if (operation->name == "size" && !size) {
        return partitionError("falta el parámetro obligatorio -size");
    }
    if (path.empty()) {
        return partitionError("falta el parámetro obligatorio -path");
    }
    if (name.empty()) {
        return partitionError("falta el parámetro obligatorio -name");
    }
    if (name.size() > 15) {
        return partitionError("el nombre no puede superar 15 caracteres");
    }

    if (operation->name != "size" && partitionMounted) {
        return partitionError("debe desmontar la partición antes de modificarla o eliminarla");
    }
    if (operation->name == "add") {
        return resizePartition(amount, unit, path, name);
    }
    if (operation->name == "delete") {
        return deletePartition(path, name, full, deletionConfirmed);
    }
    return createPartition(*size, unit, type, fit, path, name);
}

DiskResult DiskManager::createPartition(
    long long size,
    char unit,
    char type,
    char fit,
    const std::string& path,
    const std::string& name
) const {
    long long multiplier = 1;
    if (unit == 'K') {
        multiplier = 1024LL;
    } else if (unit == 'M') {
        multiplier = 1024LL * 1024LL;
    }
    if (size > std::numeric_limits<int>::max() / multiplier) {
        return partitionError("el tamaño excede la capacidad admitida");
    }
    const int sizeBytes = static_cast<int>(size * multiplier);

    const auto loadedMbr = readMbr(path);
    if (!loadedMbr) {
        return partitionError("el disco no existe o su MBR es inválido");
    }
    MBR mbr = *loadedMbr;
    int freeSlot = -1;
    int extendedIndex = -1;
    std::vector<Partition> occupied;

    for (int index = 0; index < 4; ++index) {
        const Partition& partition = mbr.mbr_partitions[index];
        if (partition.part_s <= 0) {
            if (freeSlot == -1) {
                freeSlot = index;
            }
            continue;
        }
        occupied.push_back(partition);
        if (partition.part_type == 'E') {
            extendedIndex = index;
        }
        if (fixedString(partition.part_name, sizeof(partition.part_name)) == name) {
            return partitionError("ya existe una partición con ese nombre");
        }
    }

    if (extendedIndex != -1) {
        const auto logicals = readLogicalPartitions(path, mbr.mbr_partitions[extendedIndex]);
        for (const auto& logical : logicals) {
            if (fixedString(logical.second.part_name, sizeof(logical.second.part_name)) == name) {
                return partitionError("ya existe una partición con ese nombre");
            }
        }
    }

    std::fstream disk(path, std::ios::binary | std::ios::in | std::ios::out);
    if (!disk) {
        return partitionError("no fue posible abrir el disco para escritura");
    }

    if (type != 'L') {
        if (freeSlot == -1) {
            return partitionError("el disco ya contiene cuatro particiones primarias o extendidas");
        }
        if (type == 'E' && extendedIndex != -1) {
            return partitionError("el disco ya contiene una partición extendida");
        }
        if (type == 'E' && sizeBytes <= static_cast<int>(sizeof(EBR))) {
            return partitionError("la partición extendida no tendría espacio utilizable");
        }

        std::sort(occupied.begin(), occupied.end(), [](const Partition& left, const Partition& right) {
            return left.part_start < right.part_start;
        });
        std::vector<Gap> gaps;
        int cursor = static_cast<int>(sizeof(MBR));
        for (const Partition& partition : occupied) {
            if (partition.part_start > cursor) {
                gaps.push_back({cursor, partition.part_start - cursor});
            }
            cursor = std::max(cursor, partition.part_start + partition.part_s);
        }
        if (cursor < mbr.mbr_tamano) {
            gaps.push_back({cursor, mbr.mbr_tamano - cursor});
        }
        const auto selected = selectGap(gaps, sizeBytes, fit);
        if (!selected) {
            return partitionError("no existe espacio contiguo suficiente en el disco");
        }

        Partition partition = crearParticionVacia();
        partition.part_type = type;
        partition.part_fit = fit;
        partition.part_start = selected->start;
        partition.part_s = sizeBytes;
        copyFixed(partition.part_name, sizeof(partition.part_name), name);

        if (type == 'E') {
            EBR ebr{};
            ebr.part_mount = '0';
            ebr.part_fit = fit;
            ebr.part_start = partition.part_start + static_cast<int>(sizeof(EBR));
            ebr.part_s = 0;
            ebr.part_next = -1;
            if (!writeAt(disk, partition.part_start, &ebr, sizeof(ebr))) {
                return partitionError("no fue posible inicializar el EBR");
            }
        }

        mbr.mbr_partitions[freeSlot] = partition;
        if (!writeAt(disk, 0, &mbr, sizeof(mbr))) {
            return partitionError("no fue posible actualizar el MBR");
        }
    } else {
        if (extendedIndex == -1) {
            return partitionError("se requiere una partición extendida para crear una lógica");
        }

        const Partition& extended = mbr.mbr_partitions[extendedIndex];
        auto logicals = readLogicalPartitions(path, extended);
        std::sort(logicals.begin(), logicals.end(), [](const auto& left, const auto& right) {
            return left.first < right.first;
        });
        std::vector<Gap> gaps;
        int cursor = extended.part_start;
        for (const auto& logical : logicals) {
            if (logical.first > cursor) {
                gaps.push_back({cursor, logical.first - cursor});
            }
            cursor = std::max(
                cursor,
                logical.first + static_cast<int>(sizeof(EBR)) + logical.second.part_s
            );
        }
        const int extendedEnd = extended.part_start + extended.part_s;
        if (cursor < extendedEnd) {
            gaps.push_back({cursor, extendedEnd - cursor});
        }
        if (sizeBytes > std::numeric_limits<int>::max() - static_cast<int>(sizeof(EBR))) {
            return partitionError("el tamaño de la partición lógica excede la capacidad admitida");
        }
        const int required = static_cast<int>(sizeof(EBR)) + sizeBytes;
        const auto selected = selectGap(gaps, required, fit);
        if (!selected) {
            return partitionError("no existe espacio suficiente dentro de la extendida");
        }

        EBR ebr{};
        ebr.part_mount = '0';
        ebr.part_fit = fit;
        ebr.part_start = selected->start + static_cast<int>(sizeof(EBR));
        ebr.part_s = sizeBytes;
        ebr.part_next = -1;
        copyFixed(ebr.part_name, sizeof(ebr.part_name), name);

        int previousPosition = -1;
        EBR previous{};
        for (const auto& logical : logicals) {
            if (logical.first < selected->start) {
                previousPosition = logical.first;
                previous = logical.second;
            } else {
                ebr.part_next = logical.first;
                break;
            }
        }
        if (previousPosition == -1 && selected->start != extended.part_start) {
            return partitionError("no fue posible enlazar la partición lógica");
        }
        if (!writeAt(disk, selected->start, &ebr, sizeof(ebr))) {
            return partitionError("no fue posible escribir el EBR");
        }
        if (previousPosition != -1) {
            previous.part_next = selected->start;
            if (!writeAt(disk, previousPosition, &previous, sizeof(previous))) {
                return partitionError("no fue posible actualizar el enlace de EBR");
            }
        }
    }

    disk.close();
    std::error_code filesystemError;
    if (std::filesystem::file_size(path, filesystemError) != static_cast<std::uintmax_t>(mbr.mbr_tamano)) {
        return partitionError("la operación alteró inesperadamente el tamaño del disco");
    }
    return {true, "FDISK: partición " + name + " creada correctamente"};
}

bool DiskManager::markPartitionMounted(
    const std::string& path,
    int partitionIndex,
    int correlative,
    const std::string& id
) const {
    if (partitionIndex < 0 || partitionIndex >= 4 || correlative < 1 || id.size() != 4) {
        return false;
    }
    const auto loadedMbr = readMbr(path);
    if (!loadedMbr || loadedMbr->mbr_partitions[partitionIndex].part_type != 'P') {
        return false;
    }

    MBR mbr = *loadedMbr;
    Partition& partition = mbr.mbr_partitions[partitionIndex];
    partition.part_status = '1';
    partition.part_correlative = correlative;
    std::copy(id.begin(), id.end(), partition.part_id);

    std::fstream disk(path, std::ios::binary | std::ios::in | std::ios::out);
    return disk && writeAt(disk, 0, &mbr, sizeof(mbr));
}
