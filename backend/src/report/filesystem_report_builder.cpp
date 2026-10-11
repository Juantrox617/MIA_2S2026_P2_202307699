#include "report/filesystem_report_builder.hpp"

#include "disk/disk_structures.hpp"
#include "filesystem/filesystem_manager.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

struct Snapshot {
    Superblock superblock{};
    std::vector<char> inodeBitmap;
    std::vector<char> blockBitmap;
    std::vector<Inode> inodes;
};

struct BlockAnalysis {
    std::vector<char> kinds;
    std::vector<std::string> edges;
    std::set<int> pointerBlocks;
};

template <typename T>
bool readObject(std::ifstream& disk, std::streamoff position, T& value) {
    disk.clear();
    disk.seekg(position);
    disk.read(reinterpret_cast<char*>(&value), sizeof(value));
    return disk.good();
}

std::streamoff inodePosition(const Superblock& superblock, int index) {
    return superblock.s_inode_start + static_cast<std::streamoff>(index) * sizeof(Inode);
}

std::streamoff blockPosition(const Superblock& superblock, int index) {
    return superblock.s_block_start + static_cast<std::streamoff>(index) * sizeof(FileBlock);
}

bool validBlock(const Snapshot& snapshot, int index) {
    return index >= 0 && index < snapshot.superblock.s_blocks_count;
}

std::string fixedString(const char* value, std::size_t size) {
    const char* end = std::find(value, value + size, '\0');
    return std::string(value, end);
}

std::string htmlEscape(const std::string& value) {
    std::string result;
    for (const unsigned char character : value) {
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
        } else if (character == '\n') {
            result += "<BR ALIGN=\"LEFT\"/>";
        } else if (character == '\r') {
            continue;
        } else if (std::isprint(character) != 0) {
            result.push_back(static_cast<char>(character));
        } else {
            result.push_back('.');
        }
    }
    return result;
}

std::string formatTime(std::time_t value) {
    if (value == 0) {
        return "Sin fecha";
    }
    std::array<char, 32> buffer{};
    const std::tm* local = std::localtime(&value);
    if (!local || std::strftime(buffer.data(), buffer.size(), "%d/%m/%Y %H:%M:%S", local) == 0) {
        return "Sin fecha";
    }
    return buffer.data();
}

std::string permissions(const Inode& inode) {
    return std::string(inode.i_perm, inode.i_perm + 3);
}

void addRow(std::ostringstream& dot, const std::string& name, const std::string& value) {
    dot << "<TR><TD ALIGN=\"LEFT\"><B>" << htmlEscape(name)
        << "</B></TD><TD ALIGN=\"LEFT\">" << htmlEscape(value) << "</TD></TR>";
}

std::string graphStart(const std::string& title, const std::string& direction = "LR") {
    return "digraph " + title + " {graph [bgcolor=\"#0f172a\", pad=\"0.35\", "
        "rankdir=" + direction + "];node [shape=plain, fontname=\"Arial\"];"
        "edge [color=\"#64748b\", penwidth=1.4, arrowsize=0.7];";
}

bool loadSnapshot(
    const MountedPartition& partition,
    std::ifstream& disk,
    Snapshot& snapshot,
    std::string& error
) {
    FilesystemManager filesystemManager;
    const auto superblock = filesystemManager.readSuperblock(partition);
    if (!superblock) {
        error = "la partición no contiene un sistema EXT2 o EXT3 válido";
        return false;
    }
    snapshot.superblock = *superblock;
    snapshot.inodeBitmap.resize(static_cast<std::size_t>(superblock->s_inodes_count));
    snapshot.blockBitmap.resize(static_cast<std::size_t>(superblock->s_blocks_count));
    snapshot.inodes.resize(static_cast<std::size_t>(superblock->s_inodes_count));

    disk.seekg(superblock->s_bm_inode_start);
    if (!disk.read(
            snapshot.inodeBitmap.data(),
            static_cast<std::streamsize>(snapshot.inodeBitmap.size())
        )) {
        error = "no fue posible leer el bitmap de inodos";
        return false;
    }
    disk.seekg(superblock->s_bm_block_start);
    if (!disk.read(
            snapshot.blockBitmap.data(),
            static_cast<std::streamsize>(snapshot.blockBitmap.size())
        )) {
        error = "no fue posible leer el bitmap de bloques";
        return false;
    }
    for (int index = 0; index < superblock->s_inodes_count; ++index) {
        if (snapshot.inodeBitmap[static_cast<std::size_t>(index)] == '1'
            && !readObject(
                disk,
                inodePosition(*superblock, index),
                snapshot.inodes[static_cast<std::size_t>(index)]
            )) {
            error = "no fue posible leer la tabla de inodos";
            return false;
        }
    }
    return true;
}

