#include "explorer/explorador_discos.hpp"
#include "disk/catalogo_discos.hpp"
#include "filesystem/filesystem_manager.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>

namespace {

std::string cadena(const char* valor, std::size_t longitud) {
    return {valor, std::find(valor, valor + longitud, '\0')};
}

bool ajusteValido(char ajuste) {
    return ajuste == 'F' || ajuste == 'B' || ajuste == 'W';
}

}

DiscoExplorador ExploradorDiscos::consultar(const std::string& ruta,
    const std::vector<MountedPartition>& montajes,
    const std::optional<SessionInfo>& sesion) const {
    DiscoExplorador resultado;
    resultado.ruta = CatalogoDiscos::normalizar(ruta);
    resultado.nombre = std::filesystem::path(resultado.ruta).filename().string();
    const auto error = [&](const std::string& mensaje) {
        resultado.particiones.clear();
        resultado.message = "EXPLORER: " + mensaje;
        return resultado;
    };
    const auto mbr = DiskManager{}.readMbr(resultado.ruta);
    if (!mbr || !ajusteValido(mbr->dsk_fit)) {
        return error("el disco no está disponible o su MBR es inválido");
    }
    resultado.tamano = mbr->mbr_tamano;
    resultado.firma = mbr->mbr_dsk_signature;
    resultado.fecha = mbr->mbr_fecha_creacion;
    resultado.ajuste = mbr->dsk_fit;
    std::vector<std::pair<long long, long long>> intervalos;
    std::set<std::string> nombres;
    int extendidas = 0;
    for (const auto& particion : mbr->mbr_partitions) {
        if (particion.part_s == 0) {
            continue;
        }
        const long long fin = static_cast<long long>(particion.part_start) + particion.part_s;
        const auto nombre = cadena(particion.part_name, sizeof(particion.part_name));
        if (particion.part_s < 0 || particion.part_start < static_cast<int>(sizeof(MBR))
            || fin > mbr->mbr_tamano || (particion.part_type != 'P' && particion.part_type != 'E')
            || !ajusteValido(particion.part_fit) || nombre.empty() || !nombres.insert(nombre).second
            || (particion.part_type == 'E' && ++extendidas > 1)) {
            return error("las particiones del MBR son inválidas");
        }
        for (const auto& intervalo : intervalos) {
            if (particion.part_start < intervalo.second && fin > intervalo.first) {
                return error("las particiones del MBR se superponen");
            }
        }
        intervalos.emplace_back(particion.part_start, fin);
        ParticionExplorador entrada;
        entrada.nombre = nombre;
        entrada.inicio = particion.part_start;
        entrada.tamano = particion.part_s;
        entrada.tipo = particion.part_type;
        entrada.ajuste = particion.part_fit;
        const auto montaje = std::find_if(montajes.begin(), montajes.end(), [&](const auto& valor) {
            return CatalogoDiscos::normalizar(valor.path) == resultado.ruta && valor.name == nombre
                && valor.start == entrada.inicio && valor.size == entrada.tamano;
        });
        if (montaje != montajes.end()) {
            entrada.id = montaje->id;
            entrada.montada = true;
            const auto sb = FilesystemManager{}.readSuperblock(*montaje);
            entrada.tipoSistema = sb ? sb->s_filesystem_type : 0;
            entrada.navegable = sesion && sesion->mountId == montaje->id && sb.has_value();
        }
        resultado.particiones.push_back(entrada);
        if (particion.part_type != 'E') {
            continue;
        }
        std::ifstream disco(resultado.ruta, std::ios::binary);
        long long posicion = particion.part_start;
        while (true) {
            if (posicion < particion.part_start || posicion + static_cast<long long>(sizeof(EBR)) > fin) {
                return error("la cadena EBR está fuera de la partición extendida");
            }
            EBR ebr{};
            disco.seekg(posicion);
            if (!disco.read(reinterpret_cast<char*>(&ebr), sizeof(ebr)) || ebr.part_s < 0) {
                return error("no fue posible leer una cadena EBR válida");
            }
            const long long inicio = posicion + sizeof(EBR);
            const long long final = inicio + ebr.part_s;
            if (ebr.part_start != inicio || final > fin || !ajusteValido(ebr.part_fit)) {
                return error("la partición lógica tiene límites o ajuste inválidos");
            }
            if (ebr.part_s > 0) {
                ParticionExplorador logica;
                logica.nombre = cadena(ebr.part_name, sizeof(ebr.part_name));
                if (logica.nombre.empty() || !nombres.insert(logica.nombre).second) {
                    return error("la partición lógica tiene un nombre inválido o repetido");
                }
                logica.padre = nombre;
                logica.inicio = ebr.part_start;
                logica.tamano = ebr.part_s;
                logica.tipo = 'L';
                logica.ajuste = ebr.part_fit;
                resultado.particiones.push_back(logica);
            }
            if (ebr.part_next == -1) {
                break;
            }
            if (ebr.part_next < final || ebr.part_next + static_cast<long long>(sizeof(EBR)) > fin) {
                return error("la cadena EBR contiene un ciclo, superposición o enlace inválido");
            }
            posicion = ebr.part_next;
        }
    }
    resultado.disponible = true;
    return resultado;
}
