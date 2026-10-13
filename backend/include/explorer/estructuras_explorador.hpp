#pragma once

#include "disk/disk_structures.hpp"

#include <string>
#include <vector>

enum class ErrorExplorador { Ninguno, SinSesion, Prohibido, NoEncontrado, Invalido };

struct EntradaExplorador {
    std::string nombre;
    std::string ruta;
    int indice{};
    Inode inodo{};
    bool legible{};
};

struct ResultadoExplorador {
    bool success{};
    std::string message;
    ErrorExplorador error{ErrorExplorador::Ninguno};
    std::string id;
    int tipoSistema{};
    EntradaExplorador entrada;
    std::vector<EntradaExplorador> entradas;
    std::string contenido;
};

struct ParticionExplorador {
    std::string nombre;
    std::string padre;
    std::string id;
    int inicio{};
    int tamano{};
    char tipo{};
    char ajuste{};
    bool montada{};
    bool navegable{};
    int tipoSistema{};
};

struct DiscoExplorador {
    std::string ruta;
    std::string nombre;
    bool disponible{};
    std::string message;
    int tamano{};
    int firma{};
    std::time_t fecha{};
    char ajuste{};
    std::vector<ParticionExplorador> particiones;
};

struct ResultadoDiscos {
    bool success{};
    std::string message;
    ErrorExplorador error{ErrorExplorador::Ninguno};
    std::vector<DiscoExplorador> discos;
};
