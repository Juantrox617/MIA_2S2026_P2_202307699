#pragma once

#include "disk/disk_structures.hpp"

Partition crearParticionVacia();
MBR crearMbrInicial(int tamanioBytes, char ajuste);