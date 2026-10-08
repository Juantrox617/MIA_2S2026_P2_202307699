#pragma once

#include <ctime>
#include <type_traits>

struct Partition {
    char part_status{};
    char part_type{};
    char part_fit{};
    int part_start{};
    int part_s{};
    char part_name[16]{};
    int part_correlative{};
    char part_id[4]{};
};

struct MBR {
    int mbr_tamano{};
    std::time_t mbr_fecha_creacion{};
    int mbr_dsk_signature{};
    char dsk_fit{};
    Partition mbr_partitions[4]{};
};

struct EBR {
    char part_mount{};
    char part_fit{};
    int part_start{};
    int part_s{};
    int part_next{};
    char part_name[16]{};
};

struct Superblock {
    int s_filesystem_type{};
    int s_inodes_count{};
    int s_blocks_count{};
    int s_free_blocks_count{};
    int s_free_inodes_count{};
    std::time_t s_mtime{};
    std::time_t s_umtime{};
    int s_mnt_count{};
    int s_magic{};
    int s_inode_s{};
    int s_block_s{};
    int s_firts_ino{};
    int s_first_blo{};
    int s_bm_inode_start{};
    int s_bm_block_start{};
    int s_inode_start{};
    int s_block_start{};
};

struct Inode {
    int i_uid{};
    int i_gid{};
    int i_s{};
    std::time_t i_atime{};
    std::time_t i_ctime{};
    std::time_t i_mtime{};
    int i_block[15]{};
    char i_type{};
    char i_perm[3]{};
};

struct Content {
    char b_name[12]{};
    int b_inodo{};
};

struct FolderBlock {
    Content b_content[4]{};
};

struct FileBlock {
    char b_content[64]{};
};

struct PointerBlock {
    int b_pointers[16]{};
};

static_assert(sizeof(int) == 4, "El formato requiere enteros de 4 bytes");
static_assert(sizeof(FolderBlock) == 64, "FolderBlock debe medir 64 bytes");
static_assert(sizeof(FileBlock) == 64, "FileBlock debe medir 64 bytes");
static_assert(sizeof(PointerBlock) == 64, "PointerBlock debe medir 64 bytes");
static_assert(std::is_trivially_copyable_v<MBR>);
static_assert(std::is_trivially_copyable_v<EBR>);
static_assert(std::is_trivially_copyable_v<Superblock>);
static_assert(std::is_trivially_copyable_v<Inode>);