bool collectPointerData(
    std::ifstream& disk,
    const Snapshot& snapshot,
    int pointerIndex,
    int levels,
    std::vector<int>& blocks
) {
    if (!validBlock(snapshot, pointerIndex)) {
        return false;
    }
    PointerBlock pointers{};
    if (!readObject(disk, blockPosition(snapshot.superblock, pointerIndex), pointers)) {
        return false;
    }
    for (const int child : pointers.b_pointers) {
        if (child < 0) {
            continue;
        }
        if (levels == 1) {
            if (!validBlock(snapshot, child)) {
                return false;
            }
            blocks.push_back(child);
        } else if (!collectPointerData(disk, snapshot, child, levels - 1, blocks)) {
            return false;
        }
    }
    return true;
}

bool inodeDataBlocks(
    std::ifstream& disk,
    const Snapshot& snapshot,
    const Inode& inode,
    std::vector<int>& blocks
) {
    for (int index = 0; index < 12; ++index) {
        if (inode.i_block[index] < 0) {
            continue;
        }
        if (!validBlock(snapshot, inode.i_block[index])) {
            return false;
        }
        blocks.push_back(inode.i_block[index]);
    }
    for (int levels = 1; levels <= 3; ++levels) {
        const int pointerIndex = inode.i_block[11 + levels];
        if (pointerIndex >= 0
            && !collectPointerData(disk, snapshot, pointerIndex, levels, blocks)) {
            return false;
        }
    }
    return true;
}

