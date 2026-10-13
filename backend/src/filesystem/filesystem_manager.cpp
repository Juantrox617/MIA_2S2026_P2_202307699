#include "filesystem/filesystem_manager.hpp"
#include "filesystem/estructuras_journal.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

constexpr int directPointerCount = 12;
constexpr int pointersPerBlock = 16;
constexpr int maximumDataBlocks = directPointerCount + pointersPerBlock
    + pointersPerBlock * pointersPerBlock
    + pointersPerBlock * pointersPerBlock * pointersPerBlock;
constexpr std::size_t maximumFileSize = static_cast<std::size_t>(maximumDataBlocks)
    * sizeof(FileBlock);

FilesystemResult filesystemError(std::string message) {
    return {false, "MKFS: " + std::move(message)};
}

FileReadResult fileError(std::string message) {
    FileReadResult result;
    result.message = std::move(message);
    return result;
}

Inode emptyInode() {
    Inode inode{};
    inode.i_uid = -1;
    inode.i_gid = -1;
    inode.i_s = -1;
    inode.i_atime = 0;
    inode.i_ctime = 0;
    inode.i_mtime = 0;
    std::fill(std::begin(inode.i_block), std::end(inode.i_block), -1);
    inode.i_type = '\0';
    inode.i_perm[0] = '0';
    inode.i_perm[1] = '0';
    inode.i_perm[2] = '0';
    return inode;
}

FolderBlock emptyFolderBlock() {
    FolderBlock block{};
    for (Content& content : block.b_content) {
        std::fill(std::begin(content.b_name), std::end(content.b_name), '\0');
        content.b_inodo = -1;
    }
    return block;
}

PointerBlock emptyPointerBlock() {
    PointerBlock block{};
    std::fill(std::begin(block.b_pointers), std::end(block.b_pointers), -1);
    return block;
}

void setName(char* destination, std::size_t size, const std::string& value) {
    std::fill(destination, destination + size, '\0');
    std::memcpy(destination, value.data(), std::min(size, value.size()));
}

class TransaccionDisco {
public:
    explicit TransaccionDisco(std::fstream& archivo, const std::string& rutaDisco = "")
        : disco(archivo), anterior(actual), temporal(!rutaDisco.empty()),
          respaldo(temporal ? std::tmpfile() : nullptr), ruta(rutaDisco) {
        actual = this;
    }
    ~TransaccionDisco() {
        actual = anterior;
        if (!confirmada) {
            std::fstream restauracion;
            if (temporal) {
                disco.close();
                restauracion.rdbuf()->pubsetbuf(nullptr, 0);
                restauracion.open(ruta, std::ios::binary | std::ios::in | std::ios::out);
            }
            std::fstream& destino = temporal ? restauracion : disco;
            for (auto cambio = cambios.rbegin(); cambio != cambios.rend(); ++cambio) {
                if (temporal) {
                    cambio->datos.resize(cambio->cantidad);
                    if (!respaldo || std::fseek(respaldo, cambio->posicionRespaldo, SEEK_SET) != 0
                        || std::fread(cambio->datos.data(), 1, cambio->cantidad, respaldo) != cambio->cantidad) {
                        continue;
                    }
                }
                destino.clear();
                destino.seekp(cambio->posicion);
                destino.write(cambio->datos.data(), static_cast<std::streamsize>(cambio->datos.size()));
                if (temporal) {
                    std::string{}.swap(cambio->datos);
                }
            }
            destino.flush();
        }
        if (respaldo) {
            std::fclose(respaldo);
        }
    }
    TransaccionDisco(const TransaccionDisco&) = delete;
    TransaccionDisco& operator=(const TransaccionDisco&) = delete;

    bool respaldar(std::fstream& archivo, std::streamoff posicion, std::size_t cantidad) {
        if (&archivo != &disco) {
            return true;
        }
        if (temporal && !respaldo) {
            return false;
        }
        std::string datos(cantidad, '\0');
        disco.clear();
        disco.seekg(posicion);
        if (!disco.read(datos.data(), static_cast<std::streamsize>(cantidad))) {
            return false;
        }
        if (temporal) {
            const long posicionRespaldo = std::ftell(respaldo);
            if (posicionRespaldo < 0 || std::fwrite(datos.data(), 1, cantidad, respaldo) != cantidad) {
                return false;
            }
            cambios.push_back({posicion, {}, cantidad, posicionRespaldo});
        } else {
            cambios.push_back({posicion, std::move(datos), cantidad, 0});
        }
        return true;
    }
    bool confirmar() {
        disco.flush();
        confirmada = disco.good();
        return confirmada;
    }
    inline static thread_local TransaccionDisco* actual{};

private:
    struct Cambio {
        std::streamoff posicion;
        std::string datos;
        std::size_t cantidad;
        long posicionRespaldo;
    };
    std::fstream& disco;
    TransaccionDisco* anterior;
    std::vector<Cambio> cambios;
    bool confirmada{};
    bool temporal;
    std::FILE* respaldo;
    std::string ruta;
};

bool writeBytes(
    std::fstream& disk,
    std::streamoff position,
    const void* data,
    std::size_t size
) {
    if (TransaccionDisco::actual
        && !TransaccionDisco::actual->respaldar(disk, position, size)) {
        return false;
    }
    disk.clear();
    disk.seekp(position);
    disk.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    return disk.good();
}

template <typename T>
bool readObject(std::fstream& disk, std::streamoff position, T& value) {
    disk.clear();
    disk.seekg(position);
    disk.read(reinterpret_cast<char*>(&value), sizeof(value));
    return disk.good();
}

template <typename T>
bool writeObject(std::fstream& disk, std::streamoff position, const T& value) {
    return writeBytes(disk, position, &value, sizeof(value));
}

std::streamoff inodePosition(const Superblock& superblock, int index) {
    return superblock.s_inode_start + static_cast<std::streamoff>(index) * sizeof(Inode);
}

std::streamoff blockPosition(const Superblock& superblock, int index) {
    return superblock.s_block_start + static_cast<std::streamoff>(index) * sizeof(FileBlock);
}

bool validBlockIndex(const Superblock& superblock, int index) {
    return index >= 0 && index < superblock.s_blocks_count;
}

std::optional<PointerBlock> readPointerBlock(
    std::fstream& disk,
    const Superblock& superblock,
    int index
) {
    if (!validBlockIndex(superblock, index)) {
        return std::nullopt;
    }
    PointerBlock block{};
    if (!readObject(disk, blockPosition(superblock, index), block)) {
        return std::nullopt;
    }
    return block;
}

int pointerCapacity(int levels) {
    int capacity = 1;
    for (int level = 0; level < levels; ++level) {
        capacity *= pointersPerBlock;
    }
    return capacity;
}

std::optional<int> indirectDataBlockAt(
    std::fstream& disk,
    const Superblock& superblock,
    int pointerBlockIndex,
    int levels,
    int offset
) {
    const auto pointers = readPointerBlock(disk, superblock, pointerBlockIndex);
    if (!pointers || levels < 1) {
        return std::nullopt;
    }
    const int childCapacity = pointerCapacity(levels - 1);
    const int childPosition = offset / childCapacity;
    if (childPosition < 0 || childPosition >= pointersPerBlock) {
        return std::nullopt;
    }
    const int child = pointers->b_pointers[childPosition];
    if (levels == 1) {
        return validBlockIndex(superblock, child) ? std::optional<int>(child) : std::nullopt;
    }
    return indirectDataBlockAt(
        disk,
        superblock,
        child,
        levels - 1,
        offset % childCapacity
    );
}

std::optional<int> dataBlockAt(
    std::fstream& disk,
    const Superblock& superblock,
    const Inode& inode,
    int logicalIndex
) {
    if (logicalIndex < 0 || logicalIndex >= maximumDataBlocks) {
        return std::nullopt;
    }
    if (logicalIndex < directPointerCount) {
        const int block = inode.i_block[logicalIndex];
        return validBlockIndex(superblock, block) ? std::optional<int>(block) : std::nullopt;
    }
    int offset = logicalIndex - directPointerCount;
    for (int levels = 1; levels <= 3; ++levels) {
        const int capacity = pointerCapacity(levels);
        if (offset < capacity) {
            return indirectDataBlockAt(
                disk,
                superblock,
                inode.i_block[11 + levels],
                levels,
                offset
            );
        }
        offset -= capacity;
    }
    return std::nullopt;
}

std::string fixedString(const char* value, std::size_t size) {
    const char* end = std::find(value, value + size, '\0');
    return std::string(value, end);
}

