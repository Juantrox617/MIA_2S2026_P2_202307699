#include "disk/disk_manager.hpp"

#include "disk/inicializador_disco.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <limits>

namespace {

DiskResult fallo(std::string mensaje) {
    return {false, "FDISK: " + std::move(mensaje)};
}

std::string nombreFijo(const char* nombre, std::size_t longitud) {
    return std::string(nombre, std::find(nombre, nombre + longitud, '\0'));
}

bool escribir(std::fstream& disco, int posicion, const void* datos, std::size_t longitud) {
    disco.clear();
    disco.seekp(posicion);
    disco.write(static_cast<const char*>(datos), static_cast<std::streamsize>(longitud));
    disco.flush();
    return disco.good();
}

bool limpiar(std::fstream& disco, int inicio, int longitud) {
    const std::array<char, 4096> ceros{};
    disco.clear();
    disco.seekp(inicio);
    while (longitud > 0) {
        const int cantidad = std::min(longitud, static_cast<int>(ceros.size()));
        disco.write(ceros.data(), cantidad);
        if (!disco) {
            return false;
        }
        longitud -= cantidad;
    }
    disco.flush();
    return disco.good();
}

using Cadena = std::vector<std::pair<int, EBR>>;

std::optional<Cadena> leerCadena(std::fstream& disco, const Partition& extendida) {
    Cadena cadena;
    const long long limite = static_cast<long long>(extendida.part_start) + extendida.part_s;
    int posicion = extendida.part_start;
    while (posicion >= extendida.part_start
        && static_cast<long long>(posicion) + static_cast<long long>(sizeof(EBR)) <= limite) {
        EBR ebr{};
        disco.clear();
        disco.seekg(posicion);
        if (!disco.read(reinterpret_cast<char*>(&ebr), sizeof(ebr)) || ebr.part_s < 0) {
            return std::nullopt;
        }
        const long long final = static_cast<long long>(posicion)
            + static_cast<long long>(sizeof(EBR)) + ebr.part_s;
        if (final > limite || (ebr.part_s > 0
            && ebr.part_start != posicion + static_cast<int>(sizeof(EBR)))) {
            return std::nullopt;
        }
        cadena.emplace_back(posicion, ebr);
        if (ebr.part_next == -1) {
            return cadena;
        }
        if (ebr.part_next <= posicion || ebr.part_next < final
            || static_cast<long long>(ebr.part_next) + static_cast<long long>(sizeof(EBR)) > limite) {
            return std::nullopt;
        }
        posicion = ebr.part_next;
    }
    return std::nullopt;
}

bool particionValida(const MBR& mbr, const Partition& particion) {
    return particion.part_start >= static_cast<int>(sizeof(MBR)) && particion.part_s > 0
        && static_cast<long long>(particion.part_start) + particion.part_s <= mbr.mbr_tamano;
}

}

DiskResult DiskManager::resizePartition(
    long long amount,
    char unit,
    const std::string& path,
    const std::string& name
) const {
    const long long multiplicador = unit == 'M' ? 1024LL * 1024 : unit == 'K' ? 1024 : 1;
    if (amount > std::numeric_limits<int>::max() / multiplicador
        || amount < -static_cast<long long>(std::numeric_limits<int>::max()) / multiplicador) {
        return fallo("el cambio de tamaño excede la capacidad admitida");
    }
    const long long diferencia = amount * multiplicador;
    const auto cargado = readMbr(path);
    if (!cargado) {
        return fallo("el disco no existe o su MBR es inválido");
    }
    MBR mbr = *cargado;
    std::fstream disco(path, std::ios::binary | std::ios::in | std::ios::out);
    if (!disco) {
        return fallo("no fue posible abrir el disco");
    }

    const Partition* extendida = nullptr;
    for (auto& particion : mbr.mbr_partitions) {
        if (particion.part_s <= 0) {
            continue;
        }
        if (!particionValida(mbr, particion)) {
            return fallo("la tabla de particiones contiene límites inválidos");
        }
        if (particion.part_type == 'E') {
            extendida = &particion;
        }
        if (nombreFijo(particion.part_name, sizeof(particion.part_name)) != name) {
            continue;
        }
        const long long nuevo = static_cast<long long>(particion.part_s) + diferencia;
        if (nuevo <= 0 || nuevo > std::numeric_limits<int>::max()) {
            return fallo("el tamaño final de la partición debe ser mayor que cero");
        }
        long long limite = mbr.mbr_tamano;
        for (const auto& siguiente : mbr.mbr_partitions) {
            if (siguiente.part_s > 0 && siguiente.part_start > particion.part_start) {
                limite = std::min(limite, static_cast<long long>(siguiente.part_start));
            }
        }
        if (static_cast<long long>(particion.part_start) + nuevo > limite) {
            return fallo("no hay espacio contiguo suficiente después de la partición");
        }
        if (particion.part_type == 'E') {
            if (nuevo <= static_cast<long long>(sizeof(EBR))) {
                return fallo("la extendida debe conservar espacio para su EBR");
            }
            const auto cadena = leerCadena(disco, particion);
            if (!cadena) {
                return fallo("la cadena de EBR es inválida");
            }
            for (const auto& entrada : *cadena) {
                const long long final = static_cast<long long>(entrada.first)
                    + static_cast<long long>(sizeof(EBR)) + entrada.second.part_s;
                if (final > static_cast<long long>(particion.part_start) + nuevo) {
                    return fallo("la reducción cortaría una partición lógica");
                }
            }
        }
        particion.part_s = static_cast<int>(nuevo);
        if (!escribir(disco, 0, &mbr, sizeof(mbr))) {
            return fallo("no fue posible actualizar el MBR");
        }
        return {true, "FDISK: tamaño de " + name + " actualizado a "
            + std::to_string(nuevo) + " bytes"};
    }

    if (extendida) {
        const auto cadena = leerCadena(disco, *extendida);
        if (!cadena) {
            return fallo("la cadena de EBR es inválida");
        }
        for (const auto& entrada : *cadena) {
            EBR ebr = entrada.second;
            if (ebr.part_s <= 0 || nombreFijo(ebr.part_name, sizeof(ebr.part_name)) != name) {
                continue;
            }
            const long long nuevo = static_cast<long long>(ebr.part_s) + diferencia;
            if (nuevo <= 0 || nuevo > std::numeric_limits<int>::max()) {
                return fallo("el tamaño final de la partición debe ser mayor que cero");
            }
            const long long limite = ebr.part_next == -1
                ? static_cast<long long>(extendida->part_start) + extendida->part_s
                : ebr.part_next;
            if (static_cast<long long>(ebr.part_start) + nuevo > limite) {
                return fallo("no hay espacio contiguo suficiente después de la lógica");
            }
            ebr.part_s = static_cast<int>(nuevo);
            if (!escribir(disco, entrada.first, &ebr, sizeof(ebr))) {
                return fallo("no fue posible actualizar el EBR");
            }
            return {true, "FDISK: tamaño de " + name + " actualizado a "
                + std::to_string(nuevo) + " bytes"};
        }
    }
    return fallo("la partición indicada no existe");
}

