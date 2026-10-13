#include "commands/command_executor.hpp"

#include "commands/command_parser.hpp"
#include "explorer/explorador_discos.hpp"

#include <sstream>
#include <utility>

namespace commands {

CommandExecutor::CommandExecutor(std::string archivoCatalogo)
    : catalogoDisc_(std::move(archivoCatalogo)) {}

std::vector<MountedPartition> CommandExecutor::consultarMontajes() {
    const std::lock_guard<std::mutex> lock(executionMutex_);
    return mountManager_.listarMontajes();
}

ResultadoDiscos CommandExecutor::consultarDiscos() {
    const std::lock_guard<std::mutex> lock(executionMutex_);
    ResultadoDiscos resultado;
    if (!userManager_.activeSession()) {
        resultado.error = ErrorExplorador::SinSesion;
        resultado.message = "EXPLORER: debe iniciar sesión para consultar los discos";
        return resultado;
    }
    const ExploradorDiscos explorador;
    for (const auto& ruta : catalogoDisc_.rutas()) {
        resultado.discos.push_back(explorador.consultar(ruta, mountManager_.listarMontajes(),
            userManager_.activeSession()));
    }
    resultado.success = true;
    return resultado;
}

ResultadoDiscos CommandExecutor::consultarParticiones(const std::string& ruta) {
    const std::lock_guard<std::mutex> lock(executionMutex_);
    ResultadoDiscos resultado;
    if (!userManager_.activeSession()) {
        resultado.error = ErrorExplorador::SinSesion;
        resultado.message = "EXPLORER: debe iniciar sesión para consultar las particiones";
        return resultado;
    }
    if (ruta.empty() || ruta.find('\0') != std::string::npos || !catalogoDisc_.contiene(ruta)) {
        resultado.error = ErrorExplorador::NoEncontrado;
        resultado.message = "EXPLORER: el disco no pertenece al catálogo del proyecto";
        return resultado;
    }
    auto disco = ExploradorDiscos{}.consultar(ruta, mountManager_.listarMontajes(), userManager_.activeSession());
    if (!disco.disponible) {
        resultado.error = ErrorExplorador::Invalido;
        resultado.message = disco.message;
        return resultado;
    }
    resultado.discos.push_back(std::move(disco));
    resultado.success = true;
    return resultado;
}

ResultadoExplorador CommandExecutor::explorar(const std::string& id, const std::string& ruta) {
    const std::lock_guard<std::mutex> lock(executionMutex_);
    const auto& sesion = userManager_.activeSession();
    if (!sesion) {
        ResultadoExplorador resultado;
        resultado.error = ErrorExplorador::SinSesion;
        resultado.message = "EXPLORER: debe iniciar sesión para explorar archivos";
        return resultado;
    }
    const auto particion = mountManager_.findById(id);
    if (!particion) {
        ResultadoExplorador resultado;
        resultado.error = ErrorExplorador::NoEncontrado;
        resultado.message = "EXPLORER: no existe una partición montada con el id indicado";
        return resultado;
    }
    return filesystemManager_.explorar(*particion, *sesion, ruta);
}

std::optional<SessionInfo> CommandExecutor::consultarSesion() {
    const std::lock_guard<std::mutex> lock(executionMutex_);
    return userManager_.activeSession();
}

ResultadoSesion CommandExecutor::iniciarSesion(
    const std::string& usuario,
    const std::string& clave,
    const std::string& id
) {
    const std::lock_guard<std::mutex> lock(executionMutex_);
    Command comando;
    comando.name = "login";
    comando.parameters = {{"user", usuario}, {"pass", clave}, {"id", id}};
    const auto resultado = userManager_.execute(comando, mountManager_, filesystemManager_);
    return {resultado.success, resultado.message, userManager_.activeSession()};
}

ResultadoSesion CommandExecutor::cerrarSesion() {
    const std::lock_guard<std::mutex> lock(executionMutex_);
    Command comando;
    comando.name = "logout";
    const auto resultado = userManager_.execute(comando, mountManager_, filesystemManager_);
    return {resultado.success, resultado.message, userManager_.activeSession()};
}

LecturaJournal CommandExecutor::consultarJournal(const std::string& id) {
    const std::lock_guard<std::mutex> lock(executionMutex_);
    if (id.empty()) {
        return {false, "JOURNALING: falta el identificador de la partición", {}};
    }
    const auto particion = mountManager_.findById(id);
    if (!particion) {
        return {false, "JOURNALING: no existe una partición montada con el id indicado", {}};
    }
    return administradorJournal_.leer(*particion);
}

ResultadoPerdida CommandExecutor::consultarPerdida(const std::string& id) {
    const std::lock_guard<std::mutex> lock(executionMutex_);
    const auto particion = mountManager_.findById(id);
    if (particion) {
        const auto reporte = reportesPerdida_.find(particion->id);
        if (reporte != reportesPerdida_.end()) {
            return reporte->second;
        }
    }
    ResultadoPerdida resultado;
    resultado.message = id.empty() ? "LOSS: falta el identificador de la partición"
        : !particion ? "LOSS: no existe una partición montada con el id indicado"
        : "LOSS: no hay un reporte de pérdida disponible para esta partición";
    return resultado;
}

FilesystemResult CommandExecutor::ejecutarConJournal(
    const Command& comando,
    const SessionInfo& sesion,
    const std::function<FilesystemResult()>& accion
) {
    const auto particion = mountManager_.findById(sesion.mountId);
    if (!particion) {
        return accion();
    }
    const auto superbloque = filesystemManager_.readSuperblock(*particion);
    if (!superbloque || superbloque->s_filesystem_type != 3) {
        return accion();
    }
    const auto espacio = administradorJournal_.verificarEspacio(*particion);
    if (!espacio.success) {
        return {false, espacio.message};
    }

    std::string ruta = "/users.txt";
    std::string contenido;
    for (const auto& parametro : comando.parameters) {
        if (parametro.name == "path" && parametro.value) {
            ruta = *parametro.value;
        }
    }
    if (comando.name == "remove") {
        const auto archivo = filesystemManager_.readFile(*particion, ruta);
        if (archivo.success) {
            contenido = archivo.content;
        }
    } else if (comando.name != "mkfile" && comando.name != "mkdir") {
        for (const auto& parametro : comando.parameters) {
            if (parametro.value && parametro.name != "pass" && parametro.name != "path") {
                if (!contenido.empty()) {
                    contenido += ' ';
                }
                contenido += "-" + parametro.name + "=" + *parametro.value;
            } else if (comando.name == "chown" && parametro.name == "r" && !parametro.value) {
                if (!contenido.empty()) {
                    contenido += ' ';
                }
                contenido += "-r";
            }
        }
    }

    auto resultado = accion();
    if (!resultado.success) {
        return resultado;
    }
    if (comando.name == "mkfile") {
        const auto archivo = filesystemManager_.readFile(*particion, ruta);
        if (!archivo.success) {
            resultado.message += "\nJOURNALING: la operación se ejecutó, pero no se pudo leer"
                " el contenido para registrarla";
            resultado.success = false;
            return resultado;
        }
        contenido = archivo.content;
    }

    const auto registro = administradorJournal_.registrar(
        *particion, comando.name, ruta, contenido
    );
    if (!registro.success) {
        resultado.success = false;
        resultado.message += "\nJOURNALING: la operación se ejecutó, pero no quedó registrada. "
            + registro.message;
    } else if (!registro.message.empty()) {
        resultado.message += '\n' + registro.message;
    }
    return resultado;
}

ExecutionResult CommandExecutor::executeScript(std::string_view script, bool confirmDeletions) {
    const std::lock_guard<std::mutex> lock(executionMutex_);
    const std::vector<ParsedLine> lines = parseScript(script);
    if (!confirmDeletions) {
        std::ostringstream pending;
        for (const auto& line : lines) {
            if (line.kind != ParsedLine::Kind::Command
                || !diskManager_.isPartitionDeletion(line.command)) {
                continue;
            }
            std::string name;
            std::string path;
            std::string mode;
            for (const auto& parameter : line.command.parameters) {
                if (!parameter.value) {
                    continue;
                }
                if (parameter.name == "name") {
                    name = *parameter.value;
                } else if (parameter.name == "path") {
                    path = *parameter.value;
                } else if (parameter.name == "delete") {
                    mode = commands::lower(*parameter.value);
                }
            }
            if (!name.empty() && !path.empty()) {
                pending << "\nPartición: " << name << " | Disco: " << path
                        << " | Modo: " << mode;
            }
        }
        if (!pending.str().empty()) {
            return {
                false,
                "Confirme las eliminaciones de particiones antes de ejecutar el script:"
                    + pending.str(),
                true
            };
        }
    }
    std::ostringstream output;
    bool success = true;

    for (std::size_t index = 0; index < lines.size(); ++index) {
        const ParsedLine& line = lines[index];

        if (line.kind == ParsedLine::Kind::Comment) {
            output << line.text;
        } else if (line.kind == ParsedLine::Kind::Command) {
            if (line.command.name == "mkdisk") {
                const DiskResult result = diskManager_.executeMkdisk(line.command);
                output << result.message;
                success = result.success && success;
                if (result.success) {
                    for (const auto& parametro : line.command.parameters) {
                        if (parametro.name == "path" && parametro.value && !catalogoDisc_.registrar(*parametro.value)) {
                            output << "\nCATALOGO: el disco se creó, pero no se pudo guardar su ruta";
                        }
                    }
                }
            } else if (line.command.name == "rmdisk") {
                const DiskResult result = diskManager_.executeRmdisk(line.command);
                output << result.message;
                success = result.success && success;
                if (result.success) {
                    for (const auto& parametro : line.command.parameters) {
                        if (parametro.name == "path" && parametro.value && !catalogoDisc_.eliminar(*parametro.value)) {
                            output << "\nCATALOGO: el disco se eliminó, pero no se pudo actualizar su registro";
                        }
                    }
                }
            } else if (line.command.name == "fdisk") {
                std::string path;
                std::string name;
                for (const auto& parameter : line.command.parameters) {
                    if (parameter.value && parameter.name == "path") {
                        path = *parameter.value;
                    } else if (parameter.value && parameter.name == "name") {
                        name = *parameter.value;
                    }
                }
                const DiskResult result = diskManager_.executeFdisk(
                    line.command,
                    mountManager_.isPartitionMounted(path, name),
                    confirmDeletions
                );
                output << result.message;
                success = result.success && success;
                if (result.success && !catalogoDisc_.registrar(path)) {
                    output << "\nCATALOGO: la partición se actualizó, pero no se pudo guardar la ruta del disco";
                }
            } else if (line.command.name == "mount") {
                const MountResult result = mountManager_.executeMount(line.command);
                output << result.message;
                success = result.success && success;
                if (result.success) {
                    for (const auto& parametro : line.command.parameters) {
                        if (parametro.name == "path" && parametro.value && !catalogoDisc_.registrar(*parametro.value)) {
                            output << "\nCATALOGO: el disco se montó, pero no se pudo guardar su ruta";
                        }
                    }
                }
            } else if (line.command.name == "unmount") {
                const auto session = userManager_.activeSession();
                std::string id;
                for (const auto& parameter : line.command.parameters) {
                    if (parameter.name == "id" && parameter.value) {
                        id = commands::lower(*parameter.value);
                    }
                }
                const auto particionAnterior = mountManager_.findById(id);
                const MountResult result = mountManager_.executeUnmount(line.command);
                output << result.message;
                success = result.success && success;
                if (result.success && particionAnterior) {
                    reportesPerdida_.erase(particionAnterior->id);
                }
                if (result.success && session && commands::lower(session->mountId) == id) {
                    Command logout;
                    logout.name = "logout";
                    const auto ended = userManager_.execute(
                        logout, mountManager_, filesystemManager_
                    );
                    output << '\n' << ended.message;
                }
            } else if (line.command.name == "mounted") {
                const MountResult result = mountManager_.executeMounted(line.command);
                output << result.message;
                success = result.success && success;
            } else if (line.command.name == "mkfs") {
                const FilesystemResult result = filesystemManager_.executeMkfs(
                    line.command,
                    mountManager_
                );
                output << result.message;
                success = result.success && success;
                if (result.success) {
                    for (const auto& parametro : line.command.parameters) {
                        if (parametro.name == "id" && parametro.value) {
                            const auto particion = mountManager_.findById(*parametro.value);
                            if (particion) {
                                reportesPerdida_.erase(particion->id);
                                const auto sesion = userManager_.activeSession();
                                if (sesion && commands::lower(sesion->mountId)
                                    == commands::lower(particion->id)) {
                                    Command logout;
                                    logout.name = "logout";
                                    const auto cerrado = userManager_.execute(
                                        logout, mountManager_, filesystemManager_
                                    );
                                    output << '\n' << cerrado.message;
                                }
                            }
                        }
                    }
                }
            } else if (line.command.name == "loss") {
                const auto result = filesystemManager_.executeLoss(line.command, mountManager_);
                output << result.message;
                success = result.success && success;
                if (result.success) {
                    reportesPerdida_[result.id] = result;
                    const auto sesion = userManager_.activeSession();
                    if (sesion && commands::lower(sesion->mountId) == commands::lower(result.id)) {
                        Command logout;
                        logout.name = "logout";
                        const auto cerrado = userManager_.execute(logout, mountManager_, filesystemManager_);
                        output << '\n' << cerrado.message;
                    }
                }
            } else if (line.command.name == "cat") {
                if (!userManager_.activeSession()) {
                    output << "CAT: debe iniciar sesión antes de ejecutar este comando";
                    success = false;
                } else {
                    const FilesystemResult result = filesystemManager_.executeCat(
                        line.command,
                        mountManager_,
                        *userManager_.activeSession()
                    );
                    output << result.message;
                    success = result.success && success;
                }
            } else if (line.command.name == "mkfile") {
                if (!userManager_.activeSession()) {
                    output << "MKFILE: debe iniciar sesión antes de ejecutar este comando";
                    success = false;
                } else {
                    const SessionInfo sesion = *userManager_.activeSession();
                    const FilesystemResult result = ejecutarConJournal(
                        line.command, sesion, [&] {
                            return filesystemManager_.executeMkfile(
                                line.command, mountManager_, sesion
                            );
                        }
                    );
                    output << result.message;
                    success = result.success && success;
                }
            } else if (line.command.name == "mkdir") {
                if (!userManager_.activeSession()) {
                    output << "MKDIR: debe iniciar sesión antes de ejecutar este comando";
                    success = false;
                } else {
                    const SessionInfo sesion = *userManager_.activeSession();
                    const FilesystemResult result = ejecutarConJournal(
                        line.command, sesion, [&] {
                            return filesystemManager_.executeMkdir(
                                line.command, mountManager_, sesion
                            );
                        }
                    );
                    output << result.message;
                    success = result.success && success;
                }
            } else if (line.command.name == "remove" || line.command.name == "rename"
                || line.command.name == "copy" || line.command.name == "move") {
                if (!userManager_.activeSession()) {
                    const std::string nombre = line.command.name == "remove" ? "REMOVE"
                        : line.command.name == "rename" ? "RENAME"
                        : line.command.name == "copy" ? "COPY" : "MOVE";
                    output << nombre
                        << ": debe iniciar sesión antes de ejecutar este comando";
                    success = false;
                } else {
                    const SessionInfo sesion = *userManager_.activeSession();
                    const auto result = ejecutarConJournal(line.command, sesion, [&] {
                        if (line.command.name == "remove") {
                            return filesystemManager_.executeRemove(line.command, mountManager_, sesion);
                        }
                        if (line.command.name == "rename") {
                            return filesystemManager_.executeRename(line.command, mountManager_, sesion);
                        }
                        if (line.command.name == "copy") {
                            return filesystemManager_.executeCopy(line.command, mountManager_, sesion);
                        }
                        return filesystemManager_.executeMove(line.command, mountManager_, sesion);
                    });
                    output << result.message;
                    success = result.success && success;
                }
            } else if (line.command.name == "find" || line.command.name == "chown") {
                if (!userManager_.activeSession()) {
                    output << (line.command.name == "find" ? "FIND" : "CHOWN")
                        << ": debe iniciar sesión antes de ejecutar este comando";
                    success = false;
                } else {
                    const SessionInfo sesion = *userManager_.activeSession();
                    const auto cambiarPropietario = [&]() -> FilesystemResult {
                        const auto particion = mountManager_.findById(sesion.mountId);
                        if (!particion) {
                            return {false, "CHOWN: la partición de la sesión ya no está montada"};
                        }
                        std::string usuario;
                        for (const auto& parametro : line.command.parameters) {
                            if (parametro.name == "usuario" && parametro.value) {
                                usuario = *parametro.value;
                            }
                        }
                        std::string error;
                        const auto uid = userManager_.buscarIdUsuario(
                            *particion, filesystemManager_, usuario, error
                        );
                        if (!uid) {
                            return {false, "CHOWN: " + error};
                        }
                        return filesystemManager_.executeChown(line.command, mountManager_, sesion, *uid);
                    };
                    const auto result = line.command.name == "find"
                        ? filesystemManager_.executeFind(line.command, mountManager_, sesion)
                        : ejecutarConJournal(line.command, sesion, cambiarPropietario);
                    output << result.message;
                    success = result.success && success;
                }
            } else if (line.command.name == "login" || line.command.name == "logout"
                || line.command.name == "mkgrp" || line.command.name == "rmgrp"
                || line.command.name == "mkusr" || line.command.name == "rmusr"
                || line.command.name == "chgrp") {
                const auto ejecutarUsuario = [&] {
                    const auto resultado = userManager_.execute(
                        line.command, mountManager_, filesystemManager_
                    );
                    return FilesystemResult{resultado.success, resultado.message};
                };
                const auto sesion = userManager_.activeSession();
                const auto result = sesion && line.command.name != "login"
                    && line.command.name != "logout"
                    ? ejecutarConJournal(line.command, *sesion, ejecutarUsuario)
                    : ejecutarUsuario();
                output << result.message;
                success = result.success && success;
            } else if (line.command.name == "journaling") {
                const auto result = administradorJournal_.ejecutarConsulta(
                    line.command, mountManager_
                );
                output << result.message;
                success = result.success && success;
            } else if (line.command.name == "rep") {
                const ReportResult result = reportManager_.executeRep(line.command, mountManager_);
                output << result.message;
                success = result.success && success;
            } else {
                output << "Error en línea " << line.command.line
                       << ": el comando " << line.command.name << " no es reconocido";
                success = false;
            }
        } else if (line.kind == ParsedLine::Kind::Error) {
            output << "Error en línea " << line.command.line << ": " << line.text;
            success = false;
        }

        if (index + 1 < lines.size()) {
            output << '\n';
        }
    }

    return {success, output.str()};
}

}