std::vector<std::string> splitPath(const std::string& path) {
    std::vector<std::string> components;
    std::size_t start = 1;
    while (start < path.size()) {
        const std::size_t end = path.find('/', start);
        const std::string component = path.substr(start, end - start);
        if (!component.empty()) {
            components.push_back(component);
        }
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    return components;
}

std::optional<int> resolveInode(
    std::fstream& disk,
    const Superblock& superblock,
    const std::string& path
) {
    if (path.empty() || path.front() != '/') {
        return std::nullopt;
    }
    if (path == "/") {
        return 0;
    }

    int currentIndex = 0;
    for (const std::string& component : splitPath(path)) {
        Inode current{};
        const std::streamoff inodePosition = superblock.s_inode_start
            + static_cast<std::streamoff>(currentIndex) * sizeof(Inode);
        if (!readObject(disk, inodePosition, current) || current.i_type != '0') {
            return std::nullopt;
        }

        int nextIndex = -1;
        for (int pointer = 0; pointer < maximumDataBlocks && nextIndex == -1; ++pointer) {
            const auto currentBlock = dataBlockAt(disk, superblock, current, pointer);
            if (!currentBlock) {
                break;
            }
            FolderBlock folder{};
            if (!readObject(disk, blockPosition(superblock, *currentBlock), folder)) {
                return std::nullopt;
            }
            for (const Content& entry : folder.b_content) {
                if (entry.b_inodo >= 0
                    && fixedString(entry.b_name, sizeof(entry.b_name)) == component) {
                    nextIndex = entry.b_inodo;
                    break;
                }
            }
        }
        if (nextIndex < 0 || nextIndex >= superblock.s_inodes_count) {
            return std::nullopt;
        }
        currentIndex = nextIndex;
    }
    return currentIndex;
}

struct MutableFilesystem {
    Superblock superblock{};
    std::vector<char> inodeBitmap;
    std::vector<char> blockBitmap;
};

int reserveIndex(std::vector<char>& bitmap) {
    const auto free = std::find(bitmap.begin(), bitmap.end(), '0');
    if (free == bitmap.end()) {
        return -1;
    }
    *free = '1';
    return static_cast<int>(std::distance(bitmap.begin(), free));
}

bool loadMutableFilesystem(
    std::fstream& disk,
    const Superblock& superblock,
    MutableFilesystem& state
) {
    state.superblock = superblock;
    state.inodeBitmap.resize(static_cast<std::size_t>(superblock.s_inodes_count));
    state.blockBitmap.resize(static_cast<std::size_t>(superblock.s_blocks_count));
    disk.seekg(superblock.s_bm_inode_start);
    if (!disk.read(
            state.inodeBitmap.data(),
            static_cast<std::streamsize>(state.inodeBitmap.size())
        )) {
        return false;
    }
    disk.seekg(superblock.s_bm_block_start);
    if (!disk.read(
            state.blockBitmap.data(),
            static_cast<std::streamsize>(state.blockBitmap.size())
        )) {
        return false;
    }
    return std::all_of(
        state.inodeBitmap.begin(),
        state.inodeBitmap.end(),
        [](char value) {
            return value == '0' || value == '1';
        }
    ) && std::all_of(
        state.blockBitmap.begin(),
        state.blockBitmap.end(),
        [](char value) {
            return value == '0' || value == '1';
        }
    );
}

bool saveMutableFilesystem(
    std::fstream& disk,
    const MountedPartition& partition,
    MutableFilesystem& state
) {
    state.superblock.s_free_inodes_count = static_cast<int>(std::count(
        state.inodeBitmap.begin(),
        state.inodeBitmap.end(),
        '0'
    ));
    state.superblock.s_free_blocks_count = static_cast<int>(std::count(
        state.blockBitmap.begin(),
        state.blockBitmap.end(),
        '0'
    ));
    const auto firstInode = std::find(state.inodeBitmap.begin(), state.inodeBitmap.end(), '0');
    const auto firstBlock = std::find(state.blockBitmap.begin(), state.blockBitmap.end(), '0');
    state.superblock.s_firts_ino = firstInode == state.inodeBitmap.end()
        ? -1
        : static_cast<int>(std::distance(state.inodeBitmap.begin(), firstInode));
    state.superblock.s_first_blo = firstBlock == state.blockBitmap.end()
        ? -1
        : static_cast<int>(std::distance(state.blockBitmap.begin(), firstBlock));

    if (!writeBytes(
            disk,
            state.superblock.s_bm_inode_start,
            state.inodeBitmap.data(),
            state.inodeBitmap.size()
        )
        || !writeBytes(
            disk,
            state.superblock.s_bm_block_start,
            state.blockBitmap.data(),
            state.blockBitmap.size()
        )
        || !writeObject(disk, partition.start, state.superblock)) {
        return false;
    }
    disk.flush();
    return disk.good();
}

bool attachDataBlock(
    std::fstream& disk,
    MutableFilesystem& state,
    Inode& inode,
    int logicalIndex,
    int dataBlock
) {
    if (logicalIndex < 0 || logicalIndex >= maximumDataBlocks) {
        return false;
    }
    if (logicalIndex < directPointerCount) {
        inode.i_block[logicalIndex] = dataBlock;
        return true;
    }

    const auto attachIndirect = [&](
        auto&& self,
        int& pointerBlockIndex,
        int levels,
        int offset
    ) -> bool {
        PointerBlock pointers = emptyPointerBlock();
        if (pointerBlockIndex < 0) {
            pointerBlockIndex = reserveIndex(state.blockBitmap);
            if (pointerBlockIndex < 0) {
                return false;
            }
        } else {
            const auto loaded = readPointerBlock(
                disk,
                state.superblock,
                pointerBlockIndex
            );
            if (!loaded) {
                return false;
            }
            pointers = *loaded;
        }
        const int childCapacity = pointerCapacity(levels - 1);
        const int childPosition = offset / childCapacity;
        if (levels == 1) {
            pointers.b_pointers[childPosition] = dataBlock;
        } else if (!self(
            self,
            pointers.b_pointers[childPosition],
            levels - 1,
            offset % childCapacity
        )) {
            return false;
        }
        return writeObject(
            disk,
            blockPosition(state.superblock, pointerBlockIndex),
            pointers
        );
    };

    int offset = logicalIndex - directPointerCount;
    for (int levels = 1; levels <= 3; ++levels) {
        const int capacity = pointerCapacity(levels);
        if (offset < capacity) {
            return attachIndirect(
                attachIndirect,
                inode.i_block[11 + levels],
                levels,
                offset
            );
        }
        offset -= capacity;
    }
    return false;
}

bool readInode(
    std::fstream& disk,
    const Superblock& superblock,
    int index,
    Inode& inode
) {
    return index >= 0 && index < superblock.s_inodes_count
        && readObject(disk, inodePosition(superblock, index), inode);
}

bool writeInode(
    std::fstream& disk,
    const Superblock& superblock,
    int index,
    const Inode& inode
) {
    return index >= 0 && index < superblock.s_inodes_count
        && writeObject(disk, inodePosition(superblock, index), inode);
}

bool canWrite(const Inode& inode, const SessionInfo& session) {
    if (session.user == "root") {
        return true;
    }
    int permissionIndex = 2;
    if (inode.i_uid == session.uid) {
        permissionIndex = 0;
    } else if (inode.i_gid == session.gid) {
        permissionIndex = 1;
    }
    const char permission = inode.i_perm[permissionIndex];
    return permission >= '0' && permission <= '7' && ((permission - '0') & 2) != 0;
}

std::optional<int> findChild(
    std::fstream& disk,
    const Superblock& superblock,
    const Inode& directory,
    const std::string& name,
    bool& valid
) {
    valid = directory.i_type == '0';
    if (!valid) {
        return std::nullopt;
    }
    for (int logicalIndex = 0; logicalIndex < maximumDataBlocks; ++logicalIndex) {
        const auto dataBlock = dataBlockAt(disk, superblock, directory, logicalIndex);
        if (!dataBlock) {
            break;
        }
        FolderBlock folder{};
        if (!readObject(disk, blockPosition(superblock, *dataBlock), folder)) {
            valid = false;
            return std::nullopt;
        }
        for (const Content& entry : folder.b_content) {
            if (entry.b_inodo >= 0
                && fixedString(entry.b_name, sizeof(entry.b_name)) == name) {
                return entry.b_inodo;
            }
        }
    }
    return std::nullopt;
}

bool addDirectoryEntry(
    std::fstream& disk,
    MutableFilesystem& state,
    int parentIndex,
    Inode parent,
    const std::string& name,
    int childIndex
) {
    int assignedBlocks = 0;
    for (; assignedBlocks < maximumDataBlocks; ++assignedBlocks) {
        const auto dataBlock = dataBlockAt(
            disk,
            state.superblock,
            parent,
            assignedBlocks
        );
        if (!dataBlock) {
            break;
        }
        FolderBlock folder{};
        if (!readObject(disk, blockPosition(state.superblock, *dataBlock), folder)) {
            return false;
        }
        for (Content& entry : folder.b_content) {
            if (entry.b_inodo < 0) {
                setName(entry.b_name, sizeof(entry.b_name), name);
                entry.b_inodo = childIndex;
                parent.i_s = std::max(parent.i_s,
                    (assignedBlocks + 1) * static_cast<int>(sizeof(FolderBlock)));
                parent.i_mtime = std::time(nullptr);
                return writeObject(
                    disk,
                    blockPosition(state.superblock, *dataBlock),
                    folder
                ) && writeInode(disk, state.superblock, parentIndex, parent);
            }
        }
    }

    if (assignedBlocks >= maximumDataBlocks) {
        return false;
    }
    const int newBlock = reserveIndex(state.blockBitmap);
    if (newBlock < 0 || !attachDataBlock(
        disk,
        state,
        parent,
        assignedBlocks,
        newBlock
    )) {
        return false;
    }
    FolderBlock folder = emptyFolderBlock();
    setName(folder.b_content[0].b_name, sizeof(folder.b_content[0].b_name), name);
    folder.b_content[0].b_inodo = childIndex;
    parent.i_s = (assignedBlocks + 1) * static_cast<int>(sizeof(FolderBlock));
    parent.i_mtime = std::time(nullptr);
    return writeObject(disk, blockPosition(state.superblock, newBlock), folder)
        && writeInode(disk, state.superblock, parentIndex, parent);
}

std::optional<int> createDirectory(
    std::fstream& disk,
    MutableFilesystem& state,
    int parentIndex,
    const Inode& parent,
    const std::string& name,
    const SessionInfo& session
) {
    const int inodeIndex = reserveIndex(state.inodeBitmap);
    const int dataBlock = reserveIndex(state.blockBitmap);
    if (inodeIndex < 0 || dataBlock < 0) {
        return std::nullopt;
    }

    const std::time_t now = std::time(nullptr);
    Inode inode = emptyInode();
    inode.i_uid = session.uid;
    inode.i_gid = session.gid;
    inode.i_s = static_cast<int>(sizeof(FolderBlock));
    inode.i_atime = now;
    inode.i_ctime = now;
    inode.i_mtime = now;
    inode.i_block[0] = dataBlock;
    inode.i_type = '0';
    inode.i_perm[0] = '6';
    inode.i_perm[1] = '6';
    inode.i_perm[2] = '4';

    FolderBlock folder = emptyFolderBlock();
    setName(folder.b_content[0].b_name, sizeof(folder.b_content[0].b_name), ".");
    folder.b_content[0].b_inodo = inodeIndex;
    setName(folder.b_content[1].b_name, sizeof(folder.b_content[1].b_name), "..");
    folder.b_content[1].b_inodo = parentIndex;

    if (!writeInode(disk, state.superblock, inodeIndex, inode)
        || !writeObject(disk, blockPosition(state.superblock, dataBlock), folder)
        || !addDirectoryEntry(disk, state, parentIndex, parent, name, inodeIndex)) {
        return std::nullopt;
    }
    return inodeIndex;
}

bool createFile(
    std::fstream& disk,
    MutableFilesystem& state,
    int parentIndex,
    const Inode& parent,
    const std::string& name,
    const std::string& content,
    const SessionInfo& session
) {
    const int inodeIndex = reserveIndex(state.inodeBitmap);
    if (inodeIndex < 0) {
        return false;
    }

    const std::time_t now = std::time(nullptr);
    Inode inode = emptyInode();
    inode.i_uid = session.uid;
    inode.i_gid = session.gid;
    inode.i_s = static_cast<int>(content.size());
    inode.i_atime = now;
    inode.i_ctime = now;
    inode.i_mtime = now;
    inode.i_type = '1';
    inode.i_perm[0] = '6';
    inode.i_perm[1] = '6';
    inode.i_perm[2] = '4';

    const int requiredBlocks = content.empty()
        ? 0
        : static_cast<int>((content.size() + sizeof(FileBlock) - 1) / sizeof(FileBlock));
    std::size_t offset = 0;
    for (int logicalIndex = 0; logicalIndex < requiredBlocks; ++logicalIndex) {
        const int dataBlock = reserveIndex(state.blockBitmap);
        if (dataBlock < 0 || !attachDataBlock(
            disk,
            state,
            inode,
            logicalIndex,
            dataBlock
        )) {
            return false;
        }
        FileBlock block{};
        const std::size_t amount = std::min(sizeof(block.b_content), content.size() - offset);
        std::memcpy(block.b_content, content.data() + offset, amount);
        if (!writeObject(disk, blockPosition(state.superblock, dataBlock), block)) {
            return false;
        }
        offset += amount;
    }

    return writeInode(disk, state.superblock, inodeIndex, inode)
        && addDirectoryEntry(disk, state, parentIndex, parent, name, inodeIndex);
}

bool validPathComponent(const std::string& component) {
    return !component.empty() && component != "." && component != ".."
        && component.size() <= sizeof(Content::b_name);
}

struct EntradaEncontrada {
    int padreIndex{};
    Inode padre{};
    int objetoIndex{};
    Inode objeto{};
    int bloqueIndex{};
    int posicion{};
};

struct EntradaCarpeta {
    int bloqueIndex{};
    int posicion{};
    Content contenido{};
};

bool leerInodoAsignado(
    std::fstream& disco,
    const MutableFilesystem& estado,
    int indice,
    Inode& inodo
) {
    return indice >= 0 && indice < estado.superblock.s_inodes_count
        && estado.inodeBitmap[static_cast<std::size_t>(indice)] == '1'
        && readInode(disco, estado.superblock, indice, inodo)
        && (inodo.i_type == '0' || inodo.i_type == '1') && inodo.i_s >= 0;
}

bool reunirBloques(
    std::fstream& disco,
    const MutableFilesystem& estado,
    const Inode& inodo,
    std::set<int>& bloques,
    std::vector<int>& datos
) {
    const auto recorrer = [&](auto&& self, int indice, int niveles) -> bool {
        if (indice == -1) {
            return true;
        }
        if (!validBlockIndex(estado.superblock, indice)
            || estado.blockBitmap[static_cast<std::size_t>(indice)] != '1'
            || !bloques.insert(indice).second) {
            return false;
        }
        if (niveles == 0) {
            datos.push_back(indice);
            return true;
        }
        const auto apuntadores = readPointerBlock(disco, estado.superblock, indice);
        if (!apuntadores) {
            return false;
        }
        for (int hijo : apuntadores->b_pointers) {
            if (!self(self, hijo, niveles - 1)) {
                return false;
            }
        }
        return true;
    };
    for (int indice = 0; indice < 15; ++indice) {
        if (!recorrer(recorrer, inodo.i_block[indice], indice < 12 ? 0 : indice - 11)) {
            return false;
        }
    }
    if (inodo.i_type == '1') {
        const auto requeridos = (static_cast<std::size_t>(inodo.i_s) + sizeof(FileBlock) - 1)
            / sizeof(FileBlock);
        return requeridos == datos.size();
    }
    return !datos.empty();
}

bool leerEntradasCarpeta(
    std::fstream& disco,
    const MutableFilesystem& estado,
    const std::vector<int>& datos,
    std::vector<EntradaCarpeta>& entradas
) {
    std::set<std::string> nombres;
    for (int indice : datos) {
        FolderBlock carpeta{};
        if (!readObject(disco, blockPosition(estado.superblock, indice), carpeta)) {
            return false;
        }
        for (int posicion = 0; posicion < 4; ++posicion) {
            const auto& entrada = carpeta.b_content[posicion];
            if (entrada.b_inodo == -1) {
                continue;
            }
            const std::string nombre = fixedString(entrada.b_name, sizeof(entrada.b_name));
            if (entrada.b_inodo < 0 || entrada.b_inodo >= estado.superblock.s_inodes_count
                || estado.inodeBitmap[static_cast<std::size_t>(entrada.b_inodo)] != '1'
                || nombre.empty() || nombre.find('/') != std::string::npos
                || !nombres.insert(nombre).second) {
                return false;
            }
            entradas.push_back({indice, posicion, entrada});
        }
    }
    return true;
}

std::vector<std::string_view> caracteres(const std::string& valor) {
    std::vector<std::string_view> resultado;
    for (std::size_t inicio = 0; inicio < valor.size();) {
        const auto primero = static_cast<unsigned char>(valor[inicio]);
        std::size_t longitud = primero >= 0xC2 && primero <= 0xDF ? 2
            : primero >= 0xE0 && primero <= 0xEF ? 3
            : primero >= 0xF0 && primero <= 0xF4 ? 4 : 1;
        bool valido = inicio + longitud <= valor.size();
        for (std::size_t indice = 1; valido && indice < longitud; ++indice) {
            const auto siguiente = static_cast<unsigned char>(valor[inicio + indice]);
            valido = (siguiente & 0xC0) == 0x80;
        }
        if (!valido) {
            longitud = 1;
        }
        resultado.emplace_back(valor.data() + inicio, longitud);
        inicio += longitud;
    }
    return resultado;
}

bool coincideNombre(const std::string& nombre, const std::string& patron) {
    const auto letras = caracteres(nombre);
    const auto simbolos = caracteres(patron);
    if (simbolos.size() > letras.size()) {
        return false;
    }
    std::vector<bool> anterior(letras.size() + 1, false);
    anterior[0] = true;
    for (const auto simbolo : simbolos) {
        std::vector<bool> actual(letras.size() + 1, false);
        for (std::size_t indice = 1; indice <= letras.size(); ++indice) {
            actual[indice] = simbolo == "*" ? anterior[indice - 1] || actual[indice - 1]
                : anterior[indice - 1] && (simbolo == "?" || simbolo == letras[indice - 1]);
        }
        anterior.swap(actual);
    }
    return anterior.back();
}

bool rutaConsultaValida(const std::string& ruta) {
    if (ruta.empty() || ruta.front() != '/' || ruta.find('\0') != std::string::npos) {
        return false;
    }
    const auto componentes = splitPath(ruta);
    return std::all_of(componentes.begin(), componentes.end(), validPathComponent);
}

bool rutaEntradaValida(const std::string& ruta) {
    if (ruta.empty() || ruta.front() != '/' || ruta.find('\0') != std::string::npos) {
        return false;
    }
    const auto componentes = splitPath(ruta);
    return !componentes.empty() && std::all_of(
        componentes.begin(), componentes.end(), validPathComponent
    );
}

bool localizarEntrada(
    std::fstream& disco,
    const MutableFilesystem& estado,
    const std::string& ruta,
    EntradaEncontrada& encontrada,
    std::string& error
) {
    const auto componentes = splitPath(ruta);
    int actualIndex = 0;
    for (std::size_t nivel = 0; nivel < componentes.size(); ++nivel) {
        Inode actual{};
        std::set<int> bloques;
        std::vector<int> datos;
        std::vector<EntradaCarpeta> entradas;
        if (!leerInodoAsignado(disco, estado, actualIndex, actual) || actual.i_type != '0'
            || !reunirBloques(disco, estado, actual, bloques, datos)
            || !leerEntradasCarpeta(disco, estado, datos, entradas)) {
            error = "la ruta contiene una carpeta inválida";
            return false;
        }
        const auto entrada = std::find_if(entradas.begin(), entradas.end(), [&](const auto& valor) {
            return fixedString(valor.contenido.b_name, sizeof(valor.contenido.b_name)) == componentes[nivel];
        });
        if (entrada == entradas.end()) {
            error = "la ruta indicada no existe";
            return false;
        }
        Inode objeto{};
        if (entrada->contenido.b_inodo == 0
            || !leerInodoAsignado(disco, estado, entrada->contenido.b_inodo, objeto)) {
            error = "la ruta contiene un inodo inválido o una referencia a la raíz";
            return false;
        }
        if (nivel + 1 == componentes.size()) {
            if (ruta.back() == '/' && objeto.i_type != '0') {
                error = "la ruta termina en / pero no corresponde a una carpeta";
                return false;
            }
            encontrada = {actualIndex, actual, entrada->contenido.b_inodo, objeto,
                entrada->bloqueIndex, entrada->posicion};
            return true;
        }
        actualIndex = entrada->contenido.b_inodo;
    }
    error = "no se permite modificar la raíz";
    return false;
}

struct ContextoTraslado {
    MountedPartition particion;
    MutableFilesystem estado;
    std::fstream disco;
    EntradaEncontrada origen;
    int destinoIndex{};
    Inode destino{};
    std::string ruta;
    std::string rutaDestino;
    std::string nombre;
};

bool prepararTraslado(
    const FilesystemManager& gestor,
    const commands::Command& comando,
    const MountManager& montajes,
    const SessionInfo& sesion,
    ContextoTraslado& contexto,
    std::string& error
) {
    for (const auto& parametro : comando.parameters) {
        if (parametro.name != "path" && parametro.name != "destino") {
            error = "el parámetro -" + parametro.name + " no es reconocido";
            return false;
        }
        if (!parametro.value) {
            error = "el parámetro -" + parametro.name + " requiere un valor";
            return false;
        }
        (parametro.name == "path" ? contexto.ruta : contexto.rutaDestino) = *parametro.value;
    }
    if (!rutaEntradaValida(contexto.ruta)) {
        error = "-path debe ser una ruta absoluta distinta de la raíz, sin . ni ..";
        return false;
    }
    const auto componentesDestino = splitPath(contexto.rutaDestino);
    if (contexto.rutaDestino.empty() || contexto.rutaDestino.front() != '/'
        || contexto.rutaDestino.find('\0') != std::string::npos
        || !std::all_of(componentesDestino.begin(), componentesDestino.end(), validPathComponent)) {
        error = "-destino debe ser una ruta absoluta de una carpeta, sin . ni ..";
        return false;
    }
    const auto montada = montajes.findById(sesion.mountId);
    const auto superbloque = montada ? gestor.readSuperblock(*montada) : std::nullopt;
    if (!montada || !superbloque) {
        error = "la partición de la sesión no está montada o no contiene EXT2 o EXT3 válido";
        return false;
    }
    contexto.particion = *montada;
    contexto.disco.open(montada->path, std::ios::binary | std::ios::in | std::ios::out);
    if (!contexto.disco || !loadMutableFilesystem(contexto.disco, *superbloque, contexto.estado)
        || !localizarEntrada(contexto.disco, contexto.estado, contexto.ruta, contexto.origen, error)) {
        if (error.empty()) {
            error = "no fue posible leer el disco o sus bitmaps";
        }
        return false;
    }
    contexto.nombre = splitPath(contexto.ruta).back();
    if (componentesDestino.empty()) {
        if (!leerInodoAsignado(contexto.disco, contexto.estado, 0, contexto.destino)) {
            error = "la carpeta raíz es inválida";
            return false;
        }
    } else {
        EntradaEncontrada destino;
        if (!localizarEntrada(contexto.disco, contexto.estado, contexto.rutaDestino, destino, error)) {
            return false;
        }
        contexto.destinoIndex = destino.objetoIndex;
        contexto.destino = destino.objeto;
    }
    if (contexto.destino.i_type != '0' || !canWrite(contexto.destino, sesion)) {
        error = "el destino no es una carpeta o no tiene permiso de escritura sobre ella";
        return false;
    }
    std::set<int> bloques;
    std::vector<int> datos;
    std::vector<EntradaCarpeta> entradas;
    if (!reunirBloques(contexto.disco, contexto.estado, contexto.destino, bloques, datos)
        || !leerEntradasCarpeta(contexto.disco, contexto.estado, datos, entradas)) {
        error = "la carpeta de destino es inválida";
        return false;
    }
    if (std::any_of(entradas.begin(), entradas.end(), [&](const auto& entrada) {
        return fixedString(entrada.contenido.b_name, sizeof(entrada.contenido.b_name)) == contexto.nombre;
    })) {
        error = "el destino ya contiene un elemento con el mismo nombre";
        return false;
    }
    if (contexto.origen.objeto.i_type == '0') {
        int actual = contexto.destinoIndex;
        std::set<int> visitados;
        while (actual != 0) {
            if (actual == contexto.origen.objetoIndex) {
                error = "no se puede copiar o mover una carpeta dentro de sí misma";
                return false;
            }
            Inode carpeta{};
            bloques.clear();
            datos.clear();
            entradas.clear();
            if (!visitados.insert(actual).second
                || !leerInodoAsignado(contexto.disco, contexto.estado, actual, carpeta)
                || carpeta.i_type != '0'
                || !reunirBloques(contexto.disco, contexto.estado, carpeta, bloques, datos)
                || !leerEntradasCarpeta(contexto.disco, contexto.estado, datos, entradas)) {
                error = "la jerarquía del destino es inválida";
                return false;
            }
            const auto padre = std::find_if(entradas.begin(), entradas.end(), [](const auto& entrada) {
                return fixedString(entrada.contenido.b_name, sizeof(entrada.contenido.b_name)) == "..";
            });
            if (padre == entradas.end()) {
                error = "la carpeta de destino no tiene referencia a su padre";
                return false;
            }
            actual = padre->contenido.b_inodo;
        }
    }
    return true;
}

bool prepararEliminacion(
    std::fstream& disco,
    const MutableFilesystem& estado,
    const EntradaEncontrada& encontrada,
    const SessionInfo& sesion,
    std::set<int>& inodos,
    std::set<int>& bloques,
    std::string& error
) {
    std::vector<int> pendientes{encontrada.objetoIndex};
    while (!pendientes.empty()) {
        const int indice = pendientes.back();
        pendientes.pop_back();
        Inode inodo{};
        std::set<int> propios;
        std::vector<int> datos;
        if (indice == 0 || !inodos.insert(indice).second
            || !leerInodoAsignado(disco, estado, indice, inodo)
            || !reunirBloques(disco, estado, inodo, propios, datos)) {
            error = "se encontraron inodos, apuntadores o referencias inválidas";
            return false;
        }
        if (!canWrite(inodo, sesion)) {
            error = "no tiene permiso de escritura sobre todos los elementos; no se eliminó nada";
            return false;
        }
        for (int bloque : propios) {
            if (!bloques.insert(bloque).second) {
                error = "se encontraron bloques compartidos entre elementos";
                return false;
            }
        }
        if (inodo.i_type == '0') {
            std::vector<EntradaCarpeta> entradas;
            if (!leerEntradasCarpeta(disco, estado, datos, entradas)) {
                error = "se encontró una carpeta inválida";
                return false;
            }
            for (const auto& entrada : entradas) {
                const auto nombre = fixedString(entrada.contenido.b_name, sizeof(entrada.contenido.b_name));
                if (nombre != "." && nombre != "..") {
                    pendientes.push_back(entrada.contenido.b_inodo);
                }
            }
        }
    }

    for (int indice = 0; indice < estado.superblock.s_inodes_count; ++indice) {
        if (estado.inodeBitmap[static_cast<std::size_t>(indice)] != '1' || inodos.count(indice)) {
            continue;
        }
        Inode inodo{};
        std::set<int> propios;
        std::vector<int> datos;
        if (!leerInodoAsignado(disco, estado, indice, inodo)
            || !reunirBloques(disco, estado, inodo, propios, datos)) {
            error = "se encontró una estructura inválida fuera del árbol indicado";
            return false;
        }
        for (int bloque : propios) {
            if (bloques.count(bloque)) {
                error = "un bloque del árbol está referenciado desde otro elemento";
                return false;
            }
        }
        if (inodo.i_type != '0') {
            continue;
        }
        std::vector<EntradaCarpeta> entradas;
        if (!leerEntradasCarpeta(disco, estado, datos, entradas)) {
            error = "se encontró una carpeta inválida fuera del árbol indicado";
            return false;
        }
        for (const auto& entrada : entradas) {
            const bool origen = indice == encontrada.padreIndex
                && entrada.bloqueIndex == encontrada.bloqueIndex
                && entrada.posicion == encontrada.posicion;
            if (inodos.count(entrada.contenido.b_inodo) && !origen) {
                error = "un elemento del árbol tiene referencias externas";
                return false;
            }
        }
    }
    return true;
}

}

