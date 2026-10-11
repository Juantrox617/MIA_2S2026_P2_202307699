#pragma once

#include "commands/command_parser.hpp"
#include "filesystem/estructuras_journal.hpp"
#include "mount/mount_manager.hpp"

#include <string>
#include <vector>

struct ResultadoJournal {
    bool success{};
    std::string message;
};

struct LecturaJournal {
    bool success{};
    std::string message;
    std::vector<Journal> registros;
};

class AdministradorJournal {
public:
    LecturaJournal leer(const MountedPartition& particion) const;
    ResultadoJournal verificarEspacio(const MountedPartition& particion) const;
    ResultadoJournal registrar(
        const MountedPartition& particion,
        const std::string& operacion,
        const std::string& ruta,
        const std::string& contenido
    ) const;
    ResultadoJournal ejecutarConsulta(
        const commands::Command& comando,
        const MountManager& montajes
    ) const;
};
