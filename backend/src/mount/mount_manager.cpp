#include "mount/mount_manager.hpp"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <sstream>
#include <utility>

namespace {

MountResult mountError(std::string message) {
    return {false, "MOUNT: " + std::move(message)};
}

std::string fixedString(const char* value, std::size_t size) {
    const char* end = std::find(value, value + size, '\0');
    return std::string(value, end);
}

std::filesystem::path normalizedPath(const std::string& path) {
    std::error_code error;
    const auto normalized = std::filesystem::weakly_canonical(path, error);
    return error ? std::filesystem::path(path).lexically_normal() : normalized;
}

bool sameDisk(const std::string& left, const std::string& right) {
    return normalizedPath(left) == normalizedPath(right);
}

}

MountResult MountManager::executeMount(const commands::Command& command) {
    if (command.name != "mount") {
        return mountError("el comando recibido no es válido");
    }

    std::string path;
    std::string name;
    for (const commands::Parameter& parameter : command.parameters) {
        if (parameter.name != "path" && parameter.name != "name") {
            return mountError("el parámetro -" + parameter.name + " no es reconocido");
        }
        if (!parameter.value) {
            return mountError("el parámetro -" + parameter.name + " requiere un valor");
        }
        if (parameter.name == "path") {
            path = *parameter.value;
        } else {
            name = *parameter.value;
        }
    }

    if (path.empty()) {
        return mountError("falta el parámetro obligatorio -path");
    }
    if (name.empty()) {
        return mountError("falta el parámetro obligatorio -name");
    }

    const auto mbr = diskManager_.readMbr(path);
    if (!mbr) {
        return mountError("el disco no existe o su MBR es inválido");
    }

    int partitionIndex = -1;
    for (int index = 0; index < 4; ++index) {
        const Partition& partition = mbr->mbr_partitions[index];
        if (partition.part_s > 0
            && fixedString(partition.part_name, sizeof(partition.part_name)) == name) {
            partitionIndex = index;
            break;
        }
    }
    if (partitionIndex == -1) {
        return mountError("la partición indicada no existe");
    }

    const Partition& partition = mbr->mbr_partitions[partitionIndex];
    if (partition.part_type != 'P') {
        return mountError("solo se pueden montar particiones primarias");
    }
    const auto repeated = std::find_if(
        mountedPartitions_.begin(),
        mountedPartitions_.end(),
        [&path, &name](const MountedPartition& mounted) {
            return sameDisk(mounted.path, path) && mounted.name == name;
        }
    );
    if (repeated != mountedPartitions_.end()) {
        return mountError("la partición ya está montada con el id " + repeated->id);
    }

    char letter{};
    const auto diskEntry = std::find_if(
        diskLetters_.begin(),
        diskLetters_.end(),
        [&path](const auto& entry) {
            return sameDisk(entry.first, path);
        }
    );
    const bool newDisk = diskEntry == diskLetters_.end();
    if (!newDisk) {
        letter = diskEntry->second;
    } else {
        if (diskLetters_.size() >= 26) {
            return mountError("se alcanzó el límite de discos montados");
        }
        letter = static_cast<char>('A' + diskLetters_.size());
    }

    int correlative = 1;
    while (correlative <= 4) {
        const std::string candidate = "99" + std::to_string(correlative) + letter;
        const bool occupied = std::any_of(
            mountedPartitions_.begin(), mountedPartitions_.end(),
            [&candidate](const MountedPartition& mounted) {
                return mounted.id == candidate;
            }
        );
        if (!occupied) {
            break;
        }
        ++correlative;
    }
    if (correlative > 4) {
        return mountError("no hay un correlativo disponible para el disco");
    }
    const std::string id = "99" + std::to_string(correlative) + letter;
    if (!diskManager_.markPartitionMounted(path, partitionIndex, correlative, id)) {
        return mountError("no fue posible actualizar la partición en el disco");
    }
    if (newDisk) {
        diskLetters_.emplace_back(path, letter);
    }

    mountedPartitions_.push_back({
        id,
        path,
        name,
        partition.part_start,
        partition.part_s,
        partition.part_type
    });
    return {true, "MOUNT: partición " + name + " montada con id " + id};
}