FilesystemResult FilesystemManager::executeCopy(
    const commands::Command& command,
    const MountManager& mountManager,
    const SessionInfo& session
) const {
    const auto error = [](const std::string& mensaje) {
        return FilesystemResult{false, "COPY: " + mensaje};
    };
    if (command.name != "copy") {
        return error("el comando recibido no es válido");
    }
    ContextoTraslado contexto;
    std::string mensaje;
    if (!prepararTraslado(*this, command, mountManager, session, contexto, mensaje)) {
        return error(mensaje);
    }
    if (!canRead(contexto.origen.objeto, session)) {
        return error("no tiene permiso de lectura sobre el origen");
    }
    struct NodoCopia {
        int indice;
        int padre;
        std::string nombre;
        std::string ruta;
        Inode inodo{};
    };
    std::string raiz = contexto.ruta;
    while (raiz.back() == '/') {
        raiz.pop_back();
    }
    std::vector<NodoCopia> pendientes{{contexto.origen.objetoIndex, -1, contexto.nombre, raiz, {}}};
    std::vector<NodoCopia> plan;
    std::set<int> visitados;
    int omitidos = 0;
    while (!pendientes.empty()) {
        auto nodo = std::move(pendientes.back());
        pendientes.pop_back();
        if (!visitados.insert(nodo.indice).second
            || !leerInodoAsignado(contexto.disco, contexto.estado, nodo.indice, nodo.inodo)) {
            return error("el origen contiene referencias repetidas o inodos inválidos");
        }
        if (!canRead(nodo.inodo, session)) {
            ++omitidos;
            continue;
        }
        if (nodo.indice == contexto.destinoIndex) {
            return error("el destino forma parte del árbol de origen");
        }
        std::set<int> bloques;
        std::vector<int> datos;
        if (!reunirBloques(contexto.disco, contexto.estado, nodo.inodo, bloques, datos)) {
            return error("el origen contiene apuntadores inválidos");
        }
        const int padrePlan = static_cast<int>(plan.size());
        plan.push_back(nodo);
        if (nodo.inodo.i_type == '0') {
            std::vector<EntradaCarpeta> entradas;
            if (!leerEntradasCarpeta(contexto.disco, contexto.estado, datos, entradas)) {
                return error("el origen contiene una carpeta inválida");
            }
            for (auto entrada = entradas.rbegin(); entrada != entradas.rend(); ++entrada) {
                const auto nombre = fixedString(entrada->contenido.b_name, sizeof(entrada->contenido.b_name));
                if (nombre != "." && nombre != "..") {
                    pendientes.push_back({entrada->contenido.b_inodo, padrePlan, nombre,
                        nodo.ruta + "/" + nombre, {}});
                }
            }
        }
    }
    if (plan.size() > static_cast<std::size_t>(contexto.estado.superblock.s_free_inodes_count)) {
        return error("no hay suficientes inodos libres para la copia");
    }

    TransaccionDisco transaccion(contexto.disco);
    std::vector<int> creados;
    for (const auto& nodo : plan) {
        const int padreIndex = nodo.padre < 0 ? contexto.destinoIndex : creados[nodo.padre];
        Inode padre{};
        if (!leerInodoAsignado(contexto.disco, contexto.estado, padreIndex, padre)) {
            return error("no fue posible leer la carpeta padre de la copia");
        }
        int nuevoIndex = -1;
        if (nodo.inodo.i_type == '0') {
            const auto nuevo = createDirectory(contexto.disco, contexto.estado, padreIndex,
                padre, nodo.nombre, session);
            if (nuevo) {
                nuevoIndex = *nuevo;
            }
        } else {
            const auto archivo = readFile(contexto.particion, nodo.ruta);
            if (!archivo.success) {
                return error("no fue posible leer el contenido del origen: " + archivo.message);
            }
            const auto libre = std::find(contexto.estado.inodeBitmap.begin(),
                contexto.estado.inodeBitmap.end(), '0');
            if (libre != contexto.estado.inodeBitmap.end()) {
                nuevoIndex = static_cast<int>(std::distance(contexto.estado.inodeBitmap.begin(), libre));
                if (!createFile(contexto.disco, contexto.estado, padreIndex, padre,
                    nodo.nombre, archivo.content, session)) {
                    nuevoIndex = -1;
                }
            }
        }
        Inode nuevo{};
        if (nuevoIndex < 0 || !readInode(contexto.disco, contexto.estado.superblock, nuevoIndex, nuevo)) {
            return error("no hay espacio suficiente o no fue posible crear la copia");
        }
        std::copy(std::begin(nodo.inodo.i_perm), std::end(nodo.inodo.i_perm), std::begin(nuevo.i_perm));
        if (!writeInode(contexto.disco, contexto.estado.superblock, nuevoIndex, nuevo)) {
            return error("no fue posible guardar los permisos de la copia");
        }
        creados.push_back(nuevoIndex);
    }
    if (!saveMutableFilesystem(contexto.disco, contexto.particion, contexto.estado)
        || !transaccion.confirmar()) {
        return error("no fue posible finalizar la copia y actualizar sus metadatos");
    }
    return {true, "COPY: " + contexto.ruta + " copiado correctamente en " + contexto.rutaDestino
        + (omitidos > 0 ? "; " + std::to_string(omitidos)
            + " elementos omitidos por falta de permiso de lectura" : "")};
}