DiskResult DiskManager::deletePartition(
    const std::string& path,
    const std::string& name,
    bool full,
    bool confirmed
) const {
    const auto cargado = readMbr(path);
    if (!cargado) {
        return fallo("el disco no existe o su MBR es inválido");
    }
    MBR mbr = *cargado;
    std::fstream disco(path, std::ios::binary | std::ios::in | std::ios::out);
    if (!disco) {
        return fallo("no fue posible abrir el disco");
    }
    const Partition* extendida = nullptr;
    for (auto& particion : mbr.mbr_partitions) {
        if (particion.part_s <= 0) {
            continue;
        }
        if (!particionValida(mbr, particion)) {
            return fallo("la tabla de particiones contiene límites inválidos");
        }
        if (particion.part_type == 'E') {
            extendida = &particion;
        }
        if (nombreFijo(particion.part_name, sizeof(particion.part_name)) != name) {
            continue;
        }
        if (!confirmed) {
            return {false, "FDISK: confirme la eliminación de " + name + " en " + path, true};
        }
        if (full && !limpiar(disco, particion.part_start, particion.part_s)) {
            return fallo("no fue posible limpiar la partición");
        }
        particion = crearParticionVacia();
        if (!escribir(disco, 0, &mbr, sizeof(mbr))) {
            return fallo("no fue posible actualizar el MBR");
        }
        return {true, "FDISK: partición " + name + " eliminada en modo "
            + (full ? "full" : "fast")};
    }

    if (extendida) {
        const auto cadena = leerCadena(disco, *extendida);
        if (!cadena) {
            return fallo("la cadena de EBR es inválida");
        }
        for (std::size_t indice = 0; indice < cadena->size(); ++indice) {
            const auto& entrada = (*cadena)[indice];
            const EBR& ebr = entrada.second;
            if (ebr.part_s <= 0 || nombreFijo(ebr.part_name, sizeof(ebr.part_name)) != name) {
                continue;
            }
            if (!confirmed) {
                return {false, "FDISK: confirme la eliminación de " + name + " en " + path, true};
            }
            if (full && !limpiar(disco, entrada.first,
                static_cast<int>(sizeof(EBR)) + ebr.part_s)) {
                return fallo("no fue posible limpiar la partición lógica");
            }
            EBR vacio{};
            vacio.part_mount = '0';
            vacio.part_fit = ebr.part_fit;
            vacio.part_start = entrada.first + static_cast<int>(sizeof(EBR));
            vacio.part_next = indice == 0 ? ebr.part_next : -1;
            if (!escribir(disco, entrada.first, &vacio, sizeof(vacio))) {
                return fallo("no fue posible vaciar el EBR");
            }
            if (indice > 0) {
                EBR anterior = (*cadena)[indice - 1].second;
                anterior.part_next = ebr.part_next;
                if (!escribir(disco, (*cadena)[indice - 1].first, &anterior, sizeof(anterior))) {
                    return fallo("no fue posible actualizar la cadena de EBR");
                }
            }
            return {true, "FDISK: partición lógica " + name + " eliminada en modo "
                + (full ? "full" : "fast")};
        }
    }
    return fallo("la partición indicada no existe");
}

bool DiskManager::markPartitionUnmounted(const std::string& path, int partitionIndex) const {
    if (partitionIndex < 0 || partitionIndex >= 4) {
        return false;
    }
    const auto cargado = readMbr(path);
    if (!cargado || cargado->mbr_partitions[partitionIndex].part_s <= 0
        || cargado->mbr_partitions[partitionIndex].part_type != 'P') {
        return false;
    }
    MBR mbr = *cargado;
    auto& particion = mbr.mbr_partitions[partitionIndex];
    particion.part_status = '0';
    particion.part_correlative = 0;
    std::fill(std::begin(particion.part_id), std::end(particion.part_id), '\0');
    std::fstream disco(path, std::ios::binary | std::ios::in | std::ios::out);
    return disco && escribir(disco, 0, &mbr, sizeof(mbr));
}
