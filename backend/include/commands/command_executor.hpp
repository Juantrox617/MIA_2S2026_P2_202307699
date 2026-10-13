#pragma once

#include "disk/disk_manager.hpp"
#include "disk/catalogo_discos.hpp"
#include "explorer/estructuras_explorador.hpp"
#include "filesystem/administrador_journal.hpp"
#include "filesystem/filesystem_manager.hpp"
#include "mount/mount_manager.hpp"
#include "report/report_manager.hpp"
#include "users/user_manager.hpp"

#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace commands {

struct ExecutionResult {
    bool success{};
    std::string output;
    bool requiresConfirmation{};
};

struct ResultadoSesion {
    bool success{};
    std::string message;
    std::optional<SessionInfo> sesion;
};

class CommandExecutor {
public:
    explicit CommandExecutor(std::string archivoCatalogo = "");
    ExecutionResult executeScript(std::string_view script, bool confirmDeletions = false);
    LecturaJournal consultarJournal(const std::string& id);
    ResultadoPerdida consultarPerdida(const std::string& id);
    std::optional<SessionInfo> consultarSesion();
    ResultadoSesion iniciarSesion(const std::string& usuario, const std::string& clave,
        const std::string& id);
    ResultadoSesion cerrarSesion();
    std::vector<MountedPartition> consultarMontajes();
    ResultadoDiscos consultarDiscos();
    ResultadoDiscos consultarParticiones(const std::string& ruta);
    ResultadoExplorador explorar(const std::string& id, const std::string& ruta);

private:
    FilesystemResult ejecutarConJournal(
        const Command& comando,
        const SessionInfo& sesion,
        const std::function<FilesystemResult()>& accion
    );

    DiskManager diskManager_;
    FilesystemManager filesystemManager_;
    MountManager mountManager_;
    ReportManager reportManager_;
    UserManager userManager_;
    AdministradorJournal administradorJournal_;
    CatalogoDiscos catalogoDisc_;
    std::unordered_map<std::string, ResultadoPerdida> reportesPerdida_;
    std::mutex executionMutex_;
};

}
