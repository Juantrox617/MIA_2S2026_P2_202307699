#pragma once

#include <cstddef>
#include <type_traits>

struct Information {
    char i_operation[10]{};
    char i_path[32]{};
    char i_content[64]{};
    float i_date{};
};

struct Journal {
    int j_count{};
    Information j_content{};
};

inline constexpr int capacidadJournal = 50;
inline constexpr std::size_t espacioJournal = capacidadJournal * sizeof(Journal);

static_assert(sizeof(float) == 4, "El formato requiere fechas de 4 bytes");
static_assert(std::is_trivially_copyable_v<Information>);
static_assert(std::is_trivially_copyable_v<Journal>);