MountResult MountManager::executeUnmount(const commands::Command& command) {
    if (command.name != "unmount") {
        return {false, "UNMOUNT: el comando recibido no es válido"};
    }
    std::string id;
    for (const auto& parameter : command.parameters) {
        if (parameter.name != "id") {
            return {false, "UNMOUNT: el parámetro -" + parameter.name + " no es reconocido"};
        }
        if (!parameter.value) {
            return {false, "UNMOUNT: -id requiere un valor"};
        }
        id = commands::lower(*parameter.value);
    }
    if (id.empty()) {
        return {false, "UNMOUNT: falta el parámetro obligatorio -id"};
    }
    const auto found = std::find_if(
        mountedPartitions_.begin(), mountedPartitions_.end(),
        [&id](const MountedPartition& mounted) {
            return commands::lower(mounted.id) == id;
        }
    );
    if (found == mountedPartitions_.end()) {
        return {false, "UNMOUNT: no existe una partición montada con el id indicado"};
    }
    const auto mbr = diskManager_.readMbr(found->path);
    if (!mbr) {
        return {false, "UNMOUNT: no fue posible leer el disco"};
    }
    int partitionIndex = -1;
    for (int index = 0; index < 4; ++index) {
        const auto& partition = mbr->mbr_partitions[index];
        if (partition.part_s > 0
            && fixedString(partition.part_name, sizeof(partition.part_name)) == found->name) {
            partitionIndex = index;
            break;
        }
    }
    if (!diskManager_.markPartitionUnmounted(found->path, partitionIndex)) {
        return {false, "UNMOUNT: no fue posible actualizar la partición"};
    }
    const std::string originalId = found->id;
    mountedPartitions_.erase(found);
    return {true, "UNMOUNT: partición " + originalId + " desmontada correctamente"};
}

MountResult MountManager::executeMounted(const commands::Command& command) const {
    if (command.name != "mounted") {
        return {false, "MOUNTED: el comando recibido no es válido"};
    }
    if (!command.parameters.empty()) {
        return {false, "MOUNTED: este comando no acepta parámetros"};
    }
    if (mountedPartitions_.empty()) {
        return {true, "MOUNTED: no hay particiones montadas"};
    }

    std::ostringstream output;
    output << "MOUNTED:";
    for (const MountedPartition& mounted : mountedPartitions_) {
        output << '\n' << mounted.id << " | " << mounted.name << " | " << mounted.path;
    }
    return {true, output.str()};
}

const std::vector<MountedPartition>& MountManager::listarMontajes() const {
    return mountedPartitions_;
}

std::optional<MountedPartition> MountManager::findById(const std::string& id) const {
    const std::string normalized = commands::lower(id);
    const auto mounted = std::find_if(
        mountedPartitions_.begin(),
        mountedPartitions_.end(),
        [&normalized](const MountedPartition& item) {
            return commands::lower(item.id) == normalized;
        }
    );
    if (mounted == mountedPartitions_.end()) {
        return std::nullopt;
    }
    return *mounted;
}

bool MountManager::isDiskMounted(const std::string& path) const {
    return std::any_of(
        mountedPartitions_.begin(),
        mountedPartitions_.end(),
        [&path](const MountedPartition& mounted) {
            return sameDisk(mounted.path, path);
        }
    );
}

bool MountManager::isPartitionMounted(const std::string& path, const std::string& name) const {
    return std::any_of(
        mountedPartitions_.begin(), mountedPartitions_.end(),
        [&path, &name](const MountedPartition& mounted) {
            return sameDisk(mounted.path, path) && mounted.name == name;
        }
    );
}