FilesystemResult FilesystemManager::executeMove(
    const commands::Command& command,
    const MountManager& mountManager,
    const SessionInfo& session
) const {
    const auto error = [](const std::string& mensaje) {
        return FilesystemResult{false, "MOVE: " + mensaje};
    };
    if (command.name != "move") {
        return error("el comando recibido no es válido");
    }
    ContextoTraslado contexto;
    std::string mensaje;
    if (!prepararTraslado(*this, command, mountManager, session, contexto, mensaje)) {
        return error(mensaje);
    }
    if (!canWrite(contexto.origen.objeto, session)) {
        return error("no tiene permiso de escritura sobre el origen");
    }
    std::set<int> bloques;
    std::vector<int> datos;
    std::vector<EntradaCarpeta> entradas;
    if (!reunirBloques(contexto.disco, contexto.estado, contexto.origen.objeto, bloques, datos)) {
        return error("el origen contiene apuntadores inválidos");
    }
    std::optional<EntradaCarpeta> referenciaPadre;
    if (contexto.origen.objeto.i_type == '0') {
        if (!leerEntradasCarpeta(contexto.disco, contexto.estado, datos, entradas)) {
            return error("la carpeta de origen es inválida");
        }
        for (const auto& entrada : entradas) {
            if (fixedString(entrada.contenido.b_name, sizeof(entrada.contenido.b_name)) == "..") {
                referenciaPadre = entrada;
            }
        }
        if (!referenciaPadre || referenciaPadre->contenido.b_inodo != contexto.origen.padreIndex) {
            return error("la carpeta de origen no tiene una referencia válida a su padre");
        }
    }
    TransaccionDisco transaccion(contexto.disco);
    if (!addDirectoryEntry(contexto.disco, contexto.estado, contexto.destinoIndex,
        contexto.destino, contexto.nombre, contexto.origen.objetoIndex)) {
        return error("no hay espacio suficiente o no fue posible actualizar el destino");
    }
    FolderBlock origen{};
    if (!readObject(contexto.disco,
        blockPosition(contexto.estado.superblock, contexto.origen.bloqueIndex), origen)) {
        return error("no fue posible leer la entrada de origen");
    }
    origen.b_content[contexto.origen.posicion] = Content{};
    origen.b_content[contexto.origen.posicion].b_inodo = -1;
    contexto.origen.padre.i_mtime = std::time(nullptr);
    if (!writeObject(contexto.disco,
            blockPosition(contexto.estado.superblock, contexto.origen.bloqueIndex), origen)
        || !writeInode(contexto.disco, contexto.estado.superblock,
            contexto.origen.padreIndex, contexto.origen.padre)) {
        return error("no fue posible retirar la referencia de origen");
    }
    if (referenciaPadre) {
        FolderBlock carpeta{};
        const auto posicion = blockPosition(contexto.estado.superblock, referenciaPadre->bloqueIndex);
        if (!readObject(contexto.disco, posicion, carpeta)) {
            return error("no fue posible leer la referencia al padre anterior");
        }
        carpeta.b_content[referenciaPadre->posicion].b_inodo = contexto.destinoIndex;
        if (!writeObject(contexto.disco, posicion, carpeta)) {
            return error("no fue posible actualizar el padre de la carpeta movida");
        }
    }
    if (!saveMutableFilesystem(contexto.disco, contexto.particion, contexto.estado)
        || !transaccion.confirmar()) {
        return error("no fue posible finalizar el movimiento y actualizar sus metadatos");
    }
    return {true, "MOVE: " + contexto.ruta + " movido correctamente a " + contexto.rutaDestino};
}

FilesystemResult FilesystemManager::executeRemove(
    const commands::Command& command,
    const MountManager& mountManager,
    const SessionInfo& session
) const {
    const auto error = [](const std::string& mensaje) {
        return FilesystemResult{false, "REMOVE: " + mensaje};
    };
    if (command.name != "remove") {
        return error("el comando recibido no es válido");
    }
    std::string ruta;
    for (const auto& parametro : command.parameters) {
        if (parametro.name != "path") {
            return error("el parámetro -" + parametro.name + " no es reconocido");
        }
        if (!parametro.value) {
            return error("el parámetro -path requiere un valor");
        }
        ruta = *parametro.value;
    }
    if (!rutaEntradaValida(ruta)) {
        return error("-path debe ser una ruta absoluta distinta de la raíz, sin . ni .."
            " y con nombres de hasta 12 bytes");
    }
    const auto montada = mountManager.findById(session.mountId);
    if (!montada) {
        return error("la partición de la sesión ya no está montada");
    }
    const auto superbloque = readSuperblock(*montada);
    if (!superbloque) {
        return error("la partición no contiene EXT2 o EXT3 válido");
    }
    std::fstream disco(montada->path, std::ios::binary | std::ios::in | std::ios::out);
    MutableFilesystem estado;
    if (!disco || !loadMutableFilesystem(disco, *superbloque, estado)) {
        return error("no fue posible leer el disco o sus bitmaps");
    }
    EntradaEncontrada encontrada;
    std::string mensaje;
    if (!localizarEntrada(disco, estado, ruta, encontrada, mensaje)) {
        return error(mensaje);
    }
    std::set<int> inodos;
    std::set<int> bloques;
    if (!prepararEliminacion(disco, estado, encontrada, session, inodos, bloques, mensaje)) {
        return error(mensaje);
    }
    FolderBlock carpetaPadre{};
    if (!readObject(disco, blockPosition(*superbloque, encontrada.bloqueIndex), carpetaPadre)) {
        return error("no fue posible leer la entrada de la carpeta padre");
    }
    carpetaPadre.b_content[encontrada.posicion] = Content{};
    carpetaPadre.b_content[encontrada.posicion].b_inodo = -1;
    encontrada.padre.i_mtime = std::time(nullptr);
    const Inode inodoVacio = emptyInode();
    const FileBlock bloqueVacio{};
    for (int indice : inodos) {
        if (!writeInode(disco, *superbloque, indice, inodoVacio)) {
            return error("no fue posible limpiar los inodos del árbol");
        }
        estado.inodeBitmap[static_cast<std::size_t>(indice)] = '0';
    }
    for (int indice : bloques) {
        if (!writeObject(disco, blockPosition(*superbloque, indice), bloqueVacio)) {
            return error("no fue posible limpiar los bloques del árbol");
        }
        estado.blockBitmap[static_cast<std::size_t>(indice)] = '0';
    }
    if (!writeObject(disco, blockPosition(*superbloque, encontrada.bloqueIndex), carpetaPadre)
        || !writeInode(disco, *superbloque, encontrada.padreIndex, encontrada.padre)
        || !saveMutableFilesystem(disco, *montada, estado)) {
        return error("no fue posible finalizar la eliminación y actualizar sus metadatos");
    }
    return {true, "REMOVE: " + ruta + " y su contenido eliminados correctamente"};
}

FilesystemResult FilesystemManager::executeRename(
    const commands::Command& command,
    const MountManager& mountManager,
    const SessionInfo& session
) const {
    const auto error = [](const std::string& mensaje) {
        return FilesystemResult{false, "RENAME: " + mensaje};
    };
    if (command.name != "rename") {
        return error("el comando recibido no es válido");
    }
    std::string ruta;
    std::string nombre;
    for (const auto& parametro : command.parameters) {
        if (parametro.name != "path" && parametro.name != "name") {
            return error("el parámetro -" + parametro.name + " no es reconocido");
        }
        if (!parametro.value) {
            return error("el parámetro -" + parametro.name + " requiere un valor");
        }
        if (parametro.name == "path") {
            ruta = *parametro.value;
        } else {
            nombre = *parametro.value;
        }
    }
    if (!rutaEntradaValida(ruta)) {
        return error("-path debe ser una ruta absoluta distinta de la raíz, sin . ni .."
            " y con nombres de hasta 12 bytes");
    }
    if (!validPathComponent(nombre) || nombre.find('/') != std::string::npos
        || nombre.find('\0') != std::string::npos) {
        return error("-name debe ser un nombre de entre 1 y 12 bytes, sin / y distinto de . y ..");
    }
    const auto montada = mountManager.findById(session.mountId);
    if (!montada) {
        return error("la partición de la sesión ya no está montada");
    }
    const auto superbloque = readSuperblock(*montada);
    if (!superbloque) {
        return error("la partición no contiene EXT2 o EXT3 válido");
    }
    std::fstream disco(montada->path, std::ios::binary | std::ios::in | std::ios::out);
    MutableFilesystem estado;
    if (!disco || !loadMutableFilesystem(disco, *superbloque, estado)) {
        return error("no fue posible leer el disco o sus bitmaps");
    }
    EntradaEncontrada encontrada;
    std::string mensaje;
    if (!localizarEntrada(disco, estado, ruta, encontrada, mensaje)) {
        return error(mensaje);
    }
    if (!canWrite(encontrada.objeto, session)) {
        return error("no tiene permiso de escritura sobre el archivo o carpeta");
    }
    std::set<int> bloques;
    std::vector<int> datos;
    std::vector<EntradaCarpeta> entradas;
    if (!reunirBloques(disco, estado, encontrada.padre, bloques, datos)
        || !leerEntradasCarpeta(disco, estado, datos, entradas)) {
        return error("la carpeta padre es inválida");
    }
    if (std::any_of(entradas.begin(), entradas.end(), [&](const auto& entrada) {
        return fixedString(entrada.contenido.b_name, sizeof(entrada.contenido.b_name)) == nombre;
    })) {
        return error("el nombre de destino ya existe en la carpeta padre");
    }
    FolderBlock carpeta{};
    if (!readObject(disco, blockPosition(*superbloque, encontrada.bloqueIndex), carpeta)) {
        return error("no fue posible leer la entrada de la carpeta padre");
    }
    setName(carpeta.b_content[encontrada.posicion].b_name, sizeof(Content::b_name), nombre);
    encontrada.padre.i_mtime = std::time(nullptr);
    encontrada.objeto.i_mtime = encontrada.padre.i_mtime;
    if (!writeObject(disco, blockPosition(*superbloque, encontrada.bloqueIndex), carpeta)
        || !writeInode(disco, *superbloque, encontrada.padreIndex, encontrada.padre)
        || !writeInode(disco, *superbloque, encontrada.objetoIndex, encontrada.objeto)) {
        return error("no fue posible actualizar el nombre y sus metadatos");
    }
    disco.flush();
    if (!disco.good()) {
        return error("no fue posible finalizar el cambio de nombre");
    }
    return {true, "RENAME: " + ruta + " renombrado correctamente como " + nombre};
}