std::vector<std::string> splitPath(const std::string& path) {
    std::vector<std::string> result;
    std::size_t start = 1;
    while (start < path.size()) {
        const std::size_t end = path.find('/', start);
        const std::string component = path.substr(start, end - start);
        if (!component.empty()) {
            result.push_back(component);
        }
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    return result;
}

std::optional<int> resolvePath(
    std::ifstream& disk,
    const Snapshot& snapshot,
    const std::string& path
) {
    if (path.empty() || path.front() != '/') {
        return std::nullopt;
    }
    int currentIndex = 0;
    for (const std::string& component : splitPath(path)) {
        if (currentIndex < 0 || currentIndex >= snapshot.superblock.s_inodes_count) {
            return std::nullopt;
        }
        const Inode& inode = snapshot.inodes[static_cast<std::size_t>(currentIndex)];
        if (inode.i_type != '0') {
            return std::nullopt;
        }
        std::vector<int> blocks;
        if (!inodeDataBlocks(disk, snapshot, inode, blocks)) {
            return std::nullopt;
        }
        int found = -1;
        for (const int blockIndex : blocks) {
            FolderBlock folder{};
            if (!readObject(disk, blockPosition(snapshot.superblock, blockIndex), folder)) {
                return std::nullopt;
            }
            for (const Content& entry : folder.b_content) {
                if (entry.b_inodo >= 0
                    && fixedString(entry.b_name, sizeof(entry.b_name)) == component) {
                    found = entry.b_inodo;
                    break;
                }
            }
            if (found >= 0) {
                break;
            }
        }
        if (found < 0 || found >= snapshot.superblock.s_inodes_count
            || snapshot.inodeBitmap[static_cast<std::size_t>(found)] != '1') {
            return std::nullopt;
        }
        currentIndex = found;
    }
    return currentIndex;
}

bool analyzePointer(
    std::ifstream& disk,
    const Snapshot& snapshot,
    int pointerIndex,
    int levels,
    char dataKind,
    const std::string& parent,
    BlockAnalysis& analysis
) {
    if (!validBlock(snapshot, pointerIndex)) {
        return false;
    }
    analysis.kinds[static_cast<std::size_t>(pointerIndex)] = 'P';
    analysis.edges.push_back(parent + " -> block" + std::to_string(pointerIndex));
    if (!analysis.pointerBlocks.insert(pointerIndex).second) {
        return true;
    }
    PointerBlock pointers{};
    if (!readObject(disk, blockPosition(snapshot.superblock, pointerIndex), pointers)) {
        return false;
    }
    for (int position = 0; position < 16; ++position) {
        const int child = pointers.b_pointers[position];
        if (child < 0) {
            continue;
        }
        const std::string pointerNode = "block" + std::to_string(pointerIndex);
        if (levels == 1) {
            if (!validBlock(snapshot, child)) {
                return false;
            }
            analysis.kinds[static_cast<std::size_t>(child)] = dataKind;
            analysis.edges.push_back(
                pointerNode + " -> block" + std::to_string(child)
                + " [label=\"" + std::to_string(position) + "\"]"
            );
        } else if (!analyzePointer(
            disk,
            snapshot,
            child,
            levels - 1,
            dataKind,
            pointerNode,
            analysis
        )) {
            return false;
        }
    }
    return true;
}

bool analyzeBlocks(
    std::ifstream& disk,
    const Snapshot& snapshot,
    BlockAnalysis& analysis
) {
    analysis.kinds.assign(static_cast<std::size_t>(snapshot.superblock.s_blocks_count), '?');
    for (int inodeIndex = 0; inodeIndex < snapshot.superblock.s_inodes_count; ++inodeIndex) {
        if (snapshot.inodeBitmap[static_cast<std::size_t>(inodeIndex)] != '1') {
            continue;
        }
        const Inode& inode = snapshot.inodes[static_cast<std::size_t>(inodeIndex)];
        const char dataKind = inode.i_type == '0' ? 'D' : 'F';
        const std::string inodeNode = "inode" + std::to_string(inodeIndex);
        for (int pointer = 0; pointer < 12; ++pointer) {
            const int block = inode.i_block[pointer];
            if (block < 0) {
                continue;
            }
            if (!validBlock(snapshot, block)) {
                return false;
            }
            analysis.kinds[static_cast<std::size_t>(block)] = dataKind;
            analysis.edges.push_back(inodeNode + " -> block" + std::to_string(block));
        }
        for (int levels = 1; levels <= 3; ++levels) {
            const int pointerBlock = inode.i_block[11 + levels];
            if (pointerBlock >= 0 && !analyzePointer(
                disk,
                snapshot,
                pointerBlock,
                levels,
                dataKind,
                inodeNode,
                analysis
            )) {
                return false;
            }
        }
    }

    for (int blockIndex = 0; blockIndex < snapshot.superblock.s_blocks_count; ++blockIndex) {
        if (analysis.kinds[static_cast<std::size_t>(blockIndex)] != 'D') {
            continue;
        }
        FolderBlock folder{};
        if (!readObject(disk, blockPosition(snapshot.superblock, blockIndex), folder)) {
            return false;
        }
        for (const Content& entry : folder.b_content) {
            const std::string name = fixedString(entry.b_name, sizeof(entry.b_name));
            if (entry.b_inodo >= 0 && name != "." && name != "..") {
                analysis.edges.push_back(
                    "block" + std::to_string(blockIndex) + " -> inode"
                    + std::to_string(entry.b_inodo) + " [label=\""
                    + htmlEscape(name) + "\"]"
                );
            }
        }
    }
    return true;
}

std::string inodeNode(int index, const Inode& inode) {
    std::ostringstream dot;
    dot << "inode" << index << " [label=<<TABLE BORDER=\"0\" CELLBORDER=\"1\" "
        << "CELLSPACING=\"0\" CELLPADDING=\"5\" COLOR=\"#38bdf8\" BGCOLOR=\"#e0f2fe\">"
        << "<TR><TD COLSPAN=\"2\" BGCOLOR=\"#38bdf8\"><B>INODO " << index
        << "</B></TD></TR>";
    addRow(dot, "i_uid", std::to_string(inode.i_uid));
    addRow(dot, "i_gid", std::to_string(inode.i_gid));
    addRow(dot, "i_s", std::to_string(inode.i_s));
    addRow(dot, "i_atime", formatTime(inode.i_atime));
    addRow(dot, "i_ctime", formatTime(inode.i_ctime));
    addRow(dot, "i_mtime", formatTime(inode.i_mtime));
    for (int pointer = 0; pointer < 15; ++pointer) {
        addRow(dot, "i_block_" + std::to_string(pointer), std::to_string(inode.i_block[pointer]));
    }
    addRow(dot, "i_type", inode.i_type == '0' ? "Carpeta" : "Archivo");
    addRow(dot, "i_perm", permissions(inode));
    dot << "</TABLE>>];";
    return dot.str();
}

std::string blockNode(
    std::ifstream& disk,
    const Snapshot& snapshot,
    const BlockAnalysis& analysis,
    int index
) {
    std::ostringstream dot;
    const char kind = analysis.kinds[static_cast<std::size_t>(index)];
    const std::string color = kind == 'D' ? "#4ade80" : kind == 'F' ? "#fbbf24" : "#c084fc";
    dot << "block" << index << " [label=<<TABLE BORDER=\"0\" CELLBORDER=\"1\" "
        << "CELLSPACING=\"0\" CELLPADDING=\"5\" COLOR=\"#334155\" BGCOLOR=\"#f8fafc\">"
        << "<TR><TD COLSPAN=\"2\" BGCOLOR=\"" << color << "\"><B>BLOQUE "
        << index << "</B></TD></TR>";
    if (kind == 'D') {
        FolderBlock folder{};
        readObject(disk, blockPosition(snapshot.superblock, index), folder);
        dot << "<TR><TD><B>b_name</B></TD><TD><B>b_inodo</B></TD></TR>";
        for (const Content& entry : folder.b_content) {
            dot << "<TR><TD>" << htmlEscape(fixedString(entry.b_name, sizeof(entry.b_name)))
                << "</TD><TD>" << entry.b_inodo << "</TD></TR>";
        }
    } else if (kind == 'F') {
        FileBlock block{};
        readObject(disk, blockPosition(snapshot.superblock, index), block);
        dot << "<TR><TD COLSPAN=\"2\" ALIGN=\"LEFT\">"
            << htmlEscape(fixedString(block.b_content, sizeof(block.b_content)))
            << "</TD></TR>";
    } else if (kind == 'P') {
        PointerBlock pointers{};
        readObject(disk, blockPosition(snapshot.superblock, index), pointers);
        dot << "<TR><TD><B>posición</B></TD><TD><B>apuntador</B></TD></TR>";
        for (int position = 0; position < 16; ++position) {
            dot << "<TR><TD>" << position << "</TD><TD>"
                << pointers.b_pointers[position] << "</TD></TR>";
        }
    } else {
        dot << "<TR><TD COLSPAN=\"2\">Tipo no identificado</TD></TR>";
    }
    dot << "</TABLE>>];";
    return dot.str();
}

std::string bitmapText(const std::vector<char>& bitmap) {
    std::string output;
    output.reserve(bitmap.size() + bitmap.size() / 20 + 1);
    for (std::size_t index = 0; index < bitmap.size(); ++index) {
        output.push_back(bitmap[index]);
        if ((index + 1) % 20 == 0 || index + 1 == bitmap.size()) {
            output.push_back('\n');
        }
    }
    return output;
}

std::string createInodeDot(const Snapshot& snapshot) {
    std::ostringstream dot;
    dot << graphStart("INODES");
    int previous = -1;
    for (int index = 0; index < snapshot.superblock.s_inodes_count; ++index) {
        if (snapshot.inodeBitmap[static_cast<std::size_t>(index)] != '1') {
            continue;
        }
        dot << inodeNode(index, snapshot.inodes[static_cast<std::size_t>(index)]);
        if (previous >= 0) {
            dot << "inode" << previous << " -> inode" << index << ";";
        }
        previous = index;
    }
    dot << '}';
    return dot.str();
}

std::string createBlockDot(
    std::ifstream& disk,
    const Snapshot& snapshot,
    const BlockAnalysis& analysis
) {
    std::ostringstream dot;
    dot << graphStart("BLOCKS");
    int previous = -1;
    for (int index = 0; index < snapshot.superblock.s_blocks_count; ++index) {
        if (snapshot.blockBitmap[static_cast<std::size_t>(index)] != '1') {
            continue;
        }
        dot << blockNode(disk, snapshot, analysis, index);
        if (previous >= 0) {
            dot << "block" << previous << " -> block" << index << ";";
        }
        previous = index;
    }
    dot << '}';
    return dot.str();
}

std::string createTreeDot(
    std::ifstream& disk,
    const Snapshot& snapshot,
    const BlockAnalysis& analysis
) {
    std::ostringstream dot;
    dot << graphStart("TREE");
    for (int index = 0; index < snapshot.superblock.s_inodes_count; ++index) {
        if (snapshot.inodeBitmap[static_cast<std::size_t>(index)] == '1') {
            dot << inodeNode(index, snapshot.inodes[static_cast<std::size_t>(index)]);
        }
    }
    for (int index = 0; index < snapshot.superblock.s_blocks_count; ++index) {
        if (snapshot.blockBitmap[static_cast<std::size_t>(index)] == '1') {
            dot << blockNode(disk, snapshot, analysis, index);
        }
    }
    for (const std::string& edge : analysis.edges) {
        dot << edge << ';';
    }
    dot << '}';
    return dot.str();
}

std::string createSuperblockDot(const Superblock& superblock) {
    std::ostringstream dot;
    dot << graphStart("SUPERBLOCK", "TB")
        << "sb [label=<<TABLE BORDER=\"0\" CELLBORDER=\"1\" CELLSPACING=\"0\" "
        << "CELLPADDING=\"7\" COLOR=\"#38bdf8\" BGCOLOR=\"#e0f2fe\">"
        << "<TR><TD COLSPAN=\"2\" BGCOLOR=\"#38bdf8\"><B>SUPERBLOQUE</B></TD></TR>";
    addRow(dot, "s_filesystem_type", std::to_string(superblock.s_filesystem_type));
    addRow(dot, "s_inodes_count", std::to_string(superblock.s_inodes_count));
    addRow(dot, "s_blocks_count", std::to_string(superblock.s_blocks_count));
    addRow(dot, "s_free_blocks_count", std::to_string(superblock.s_free_blocks_count));
    addRow(dot, "s_free_inodes_count", std::to_string(superblock.s_free_inodes_count));
    addRow(dot, "s_mtime", formatTime(superblock.s_mtime));
    addRow(dot, "s_umtime", formatTime(superblock.s_umtime));
    addRow(dot, "s_mnt_count", std::to_string(superblock.s_mnt_count));
    addRow(dot, "s_magic", std::to_string(superblock.s_magic));
    addRow(dot, "s_inode_s", std::to_string(superblock.s_inode_s));
    addRow(dot, "s_block_s", std::to_string(superblock.s_block_s));
    addRow(dot, "s_firts_ino", std::to_string(superblock.s_firts_ino));
    addRow(dot, "s_first_blo", std::to_string(superblock.s_first_blo));
    addRow(dot, "s_bm_inode_start", std::to_string(superblock.s_bm_inode_start));
    addRow(dot, "s_bm_block_start", std::to_string(superblock.s_bm_block_start));
    addRow(dot, "s_inode_start", std::to_string(superblock.s_inode_start));
    addRow(dot, "s_block_start", std::to_string(superblock.s_block_start));
    dot << "</TABLE>>];}";
    return dot.str();
}

std::unordered_map<int, std::string> loadUsers(
    const MountedPartition& partition,
    bool groups
) {
    std::unordered_map<int, std::string> result;
    FilesystemManager filesystemManager;
    const FileReadResult users = filesystemManager.readFile(partition, "/users.txt");
    if (!users.success) {
        return result;
    }
    std::istringstream input(users.content);
    std::string line;
    while (std::getline(input, line)) {
        std::vector<std::string> fields;
        std::size_t start = 0;
        while (start <= line.size()) {
            const std::size_t end = line.find(',', start);
            fields.push_back(line.substr(start, end - start));
            if (end == std::string::npos) {
                break;
            }
            start = end + 1;
        }
        try {
            if (groups && fields.size() == 3 && fields[1] == "G") {
                result[std::stoi(fields[0])] = fields[2];
            } else if (!groups && fields.size() == 5 && fields[1] == "U") {
                result[std::stoi(fields[0])] = fields[3];
            }
        } catch (...) {
            continue;
        }
    }
    return result;
}

std::string baseName(const std::string& path) {
    if (path == "/") {
        return "/";
    }
    const std::size_t end = path.find_last_not_of('/');
    const std::size_t start = path.find_last_of('/', end);
    return path.substr(start == std::string::npos ? 0 : start + 1, end - start);
}

std::optional<std::vector<std::pair<std::string, int>>> listEntries(
    std::ifstream& disk,
    const Snapshot& snapshot,
    int inodeIndex,
    const std::string& displayedName
) {
    if (inodeIndex < 0 || inodeIndex >= snapshot.superblock.s_inodes_count) {
        return std::nullopt;
    }
    const Inode& inode = snapshot.inodes[static_cast<std::size_t>(inodeIndex)];
    if (inode.i_type == '1') {
        return std::vector<std::pair<std::string, int>>{{displayedName, inodeIndex}};
    }
    std::vector<int> blocks;
    if (!inodeDataBlocks(disk, snapshot, inode, blocks)) {
        return std::nullopt;
    }
    std::vector<std::pair<std::string, int>> entries;
    for (const int blockIndex : blocks) {
        FolderBlock folder{};
        if (!readObject(disk, blockPosition(snapshot.superblock, blockIndex), folder)) {
            return std::nullopt;
        }
        for (const Content& entry : folder.b_content) {
            const std::string name = fixedString(entry.b_name, sizeof(entry.b_name));
            if (entry.b_inodo >= 0 && name != "." && name != "..") {
                entries.emplace_back(name, entry.b_inodo);
            }
        }
    }
    return entries;
}

std::string createLsDot(
    std::ifstream& disk,
    const Snapshot& snapshot,
    const MountedPartition& partition,
    int inodeIndex,
    const std::string& path
) {
    const auto entries = listEntries(disk, snapshot, inodeIndex, baseName(path));
    if (!entries) {
        return "";
    }
    const auto users = loadUsers(partition, false);
    const auto groups = loadUsers(partition, true);
    std::ostringstream dot;
    dot << graphStart("LS", "TB")
        << "ls [label=<<TABLE BORDER=\"0\" CELLBORDER=\"1\" CELLSPACING=\"0\" "
        << "CELLPADDING=\"6\" COLOR=\"#38bdf8\" BGCOLOR=\"#f8fafc\">"
        << "<TR><TD COLSPAN=\"8\" BGCOLOR=\"#38bdf8\"><B>LS "
        << htmlEscape(path) << "</B></TD></TR>"
        << "<TR><TD><B>Permisos</B></TD><TD><B>Usuario</B></TD><TD><B>Grupo</B></TD>"
        << "<TD><B>Tamaño</B></TD><TD><B>Modificación</B></TD><TD><B>Creación</B></TD>"
        << "<TD><B>Tipo</B></TD><TD><B>Nombre</B></TD></TR>";
    for (const auto& [name, entryIndex] : *entries) {
        if (entryIndex < 0 || entryIndex >= snapshot.superblock.s_inodes_count
            || snapshot.inodeBitmap[static_cast<std::size_t>(entryIndex)] != '1') {
            continue;
        }
        const Inode& inode = snapshot.inodes[static_cast<std::size_t>(entryIndex)];
        const auto user = users.find(inode.i_uid);
        const auto group = groups.find(inode.i_gid);
        dot << "<TR><TD>" << htmlEscape(permissions(inode)) << "</TD><TD>"
            << htmlEscape(user == users.end() ? std::to_string(inode.i_uid) : user->second)
            << "</TD><TD>"
            << htmlEscape(group == groups.end() ? std::to_string(inode.i_gid) : group->second)
            << "</TD><TD>" << inode.i_s << "</TD><TD>" << htmlEscape(formatTime(inode.i_mtime))
            << "</TD><TD>" << htmlEscape(formatTime(inode.i_ctime)) << "</TD><TD>"
            << (inode.i_type == '0' ? "Carpeta" : "Archivo") << "</TD><TD>"
            << htmlEscape(name) << "</TD></TR>";
    }
    dot << "</TABLE>>];}";
    return dot.str();
}

}

