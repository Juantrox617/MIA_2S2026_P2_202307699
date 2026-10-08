#include "disk/inicializador_disco.hpp"

#include <algorithm>
#include <ctime>
#include <limits>
#include <random>

Partition crearParticionVacia() {
    Partition particion{};

    particion.part_status = '0';
    particion.part_type = '\0';
    particion.part_fit = '\0';
    particion.part_start = -1;
    particion.part_s = 0;
    std::fill(std::begin(particion.part_name), std::end(particion.part_name), '\0');
    particion.part_correlative = -1;
    std::fill(std::begin(particion.part_id), std::end(particion.part_id), '\0');

    return particion;
}

MBR crearMbrInicial(int tamanioBytes, char ajuste) {
    MBR mbr{};

    std::random_device dispositivoAleatorio;
    std::mt19937 generador(dispositivoAleatorio());
    std::uniform_int_distribution<int> distribucion(
        1,
        std::numeric_limits<int>::max()
    );

    mbr.mbr_tamano = tamanioBytes;
    mbr.mbr_fecha_creacion = std::time(nullptr);
    mbr.mbr_dsk_signature = distribucion(generador);
    mbr.dsk_fit = ajuste;

    for (Partition& particion : mbr.mbr_partitions) {
        particion = crearParticionVacia();
    }

    return mbr;
}