FilesystemResult FilesystemManager::executeFind(
    const commands::Command& command,
    const MountManager& mountManager,
    const SessionInfo& session
) const {
    const auto error = [](const std::string& mensaje) {
        return FilesystemResult{false, "FIND: " + mensaje};
    };
    if (command.name != "find") {
        return error("el comando recibido no es válido");
    }
    std::string ruta;
    std::string patron;
    for (const auto& parametro : command.parameters) {
        if (parametro.name != "path" && parametro.name != "name") {
            return error("el parámetro -" + parametro.name + " no es reconocido");
        }
        if (!parametro.value) {
            return error("el parámetro -" + parametro.name + " requiere un valor");
        }
        (parametro.name == "path" ? ruta : patron) = *parametro.value;
    }
    if (!rutaConsultaValida(ruta)) {
        return error("-path debe ser una ruta absoluta, sin . ni .. y con nombres de hasta 12 bytes");
    }
    if (patron.empty() || patron.find_first_of("/\r\n") != std::string::npos
        || patron.find('\0') != std::string::npos) {
        return error("-name requiere un nombre o patrón no vacío y sin /");
    }
    const auto montada = mountManager.findById(session.mountId);
    if (!montada) {
        return error("la partición de la sesión ya no está montada");
    }
    const auto superbloque = readSuperblock(*montada);
    if (!superbloque) {
        return error("la partición no contiene EXT2 o EXT3 válido");
    }
    std::fstream disco(montada->path, std::ios::binary | std::ios::in | std::ios::out);
    MutableFilesystem estado;
    if (!disco || !loadMutableFilesystem(disco, *superbloque, estado)) {
        return error("no fue posible leer el disco o sus bitmaps");
    }
    int inicio = 0;
    Inode carpeta{};
    const auto componentes = splitPath(ruta);
    std::string rutaInicial = "/";
    if (componentes.empty()) {
        if (!leerInodoAsignado(disco, estado, inicio, carpeta)) {
            return error("el inodo raíz es inválido");
        }
    } else {
        EntradaEncontrada encontrada;
        std::string mensaje;
        if (!localizarEntrada(disco, estado, ruta, encontrada, mensaje)) {
            return error(mensaje);
        }
        inicio = encontrada.objetoIndex;
        carpeta = encontrada.objeto;
        rutaInicial.clear();
        for (const auto& componente : componentes) {
            rutaInicial += '/' + componente;
        }
    }
    if (carpeta.i_type != '0') {
        return error("-path debe corresponder a una carpeta");
    }
    if (!canRead(carpeta, session)) {
        return error("no tiene permiso de lectura en la carpeta inicial");
    }
    struct Nodo {
        int indice;
        std::size_t padre;
        std::size_t nivel;
        std::string nombre;
        bool visible;
    };
    std::vector<Nodo> arbol;
    std::vector<Nodo> pendientes{{inicio, 0, 0, rutaInicial, false}};
    std::set<int> visitados;
    std::size_t coincidencias = 0;
    while (!pendientes.empty()) {
        Nodo nodo = std::move(pendientes.back());
        pendientes.pop_back();
        Inode inodo{};
        if (!visitados.insert(nodo.indice).second
            || !leerInodoAsignado(disco, estado, nodo.indice, inodo)) {
            return error("el árbol contiene un inodo inválido, repetido o un ciclo");
        }
        if (!canRead(inodo, session)) {
            continue;
        }
        std::set<int> bloques;
        std::vector<int> datos;
        if (!reunirBloques(disco, estado, inodo, bloques, datos)) {
            return error("el árbol contiene bloques inválidos");
        }
        nodo.visible = nodo.nivel > 0 && coincideNombre(nodo.nombre, patron);
        coincidencias += nodo.visible ? 1 : 0;
        const std::size_t padre = arbol.size();
        arbol.push_back(std::move(nodo));
        if (inodo.i_type == '0') {
            std::vector<EntradaCarpeta> entradas;
            if (!leerEntradasCarpeta(disco, estado, datos, entradas)) {
                return error("el árbol contiene entradas de carpeta inválidas");
            }
            for (auto entrada = entradas.rbegin(); entrada != entradas.rend(); ++entrada) {
                const auto nombre = fixedString(entrada->contenido.b_name, sizeof(Content::b_name));
                if (nombre != "." && nombre != "..") {
                    pendientes.push_back({entrada->contenido.b_inodo, padre,
                        arbol[padre].nivel + 1, nombre, false});
                }
            }
        }
    }
    for (std::size_t indice = arbol.size(); indice > 1; --indice) {
        if (arbol[indice - 1].visible) {
            arbol[arbol[indice - 1].padre].visible = true;
        }
    }
    std::ostringstream salida;
    salida << "FIND: " << coincidencias << " coincidencias\n" << rutaInicial;
    for (std::size_t indice = 1; indice < arbol.size(); ++indice) {
        if (arbol[indice].visible) {
            salida << '\n' << std::string(arbol[indice].nivel * 2, ' ')
                << "|_ " << arbol[indice].nombre;
        }
    }
    return {true, salida.str()};
}

FilesystemResult FilesystemManager::executeChown(
    const commands::Command& command,
    const MountManager& mountManager,
    const SessionInfo& session,
    int nuevoUid
) const {
    const auto error = [](const std::string& mensaje) {
        return FilesystemResult{false, "CHOWN: " + mensaje};
    };
    if (command.name != "chown") {
        return error("el comando recibido no es válido");
    }
    std::string ruta;
    std::string usuario;
    bool recursivo = false;
    for (const auto& parametro : command.parameters) {
        if (parametro.name == "r") {
            if (parametro.value) {
                return error("el parámetro -r no recibe un valor");
            }
            recursivo = true;
        } else if (parametro.name == "path" || parametro.name == "usuario") {
            if (!parametro.value) {
                return error("el parámetro -" + parametro.name + " requiere un valor");
            }
            (parametro.name == "path" ? ruta : usuario) = *parametro.value;
        } else {
            return error("el parámetro -" + parametro.name + " no es reconocido");
        }
    }
    if (!rutaConsultaValida(ruta)) {
        return error("-path debe ser una ruta absoluta, sin . ni .. y con nombres de hasta 12 bytes");
    }
    if (usuario.empty() || nuevoUid <= 0) {
        return error("-usuario debe indicar un propietario existente");
    }
    const auto montada = mountManager.findById(session.mountId);
    if (!montada) {
        return error("la partición de la sesión ya no está montada");
    }
    const auto superbloque = readSuperblock(*montada);
    if (!superbloque) {
        return error("la partición no contiene EXT2 o EXT3 válido");
    }
    std::fstream disco(montada->path, std::ios::binary | std::ios::in | std::ios::out);
    MutableFilesystem estado;
    if (!disco || !loadMutableFilesystem(disco, *superbloque, estado)) {
        return error("no fue posible leer el disco o sus bitmaps");
    }
    int inicio = 0;
    if (!splitPath(ruta).empty()) {
        EntradaEncontrada encontrada;
        std::string mensaje;
        if (!localizarEntrada(disco, estado, ruta, encontrada, mensaje)) {
            return error(mensaje);
        }
        inicio = encontrada.objetoIndex;
    }
    std::vector<int> pendientes{inicio};
    std::set<int> visitados;
    std::vector<std::pair<int, Inode>> objetos;
    while (!pendientes.empty()) {
        const int indice = pendientes.back();
        pendientes.pop_back();
        Inode inodo{};
        if (!visitados.insert(indice).second || !leerInodoAsignado(disco, estado, indice, inodo)) {
            return error("el árbol contiene un inodo inválido, repetido o un ciclo");
        }
        if (session.user != "root" && session.uid != inodo.i_uid) {
            return error("solo root o el propietario puede cambiar el propietario;"
                " no se realizó ningún cambio");
        }
        std::set<int> bloques;
        std::vector<int> datos;
        if (!reunirBloques(disco, estado, inodo, bloques, datos)) {
            return error("el árbol contiene bloques inválidos");
        }
        objetos.emplace_back(indice, inodo);
        if (recursivo && inodo.i_type == '0') {
            std::vector<EntradaCarpeta> entradas;
            if (!leerEntradasCarpeta(disco, estado, datos, entradas)) {
                return error("el árbol contiene entradas de carpeta inválidas");
            }
            for (const auto& entrada : entradas) {
                const auto nombre = fixedString(entrada.contenido.b_name, sizeof(Content::b_name));
                if (nombre != "." && nombre != "..") {
                    pendientes.push_back(entrada.contenido.b_inodo);
                }
            }
        }
    }
    TransaccionDisco transaccion(disco);
    std::size_t cambiados = 0;
    const auto fecha = std::time(nullptr);
    for (auto& objeto : objetos) {
        if (objeto.second.i_uid == nuevoUid) {
            continue;
        }
        objeto.second.i_uid = nuevoUid;
        objeto.second.i_mtime = fecha;
        if (!writeInode(disco, *superbloque, objeto.first, objeto.second)) {
            return error("no fue posible actualizar los propietarios");
        }
        ++cambiados;
    }
    if (!transaccion.confirmar()) {
        return error("no fue posible finalizar el cambio de propietario");
    }
    return {true, "CHOWN: propietario actualizado a " + usuario + " en "
        + std::to_string(cambiados) + " archivos o carpetas"};
}