FilesystemReportContent FilesystemReportBuilder::build(
    const std::string& name,
    const MountedPartition& partition,
    const std::string& internalPath
) const {
    std::ifstream disk(partition.path, std::ios::binary);
    if (!disk) {
        return {false, false, "", "no fue posible abrir el disco"};
    }
    Snapshot snapshot;
    std::string error;
    if (!loadSnapshot(partition, disk, snapshot, error)) {
        return {false, false, "", error};
    }
    if (name == "bm_inode") {
        return {true, true, bitmapText(snapshot.inodeBitmap), ""};
    }
    if (name == "bm_block") {
        return {true, true, bitmapText(snapshot.blockBitmap), ""};
    }
    if (name == "sb") {
        return {true, false, createSuperblockDot(snapshot.superblock), ""};
    }
    if (name == "inode") {
        return {true, false, createInodeDot(snapshot), ""};
    }
    if (name == "file") {
        if (internalPath.empty()) {
            return {false, true, "", "el reporte file requiere -path_file_ls"};
        }
        FilesystemManager filesystemManager;
        const FileReadResult file = filesystemManager.readFile(partition, internalPath);
        if (!file.success) {
            return {false, true, "", file.message};
        }
        return {true, true, "Archivo: " + internalPath + "\n\n" + file.content, ""};
    }

    BlockAnalysis analysis;
    if (!analyzeBlocks(disk, snapshot, analysis)) {
        return {false, false, "", "se encontraron apuntadores inválidos en EXT2 o EXT3"};
    }
    if (name == "block") {
        return {true, false, createBlockDot(disk, snapshot, analysis), ""};
    }
    if (name == "tree") {
        return {true, false, createTreeDot(disk, snapshot, analysis), ""};
    }
    if (name == "ls") {
        const std::string path = internalPath.empty() ? "/" : internalPath;
        const auto inodeIndex = resolvePath(disk, snapshot, path);
        if (!inodeIndex) {
            return {false, false, "", "la ruta indicada en -path_file_ls no existe"};
        }
        const std::string dot = createLsDot(disk, snapshot, partition, *inodeIndex, path);
        if (dot.empty()) {
            return {false, false, "", "no fue posible leer la ruta para el reporte ls"};
        }
        return {true, false, dot, ""};
    }
    return {false, false, "", "el reporte solicitado no está implementado"};
}