ResultadoExplorador FilesystemManager::explorar(const MountedPartition& particion,
    const SessionInfo& sesion, const std::string& ruta) const {
    const auto error = [](ErrorExplorador tipo, const std::string& mensaje) {
        ResultadoExplorador resultado;
        resultado.error = tipo;
        resultado.message = "EXPLORER: " + mensaje;
        return resultado;
    };
    if (commands::lower(particion.id) != commands::lower(sesion.mountId)) {
        return error(ErrorExplorador::Prohibido, "debe iniciar sesión en la partición que desea explorar");
    }
    if (!rutaConsultaValida(ruta)) {
        return error(ErrorExplorador::Invalido, "la ruta debe ser absoluta, sin . ni .. y con nombres de hasta 12 bytes");
    }
    const auto sb = readSuperblock(particion);
    if (!sb) {
        return error(ErrorExplorador::Invalido, "la partición no contiene EXT2 o EXT3 válido");
    }
    std::fstream disco(particion.path, std::ios::binary | std::ios::in);
    MutableFilesystem estado;
    if (!disco || !loadMutableFilesystem(disco, *sb, estado)) {
        return error(ErrorExplorador::Invalido, "no fue posible leer los bitmaps; la partición puede haber sufrido LOSS");
    }
    int indice = 0;
    Inode inodo{};
    std::string normalizada = "/";
    std::string nombre = "/";
    std::set<int> antecesores;
    const auto inodoValido = [&](int valor, Inode& objeto) {
        return leerInodoAsignado(disco, estado, valor, objeto) && objeto.i_uid > 0 && objeto.i_gid > 0
            && static_cast<std::size_t>(objeto.i_s) <= maximumFileSize
            && std::all_of(std::begin(objeto.i_perm), std::end(objeto.i_perm), [](char permiso) {
                return permiso >= '0' && permiso <= '7';
            });
    };
    if (!inodoValido(indice, inodo) || inodo.i_type != '0') {
        return error(ErrorExplorador::Invalido, "el inodo raíz es inválido");
    }
    for (const auto& componente : splitPath(ruta)) {
        if (inodo.i_type != '0') {
            return error(ErrorExplorador::NoEncontrado, "la ruta atraviesa un archivo, no una carpeta");
        }
        if (!canRead(inodo, sesion)) {
            return error(ErrorExplorador::Prohibido, "no tiene permiso de lectura en una carpeta de la ruta");
        }
        antecesores.insert(indice);
        std::set<int> bloques;
        std::vector<int> datos;
        std::vector<EntradaCarpeta> entradas;
        if (!reunirBloques(disco, estado, inodo, bloques, datos)
            || !leerEntradasCarpeta(disco, estado, datos, entradas)) {
            return error(ErrorExplorador::Invalido, "la ruta contiene una carpeta dañada");
        }
        const auto entrada = std::find_if(entradas.begin(), entradas.end(), [&](const auto& valor) {
            return fixedString(valor.contenido.b_name, sizeof(Content::b_name)) == componente;
        });
        if (entrada == entradas.end()) {
            return error(ErrorExplorador::NoEncontrado, "la ruta indicada no existe");
        }
        indice = entrada->contenido.b_inodo;
        if (antecesores.count(indice) || !inodoValido(indice, inodo)) {
            return error(ErrorExplorador::Invalido, "la ruta contiene un inodo inválido o un ciclo");
        }
        nombre = componente;
        normalizada += (normalizada == "/" ? "" : "/") + componente;
    }
    if (ruta.back() == '/' && inodo.i_type != '0') {
        return error(ErrorExplorador::Invalido, "la ruta termina en / pero corresponde a un archivo");
    }
    if (!canRead(inodo, sesion)) {
        return error(ErrorExplorador::Prohibido, "no tiene permiso de lectura sobre este archivo o carpeta");
    }
    std::set<int> bloques;
    std::vector<int> datos;
    if (!reunirBloques(disco, estado, inodo, bloques, datos)) {
        return error(ErrorExplorador::Invalido, "el objeto contiene bloques inválidos");
    }
    ResultadoExplorador resultado;
    resultado.id = particion.id;
    resultado.tipoSistema = sb->s_filesystem_type;
    resultado.entrada = {nombre, normalizada, indice, inodo, true};
    if (inodo.i_type == '0') {
        std::vector<EntradaCarpeta> entradas;
        if (!leerEntradasCarpeta(disco, estado, datos, entradas)) {
            return error(ErrorExplorador::Invalido, "la carpeta contiene entradas inválidas");
        }
        std::set<int> hijos;
        for (const auto& entrada : entradas) {
            const auto nombreHijo = fixedString(entrada.contenido.b_name, sizeof(Content::b_name));
            if (nombreHijo == "." || nombreHijo == "..") {
                continue;
            }
            const int hijo = entrada.contenido.b_inodo;
            Inode objeto{};
            if (hijo == indice || antecesores.count(hijo) || !hijos.insert(hijo).second
                || !inodoValido(hijo, objeto)) {
                return error(ErrorExplorador::Invalido, "la carpeta contiene una referencia inválida o repetida");
            }
            const auto rutaHijo = normalizada + (normalizada == "/" ? "" : "/") + nombreHijo;
            resultado.entradas.push_back({nombreHijo, rutaHijo, hijo, objeto, canRead(objeto, sesion)});
        }
        std::sort(resultado.entradas.begin(), resultado.entradas.end(), [](const auto& izquierda, const auto& derecha) {
            if (izquierda.inodo.i_type != derecha.inodo.i_type) {
                return izquierda.inodo.i_type == '0';
            }
            return izquierda.nombre < derecha.nombre;
        });
    } else {
        if (static_cast<std::size_t>(inodo.i_s) > maximumFileSize) {
            return error(ErrorExplorador::Invalido, "el tamaño del archivo excede los apuntadores disponibles");
        }
        resultado.contenido.reserve(static_cast<std::size_t>(inodo.i_s));
        std::size_t restante = static_cast<std::size_t>(inodo.i_s);
        for (int bloque : datos) {
            FileBlock contenido{};
            if (!readObject(disco, blockPosition(*sb, bloque), contenido)) {
                return error(ErrorExplorador::Invalido, "no fue posible leer el contenido del archivo");
            }
            const auto cantidad = std::min(restante, sizeof(contenido.b_content));
            resultado.contenido.append(contenido.b_content, cantidad);
            restante -= cantidad;
        }
    }
    resultado.success = true;
    return resultado;
}

ResultadoPerdida FilesystemManager::executeLoss(
    const commands::Command& command,
    const MountManager& mountManager
) const {
    const auto error = [](const std::string& mensaje) {
        ResultadoPerdida resultado;
        resultado.message = "LOSS: " + mensaje;
        return resultado;
    };
    if (command.name != "loss") {
        return error("el comando recibido no es válido");
    }
    std::string id;
    for (const auto& parametro : command.parameters) {
        if (parametro.name != "id") {
            return error("el parámetro -" + parametro.name + " no es reconocido");
        }
        if (!parametro.value) {
            return error("el parámetro -id requiere un valor");
        }
        id = *parametro.value;
    }
    if (id.empty()) {
        return error("falta el parámetro obligatorio -id");
    }
    const auto montada = mountManager.findById(id);
    if (!montada) {
        return error("no existe una partición montada con el id indicado");
    }
    const auto superbloque = readSuperblock(*montada);
    if (!superbloque || superbloque->s_filesystem_type != 3) {
        return error("la simulación requiere una partición EXT3 con superbloque válido");
    }
    std::fstream disco(montada->path, std::ios::binary | std::ios::in | std::ios::out);
    MutableFilesystem estado;
    if (!disco || !loadMutableFilesystem(disco, *superbloque, estado)) {
        return error("no fue posible leer los bitmaps; la partición puede estar dañada o haber sufrido LOSS");
    }
    ResultadoPerdida resultado;
    resultado.id = montada->id;
    resultado.antes.inodos.assign(estado.inodeBitmap.begin(), estado.inodeBitmap.end());
    resultado.antes.bloques.assign(estado.blockBitmap.begin(), estado.blockBitmap.end());
    resultado.despues.inodos.assign(estado.inodeBitmap.size(), '\0');
    resultado.despues.bloques.assign(estado.blockBitmap.size(), '\0');
    TransaccionDisco transaccion(disco, montada->path);
    const std::array<char, 4096> ceros{};
    const std::streamoff fin = static_cast<std::streamoff>(superbloque->s_block_start)
        + static_cast<std::streamoff>(superbloque->s_blocks_count) * sizeof(FileBlock);
    for (std::streamoff posicion = superbloque->s_bm_inode_start; posicion < fin;) {
        const auto cantidad = static_cast<std::size_t>(std::min<std::streamoff>(ceros.size(), fin - posicion));
        if (!writeBytes(disco, posicion, ceros.data(), cantidad)) {
            return error("no fue posible limpiar las regiones del sistema de archivos");
        }
        posicion += static_cast<std::streamoff>(cantidad);
    }
    if (!transaccion.confirmar()) {
        return error("no fue posible finalizar la simulación");
    }
    const auto mostrarBitmap = [](std::ostringstream& salida, const std::string& nombre,
        const std::string& datos) {
        salida << '\n' << nombre << " (" << datos.size() << " entradas):";
        for (std::size_t indice = 0; indice < datos.size(); ++indice) {
            if (indice % 64 == 0) {
                salida << '\n' << indice << ": ";
            }
            if (datos[indice] == '\0') {
                salida << "\\0 ";
            } else {
                salida << datos[indice] << ' ';
            }
        }
    };
    std::ostringstream salida;
    salida << "LOSS: pérdida simulada en la partición " << montada->id
        << "; superbloque y journal conservados\n"
        << "Leyenda: 1 = ocupado, 0 = libre, \\0 = byte NUL borrado\nBITMAPS ANTES";
    mostrarBitmap(salida, "Inodos", resultado.antes.inodos);
    mostrarBitmap(salida, "Bloques", resultado.antes.bloques);
    salida << "\nBITMAPS DESPUÉS";
    mostrarBitmap(salida, "Inodos", resultado.despues.inodos);
    mostrarBitmap(salida, "Bloques", resultado.despues.bloques);
    resultado.success = true;
    resultado.message = salida.str();
    return resultado;
}

FilesystemResult FilesystemManager::executeMkfs(
    const commands::Command& command,
    const MountManager& mountManager
) const {
    if (command.name != "mkfs") {
        return filesystemError("el comando recibido no es válido");
    }

    const std::unordered_set<std::string> allowed{"id", "type", "fs"};
    std::string id;
    std::string type = "full";
    std::string fs = "2fs";
    for (const commands::Parameter& parameter : command.parameters) {
        if (allowed.find(parameter.name) == allowed.end()) {
            return filesystemError("el parámetro -" + parameter.name + " no es reconocido");
        }
        if (!parameter.value) {
            return filesystemError("el parámetro -" + parameter.name + " requiere un valor");
        }
        if (parameter.name == "id") {
            id = *parameter.value;
        } else if (parameter.name == "type") {
            type = commands::lower(*parameter.value);
        } else {
            fs = commands::lower(*parameter.value);
        }
    }

    if (id.empty()) {
        return filesystemError("falta el parámetro obligatorio -id");
    }
    if (type != "full") {
        return filesystemError("el único tipo de formateo admitido es full");
    }
    if (fs != "2fs" && fs != "3fs") {
        return filesystemError("el parámetro -fs solo admite 2fs o 3fs");
    }
    const auto mounted = mountManager.findById(id);
    if (!mounted) {
        return filesystemError("no existe una partición montada con el id indicado");
    }
    return formatearParticion(*mounted, fs == "3fs" ? 3 : 2);
}

FilesystemResult FilesystemManager::formatearParticion(
    const MountedPartition& partition,
    int tipoSistema
) const {
    const long long reservaJournal = tipoSistema == 3
        ? static_cast<long long>(espacioJournal)
        : 0;
    const long long denominator = 4LL + static_cast<long long>(sizeof(Inode))
        + 3LL * static_cast<long long>(sizeof(FileBlock));
    const long long available = static_cast<long long>(partition.size)
        - static_cast<long long>(sizeof(Superblock)) - reservaJournal;
    if (available <= 0) {
        return filesystemError("la partición es demasiado pequeña para EXT"
            + std::to_string(tipoSistema));
    }

    const long long inodeCountLong = available / denominator;
    if (inodeCountLong < 2 || inodeCountLong > std::numeric_limits<int>::max() / 3) {
        return filesystemError("la partición no permite crear las estructuras iniciales");
    }
    const int inodeCount = static_cast<int>(inodeCountLong);
    const int blockCount = inodeCount * 3;

    const long long bitmapInodos = static_cast<long long>(partition.start)
        + static_cast<long long>(sizeof(Superblock)) + reservaJournal;
    const long long bitmapBloques = bitmapInodos + inodeCount;
    const long long inicioInodos = bitmapBloques + blockCount;
    const long long inicioBloques = inicioInodos
        + inodeCountLong * static_cast<long long>(sizeof(Inode));
    const long long filesystemEnd = inicioBloques
        + static_cast<long long>(blockCount) * static_cast<long long>(sizeof(FileBlock));
    const long long partitionEnd = static_cast<long long>(partition.start) + partition.size;
    if (filesystemEnd > partitionEnd || partitionEnd > std::numeric_limits<int>::max()) {
        return filesystemError("el cálculo de estructuras excede la partición");
    }

    std::error_code sizeError;
    const std::uintmax_t diskSize = std::filesystem::file_size(partition.path, sizeError);
    if (sizeError || partition.start < 0 || partition.size <= 0
        || static_cast<std::uintmax_t>(partitionEnd) > diskSize) {
        return filesystemError("los límites de la partición son inválidos");
    }

    Superblock superblock{};
    superblock.s_filesystem_type = tipoSistema;
    superblock.s_inodes_count = inodeCount;
    superblock.s_blocks_count = blockCount;
    superblock.s_free_blocks_count = blockCount - 2;
    superblock.s_free_inodes_count = inodeCount - 2;
    superblock.s_mtime = std::time(nullptr);
    superblock.s_umtime = 0;
    superblock.s_mnt_count = 1;
    superblock.s_magic = 0xEF53;
    superblock.s_inode_s = static_cast<int>(sizeof(Inode));
    superblock.s_block_s = static_cast<int>(sizeof(FileBlock));
    superblock.s_firts_ino = inodeCount > 2 ? 2 : -1;
    superblock.s_first_blo = 2;
    superblock.s_bm_inode_start = static_cast<int>(bitmapInodos);
    superblock.s_bm_block_start = static_cast<int>(bitmapBloques);
    superblock.s_inode_start = static_cast<int>(inicioInodos);
    superblock.s_block_start = static_cast<int>(inicioBloques);

    std::fstream disk(partition.path, std::ios::binary | std::ios::in | std::ios::out);
    if (!disk) {
        return filesystemError("no fue posible abrir el disco para formatearlo");
    }

    const std::array<char, 1024> zeros{};
    int remaining = partition.size;
    std::streamoff cursor = partition.start;
    while (remaining > 0) {
        const int amount = std::min(remaining, static_cast<int>(zeros.size()));
        if (!writeBytes(disk, cursor, zeros.data(), static_cast<std::size_t>(amount))) {
            return filesystemError("no fue posible limpiar completamente la partición");
        }
        cursor += amount;
        remaining -= amount;
    }

    if (!writeObject(disk, partition.start, superblock)) {
        return filesystemError("no fue posible escribir el superbloque");
    }

    if (tipoSistema == 3) {
        const Journal vacio{};
        for (int indice = 0; indice < capacidadJournal; ++indice) {
            const std::streamoff posicion = static_cast<std::streamoff>(partition.start)
                + sizeof(Superblock) + static_cast<std::streamoff>(indice) * sizeof(Journal);
            if (!writeObject(disk, posicion, vacio)) {
                return filesystemError("no fue posible inicializar el journal");
            }
        }
    }

    std::vector<char> inodeBitmap(static_cast<std::size_t>(inodeCount), '0');
    std::vector<char> blockBitmap(static_cast<std::size_t>(blockCount), '0');
    inodeBitmap[0] = '1';
    inodeBitmap[1] = '1';
    blockBitmap[0] = '1';
    blockBitmap[1] = '1';
    if (!writeBytes(
            disk,
            superblock.s_bm_inode_start,
            inodeBitmap.data(),
            inodeBitmap.size()
        )
        || !writeBytes(
            disk,
            superblock.s_bm_block_start,
            blockBitmap.data(),
            blockBitmap.size()
        )) {
        return filesystemError("no fue posible escribir los bitmaps");
    }

    const Inode unused = emptyInode();
    for (int index = 0; index < inodeCount; ++index) {
        const std::streamoff position = superblock.s_inode_start
            + static_cast<std::streamoff>(index) * sizeof(Inode);
        if (!writeObject(disk, position, unused)) {
            return filesystemError("no fue posible inicializar la tabla de inodos");
        }
    }

    const std::time_t now = std::time(nullptr);
    Inode root = emptyInode();
    root.i_uid = 1;
    root.i_gid = 1;
    root.i_s = 0;
    root.i_atime = now;
    root.i_ctime = now;
    root.i_mtime = now;
    root.i_block[0] = 0;
    root.i_type = '0';
    root.i_perm[0] = '6';
    root.i_perm[1] = '6';
    root.i_perm[2] = '4';

    const std::string usersContent = "1,G,root\n1,U,root,root,123\n";
    Inode users = emptyInode();
    users.i_uid = 1;
    users.i_gid = 1;
    users.i_s = static_cast<int>(usersContent.size());
    users.i_atime = now;
    users.i_ctime = now;
    users.i_mtime = now;
    users.i_block[0] = 1;
    users.i_type = '1';
    users.i_perm[0] = '6';
    users.i_perm[1] = '6';
    users.i_perm[2] = '4';

    if (!writeObject(disk, superblock.s_inode_start, root)
        || !writeObject(disk, superblock.s_inode_start + sizeof(Inode), users)) {
        return filesystemError("no fue posible escribir los inodos iniciales");
    }

    FolderBlock rootBlock = emptyFolderBlock();
    setName(rootBlock.b_content[0].b_name, sizeof(rootBlock.b_content[0].b_name), ".");
    rootBlock.b_content[0].b_inodo = 0;
    setName(rootBlock.b_content[1].b_name, sizeof(rootBlock.b_content[1].b_name), "..");
    rootBlock.b_content[1].b_inodo = 0;
    setName(rootBlock.b_content[2].b_name, sizeof(rootBlock.b_content[2].b_name), "users.txt");
    rootBlock.b_content[2].b_inodo = 1;

    FileBlock usersBlock{};
    std::memcpy(usersBlock.b_content, usersContent.data(), usersContent.size());
    if (!writeObject(disk, superblock.s_block_start, rootBlock)
        || !writeObject(disk, superblock.s_block_start + sizeof(FolderBlock), usersBlock)) {
        return filesystemError("no fue posible escribir los bloques iniciales");
    }

    disk.flush();
    if (!disk.good()) {
        return filesystemError("no fue posible finalizar el formateo");
    }
    disk.close();

    const std::uintmax_t finalDiskSize = std::filesystem::file_size(partition.path, sizeError);
    if (sizeError || finalDiskSize != diskSize) {
        return filesystemError("el formateo alteró el tamaño físico del disco");
    }
    return {true, "MKFS: partición " + partition.id + " formateada correctamente como EXT"
        + std::to_string(tipoSistema)};
}

std::optional<Superblock> FilesystemManager::readSuperblock(
    const MountedPartition& partition
) const {
    std::error_code sizeError;
    const auto diskSize = std::filesystem::file_size(partition.path, sizeError);
    const long long partitionEnd = static_cast<long long>(partition.start) + partition.size;
    if (sizeError || partition.start < 0
        || partition.size < static_cast<int>(sizeof(Superblock))
        || partitionEnd > std::numeric_limits<int>::max()
        || static_cast<std::uintmax_t>(partitionEnd) > diskSize) {
        return std::nullopt;
    }
    std::ifstream disk(partition.path, std::ios::binary);
    Superblock superblock{};
    disk.seekg(partition.start);
    if (!disk.read(reinterpret_cast<char*>(&superblock), sizeof(superblock))) {
        return std::nullopt;
    }
    if ((superblock.s_filesystem_type != 2 && superblock.s_filesystem_type != 3)
        || superblock.s_magic != 0xEF53
        || superblock.s_inode_s != static_cast<int>(sizeof(Inode))
        || superblock.s_block_s != static_cast<int>(sizeof(FileBlock))
        || superblock.s_inodes_count < 2
        || static_cast<long long>(superblock.s_blocks_count)
            != 3LL * superblock.s_inodes_count
        || superblock.s_free_inodes_count < 0
        || superblock.s_free_inodes_count > superblock.s_inodes_count
        || superblock.s_free_blocks_count < 0
        || superblock.s_free_blocks_count > superblock.s_blocks_count) {
        return std::nullopt;
    }
    const long long reservaJournal = superblock.s_filesystem_type == 3
        ? static_cast<long long>(espacioJournal)
        : 0;
    const long long bitmapInodos = static_cast<long long>(partition.start)
        + static_cast<long long>(sizeof(Superblock)) + reservaJournal;
    const long long bitmapBloques = bitmapInodos + superblock.s_inodes_count;
    const long long inicioInodos = bitmapBloques + superblock.s_blocks_count;
    const long long inicioBloques = inicioInodos
        + static_cast<long long>(superblock.s_inodes_count) * superblock.s_inode_s;
    const long long filesystemEnd = inicioBloques
        + static_cast<long long>(superblock.s_blocks_count) * superblock.s_block_s;
    if (superblock.s_bm_inode_start != bitmapInodos
        || superblock.s_bm_block_start != bitmapBloques
        || superblock.s_inode_start != inicioInodos
        || superblock.s_block_start != inicioBloques
        || filesystemEnd > partitionEnd) {
        return std::nullopt;
    }
    return superblock;
}

FileReadResult FilesystemManager::readFile(
    const MountedPartition& partition,
    const std::string& path
) const {
    const auto superblock = readSuperblock(partition);
    if (!superblock) {
        return fileError("el sistema de archivos no tiene un formato EXT2 o EXT3 válido");
    }

    std::fstream disk(partition.path, std::ios::binary | std::ios::in | std::ios::out);
    if (!disk) {
        return fileError("no fue posible abrir el disco");
    }
    const auto inodeIndex = resolveInode(disk, *superblock, path);
    if (!inodeIndex) {
        return fileError("el archivo " + path + " no existe");
    }

    Inode inode{};
    const std::streamoff inodePosition = superblock->s_inode_start
        + static_cast<std::streamoff>(*inodeIndex) * sizeof(Inode);
    if (!readObject(disk, inodePosition, inode) || inode.i_type != '1' || inode.i_s < 0) {
        return fileError("la ruta " + path + " no corresponde a un archivo");
    }
    if (static_cast<std::size_t>(inode.i_s) > maximumFileSize) {
        return fileError("el tamaño del archivo excede la capacidad del inodo");
    }

    std::string content;
    content.reserve(static_cast<std::size_t>(inode.i_s));
    int remaining = inode.i_s;
    for (int pointer = 0; pointer < maximumDataBlocks && remaining > 0; ++pointer) {
        const auto blockIndex = dataBlockAt(disk, *superblock, inode, pointer);
        if (!blockIndex) {
            return fileError("el archivo contiene un apuntador de bloque inválido");
        }
        FileBlock block{};
        if (!readObject(disk, blockPosition(*superblock, *blockIndex), block)) {
            return fileError("no fue posible leer un bloque del archivo");
        }
        const int amount = std::min(remaining, static_cast<int>(sizeof(block.b_content)));
        content.append(block.b_content, block.b_content + amount);
        remaining -= amount;
    }
    if (remaining != 0) {
        return fileError("el archivo no contiene suficientes bloques asignados");
    }
    return {true, "", content, inode, *inodeIndex};
}

FilesystemResult FilesystemManager::writeFile(
    const MountedPartition& partition,
    int inodeIndex,
    const std::string& content
) const {
    const auto loadedSuperblock = readSuperblock(partition);
    if (!loadedSuperblock) {
        return {false, "el sistema de archivos no tiene un formato EXT2 o EXT3 válido"};
    }
    if (inodeIndex < 0 || inodeIndex >= loadedSuperblock->s_inodes_count) {
        return {false, "el índice de inodo es inválido"};
    }
    if (content.size() > maximumFileSize) {
        return {false, "el contenido excede la capacidad máxima del inodo"};
    }

    std::fstream disk(partition.path, std::ios::binary | std::ios::in | std::ios::out);
    if (!disk) {
        return {false, "no fue posible abrir el disco"};
    }
    MutableFilesystem state;
    if (!loadMutableFilesystem(disk, *loadedSuperblock, state)) {
        return {false, "no fue posible leer los bitmaps del sistema de archivos"};
    }
    Inode inode{};
    if (!readInode(disk, state.superblock, inodeIndex, inode) || inode.i_type != '1') {
        return {false, "el inodo indicado no corresponde a un archivo"};
    }

    const int requiredBlocks = content.empty()
        ? 0
        : static_cast<int>((content.size() + sizeof(FileBlock) - 1) / sizeof(FileBlock));
    int pointerBlocks = requiredBlocks > 12 ? 1 : 0;
    if (requiredBlocks > 28) {
        const int doubleData = std::min(requiredBlocks - 28, 256);
        pointerBlocks += 1 + (doubleData + 15) / 16;
    }
    if (requiredBlocks > 284) {
        const int tripleData = requiredBlocks - 284;
        pointerBlocks += 1 + (tripleData + 255) / 256 + (tripleData + 15) / 16;
    }

    std::set<int> oldBlocks;
    const auto collectPointerBlocks = [&](
        auto&& self,
        int pointerIndex,
        int levels
    ) -> bool {
        if (!validBlockIndex(state.superblock, pointerIndex)) {
            return false;
        }
        if (!oldBlocks.insert(pointerIndex).second) {
            return true;
        }
        PointerBlock pointers{};
        if (!readObject(disk, blockPosition(state.superblock, pointerIndex), pointers)) {
            return false;
        }
        for (const int child : pointers.b_pointers) {
            if (child < 0) {
                continue;
            }
            if (levels == 1) {
                if (!validBlockIndex(state.superblock, child)) {
                    return false;
                }
                oldBlocks.insert(child);
            } else if (!self(self, child, levels - 1)) {
                return false;
            }
        }
        return true;
    };
    for (int pointer = 0; pointer < 12; ++pointer) {
        if (inode.i_block[pointer] >= 0) {
            if (!validBlockIndex(state.superblock, inode.i_block[pointer])) {
                return {false, "el archivo contiene apuntadores inválidos"};
            }
            oldBlocks.insert(inode.i_block[pointer]);
        }
    }
    for (int levels = 1; levels <= 3; ++levels) {
        const int pointerIndex = inode.i_block[11 + levels];
        if (pointerIndex >= 0 && !collectPointerBlocks(
            collectPointerBlocks,
            pointerIndex,
            levels
        )) {
            return {false, "el archivo contiene apuntadores indirectos inválidos"};
        }
    }
    for (const int block : oldBlocks) {
        state.blockBitmap[static_cast<std::size_t>(block)] = '0';
    }
    const int availableBlocks = static_cast<int>(std::count(
        state.blockBitmap.begin(),
        state.blockBitmap.end(),
        '0'
    ));
    if (requiredBlocks + pointerBlocks > availableBlocks) {
        return {false, "no hay bloques libres suficientes"};
    }

    std::fill(std::begin(inode.i_block), std::end(inode.i_block), -1);
    std::size_t contentOffset = 0;
    for (int logicalIndex = 0; logicalIndex < requiredBlocks; ++logicalIndex) {
        const int dataBlock = reserveIndex(state.blockBitmap);
        if (dataBlock < 0 || !attachDataBlock(
            disk,
            state,
            inode,
            logicalIndex,
            dataBlock
        )) {
            return {false, "no fue posible asignar los bloques del archivo"};
        }
        FileBlock block{};
        const std::size_t amount = std::min(
            sizeof(block.b_content),
            content.size() - contentOffset
        );
        std::memcpy(block.b_content, content.data() + contentOffset, amount);
        if (!writeObject(disk, blockPosition(state.superblock, dataBlock), block)) {
            return {false, "no fue posible escribir el contenido del archivo"};
        }
        contentOffset += amount;
    }

    inode.i_s = static_cast<int>(content.size());
    inode.i_mtime = std::time(nullptr);
    if (!writeInode(disk, state.superblock, inodeIndex, inode)
        || !saveMutableFilesystem(disk, partition, state)) {
        return {false, "no fue posible actualizar los metadatos del archivo"};
    }
    return {true, "archivo actualizado correctamente"};
}

bool FilesystemManager::canRead(const Inode& inode, const SessionInfo& session) const {
    if (session.user == "root") {
        return true;
    }
    int permissionIndex = 2;
    if (inode.i_uid == session.uid) {
        permissionIndex = 0;
    } else if (inode.i_gid == session.gid) {
        permissionIndex = 1;
    }
    const char permission = inode.i_perm[permissionIndex];
    return permission >= '0' && permission <= '7' && ((permission - '0') & 4) != 0;
}

bool FilesystemManager::updateAccessTime(
    const MountedPartition& partition,
    const Superblock& superblock,
    int inodeIndex,
    Inode inode
) const {
    inode.i_atime = std::time(nullptr);
    std::fstream disk(partition.path, std::ios::binary | std::ios::in | std::ios::out);
    const std::streamoff position = superblock.s_inode_start
        + static_cast<std::streamoff>(inodeIndex) * sizeof(Inode);
    return disk && writeObject(disk, position, inode);
}

FilesystemResult FilesystemManager::executeCat(
    const commands::Command& command,
    const MountManager& mountManager,
    const SessionInfo& session
) const {
    if (command.name != "cat") {
        return {false, "CAT: el comando recibido no es válido"};
    }
    if (command.parameters.empty()) {
        return {false, "CAT: se requiere al menos el parámetro -file1"};
    }

    const auto mounted = mountManager.findById(session.mountId);
    if (!mounted) {
        return {false, "CAT: la partición de la sesión ya no está montada"};
    }
    const auto superblock = readSuperblock(*mounted);
    if (!superblock) {
        return {false, "CAT: la partición no contiene EXT2 o EXT3 válido"};
    }

    std::vector<FileReadResult> files;
    for (const commands::Parameter& parameter : command.parameters) {
        if (parameter.name.size() <= 4 || parameter.name.substr(0, 4) != "file"
            || !std::all_of(
                parameter.name.begin() + 4,
                parameter.name.end(),
                [](char value) {
                    return value >= '0' && value <= '9';
                }
            )
            || std::all_of(
                parameter.name.begin() + 4,
                parameter.name.end(),
                [](char value) {
                    return value == '0';
                }
            )) {
            return {false, "CAT: el parámetro -" + parameter.name + " no es reconocido"};
        }
        if (!parameter.value) {
            return {false, "CAT: el parámetro -" + parameter.name + " requiere un valor"};
        }
        FileReadResult file = readFile(*mounted, *parameter.value);
        if (!file.success) {
            return {false, "CAT: " + file.message};
        }
        if (!canRead(file.inode, session)) {
            return {false, "CAT: no tiene permiso de lectura sobre " + *parameter.value};
        }
        files.push_back(std::move(file));
    }

    std::ostringstream output;
    for (std::size_t index = 0; index < files.size(); ++index) {
        if (index > 0 && (files[index - 1].content.empty()
            || files[index - 1].content.back() != '\n')) {
            output << '\n';
        }
        output << files[index].content;
        if (!updateAccessTime(*mounted, *superblock, files[index].inodeIndex, files[index].inode)) {
            return {false, "CAT: no fue posible actualizar la fecha de acceso"};
        }
    }
    return {true, output.str()};
}

FilesystemResult FilesystemManager::executeMkfile(
    const commands::Command& command,
    const MountManager& mountManager,
    const SessionInfo& session
) const {
    if (command.name != "mkfile") {
        return {false, "MKFILE: el comando recibido no es válido"};
    }

    const std::unordered_set<std::string> allowed{"path", "r", "size", "cont"};
    std::string path;
    std::optional<std::string> contentPath;
    long long requestedSize = 0;
    bool recursive = false;
    for (const commands::Parameter& parameter : command.parameters) {
        if (allowed.find(parameter.name) == allowed.end()) {
            return {false, "MKFILE: el parámetro -" + parameter.name + " no es reconocido"};
        }
        if (parameter.name == "r") {
            if (parameter.value) {
                return {false, "MKFILE: el parámetro -r no recibe un valor"};
            }
            recursive = true;
            continue;
        }
        if (!parameter.value) {
            return {false, "MKFILE: el parámetro -" + parameter.name + " requiere un valor"};
        }
        if (parameter.name == "path") {
            path = *parameter.value;
        } else if (parameter.name == "cont") {
            contentPath = *parameter.value;
        } else {
            const char* begin = parameter.value->data();
            const char* end = begin + parameter.value->size();
            const auto conversion = std::from_chars(begin, end, requestedSize);
            if (conversion.ec != std::errc{} || conversion.ptr != end || requestedSize < 0) {
                return {false, "MKFILE: el parámetro -size debe ser un entero no negativo"};
            }
        }
    }

    if (path.empty()) {
        return {false, "MKFILE: falta el parámetro obligatorio -path"};
    }
    if (path.front() != '/' || path == "/" || path.back() == '/') {
        return {false, "MKFILE: -path debe ser una ruta absoluta que termine en un archivo"};
    }
    const std::vector<std::string> components = splitPath(path);
    if (components.empty() || !std::all_of(
        components.begin(),
        components.end(),
        validPathComponent
    )) {
        return {
            false,
            "MKFILE: cada nombre de la ruta debe contener entre 1 y 12 caracteres y no ser . o .."
        };
    }

    std::string content;
    if (contentPath) {
        std::error_code fileErrorCode;
        if (!std::filesystem::is_regular_file(*contentPath, fileErrorCode) || fileErrorCode) {
            return {false, "MKFILE: el archivo indicado en -cont no existe o no es regular"};
        }
        const std::uintmax_t hostSize = std::filesystem::file_size(*contentPath, fileErrorCode);
        if (fileErrorCode || hostSize > maximumFileSize) {
            return {false, "MKFILE: el contenido excede la capacidad máxima del inodo"};
        }
        content.resize(static_cast<std::size_t>(hostSize));
        std::ifstream input(*contentPath, std::ios::binary);
        if (!input || (hostSize > 0 && !input.read(
            content.data(),
            static_cast<std::streamsize>(content.size())
        ))) {
            return {false, "MKFILE: no fue posible leer el archivo indicado en -cont"};
        }
    } else {
        if (static_cast<unsigned long long>(requestedSize) > maximumFileSize) {
            return {false, "MKFILE: el tamaño excede la capacidad máxima del inodo"};
        }
        content.resize(static_cast<std::size_t>(requestedSize));
        for (std::size_t index = 0; index < content.size(); ++index) {
            content[index] = static_cast<char>('0' + index % 10);
        }
    }

    const auto mounted = mountManager.findById(session.mountId);
    if (!mounted) {
        return {false, "MKFILE: la partición de la sesión ya no está montada"};
    }
    const auto loadedSuperblock = readSuperblock(*mounted);
    if (!loadedSuperblock) {
        return {false, "MKFILE: la partición no contiene EXT2 o EXT3 válido"};
    }
    std::fstream disk(mounted->path, std::ios::binary | std::ios::in | std::ios::out);
    if (!disk) {
        return {false, "MKFILE: no fue posible abrir el disco"};
    }
    MutableFilesystem state;
    if (!loadMutableFilesystem(disk, *loadedSuperblock, state)) {
        return {false, "MKFILE: no fue posible leer los bitmaps del sistema de archivos"};
    }

    int currentIndex = 0;
    Inode current{};
    if (!readInode(disk, state.superblock, currentIndex, current) || current.i_type != '0') {
        return {false, "MKFILE: el directorio raíz es inválido"};
    }

    for (std::size_t index = 0; index + 1 < components.size(); ++index) {
        bool validDirectory = true;
        const auto childIndex = findChild(
            disk,
            state.superblock,
            current,
            components[index],
            validDirectory
        );
        if (!validDirectory) {
            return {false, "MKFILE: no fue posible recorrer la ruta indicada"};
        }
        if (childIndex) {
            Inode child{};
            if (!readInode(disk, state.superblock, *childIndex, child)
                || child.i_type != '0') {
                return {
                    false,
                    "MKFILE: " + components[index] + " no corresponde a una carpeta"
                };
            }
            currentIndex = *childIndex;
            current = child;
            continue;
        }
        if (!recursive) {
            return {false, "MKFILE: la carpeta padre " + components[index] + " no existe"};
        }
        if (!canWrite(current, session)) {
            return {
                false,
                "MKFILE: no tiene permiso de escritura para crear la carpeta " + components[index]
            };
        }
        const auto created = createDirectory(
            disk,
            state,
            currentIndex,
            current,
            components[index],
            session
        );
        if (!created || !saveMutableFilesystem(disk, *mounted, state)
            || !readInode(disk, state.superblock, *created, current)) {
            return {false, "MKFILE: no fue posible crear las carpetas padre"};
        }
        currentIndex = *created;
    }

    if (!canWrite(current, session)) {
        return {false, "MKFILE: no tiene permiso de escritura sobre la carpeta padre"};
    }
    bool validDirectory = true;
    const auto existing = findChild(
        disk,
        state.superblock,
        current,
        components.back(),
        validDirectory
    );
    if (!validDirectory) {
        return {false, "MKFILE: no fue posible leer la carpeta padre"};
    }
    if (existing) {
        return {false, "MKFILE: el archivo ya existe y no fue sobreescrito"};
    }
    if (!createFile(
        disk,
        state,
        currentIndex,
        current,
        components.back(),
        content,
        session
    )) {
        return {false, "MKFILE: no hay espacio suficiente o no fue posible crear el archivo"};
    }
    if (!saveMutableFilesystem(disk, *mounted, state)) {
        return {false, "MKFILE: no fue posible actualizar los metadatos del sistema de archivos"};
    }
    return {true, "MKFILE: archivo " + path + " creado correctamente"};
}

FilesystemResult FilesystemManager::executeMkdir(
    const commands::Command& command,
    const MountManager& mountManager,
    const SessionInfo& session
) const {
    if (command.name != "mkdir") {
        return {false, "MKDIR: el comando recibido no es válido"};
    }

    std::string path;
    bool createParents = false;
    for (const commands::Parameter& parameter : command.parameters) {
        if (parameter.name != "path" && parameter.name != "p") {
            return {false, "MKDIR: el parámetro -" + parameter.name + " no es reconocido"};
        }
        if (parameter.name == "p") {
            if (parameter.value) {
                return {false, "MKDIR: el parámetro -p no recibe un valor"};
            }
            createParents = true;
        } else {
            if (!parameter.value) {
                return {false, "MKDIR: el parámetro -path requiere un valor"};
            }
            path = *parameter.value;
        }
    }
    if (path.empty()) {
        return {false, "MKDIR: falta el parámetro obligatorio -path"};
    }
    if (path.front() != '/' || path == "/") {
        return {false, "MKDIR: -path debe ser una ruta absoluta distinta de la raíz"};
    }
    const std::vector<std::string> components = splitPath(path);
    if (components.empty() || !std::all_of(
        components.begin(),
        components.end(),
        validPathComponent
    )) {
        return {
            false,
            "MKDIR: cada nombre de la ruta debe contener entre 1 y 12 caracteres y no ser . o .."
        };
    }

    const auto mounted = mountManager.findById(session.mountId);
    if (!mounted) {
        return {false, "MKDIR: la partición de la sesión ya no está montada"};
    }
    const auto loadedSuperblock = readSuperblock(*mounted);
    if (!loadedSuperblock) {
        return {false, "MKDIR: la partición no contiene EXT2 o EXT3 válido"};
    }
    std::fstream disk(mounted->path, std::ios::binary | std::ios::in | std::ios::out);
    if (!disk) {
        return {false, "MKDIR: no fue posible abrir el disco"};
    }
    MutableFilesystem state;
    if (!loadMutableFilesystem(disk, *loadedSuperblock, state)) {
        return {false, "MKDIR: no fue posible leer los bitmaps del sistema de archivos"};
    }

    int currentIndex = 0;
    Inode current{};
    if (!readInode(disk, state.superblock, currentIndex, current) || current.i_type != '0') {
        return {false, "MKDIR: el directorio raíz es inválido"};
    }
    for (std::size_t index = 0; index < components.size(); ++index) {
        bool validDirectory = true;
        const auto childIndex = findChild(
            disk,
            state.superblock,
            current,
            components[index],
            validDirectory
        );
        if (!validDirectory) {
            return {false, "MKDIR: no fue posible recorrer la ruta indicada"};
        }
        if (childIndex) {
            Inode child{};
            if (!readInode(disk, state.superblock, *childIndex, child)
                || child.i_type != '0') {
                return {
                    false,
                    "MKDIR: " + components[index] + " no corresponde a una carpeta"
                };
            }
            if (index + 1 == components.size()) {
                if (createParents) {
                    return {true, "MKDIR: la carpeta ya existía; no se realizaron cambios"};
                }
                return {false, "MKDIR: la carpeta indicada ya existe"};
            }
            currentIndex = *childIndex;
            current = child;
            continue;
        }
        if (index + 1 < components.size() && !createParents) {
            return {false, "MKDIR: la carpeta padre " + components[index] + " no existe"};
        }
        if (!canWrite(current, session)) {
            return {false, "MKDIR: no tiene permiso de escritura sobre la carpeta padre"};
        }
        const auto created = createDirectory(
            disk,
            state,
            currentIndex,
            current,
            components[index],
            session
        );
        if (!created || !saveMutableFilesystem(disk, *mounted, state)
            || !readInode(disk, state.superblock, *created, current)) {
            return {false, "MKDIR: no hay espacio suficiente o no fue posible crear la carpeta"};
        }
        currentIndex = *created;
    }
    return {true, "MKDIR: carpeta " + path + " creada correctamente"};
}
