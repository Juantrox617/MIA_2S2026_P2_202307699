#include <crow.h>
#include <crow/middlewares/cors.h>

#include "commands/command_executor.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>

namespace {

std::optional<std::string> identificadorConsulta(const crow::request& solicitud) {
    const auto claves = solicitud.url_params.keys();
    if (claves.size() != 1 || claves.front() != "id"
        || solicitud.url_params.get_list("id", false).size() != 1) {
        return std::nullopt;
    }
    const char* id = solicitud.url_params.get("id");
    if (!id || !*id) {
        return std::nullopt;
    }
    return std::string(id);
}

std::string fechaUtc(float valor) {
    const auto fecha = static_cast<std::time_t>(valor);
    std::tm calendario{};
    if (!gmtime_r(&fecha, &calendario)) {
        return "";
    }
    std::ostringstream salida;
    salida << std::put_time(&calendario, "%Y-%m-%dT%H:%M:%SZ");
    return salida.str();
}

std::string campoJournal(const char* datos, std::size_t longitud) {
    return {datos, std::find(datos, datos + longitud, '\0')};
}

crow::json::wvalue bitmapJson(const std::string& datos) {
    crow::json::wvalue respuesta;
    respuesta["data"] = datos;
    respuesta["total"] = static_cast<int>(datos.size());
    respuesta["used"] = static_cast<int>(std::count(datos.begin(), datos.end(), '1'));
    respuesta["free"] = static_cast<int>(std::count(datos.begin(), datos.end(), '0'));
    respuesta["nul"] = static_cast<int>(std::count(datos.begin(), datos.end(), '\0'));
    return respuesta;
}

crow::response respuestaSesion(const commands::ResultadoSesion& resultado, crow::status estado) {
    crow::json::wvalue respuesta;
    respuesta["success"] = resultado.success;
    respuesta["message"] = resultado.message;
    respuesta["authenticated"] = resultado.sesion.has_value();
    respuesta["session"] = nullptr;
    if (resultado.sesion) {
        const auto& sesion = *resultado.sesion;
        respuesta["session"]["uid"] = sesion.uid;
        respuesta["session"]["gid"] = sesion.gid;
        respuesta["session"]["user"] = sesion.user;
        respuesta["session"]["group"] = sesion.group;
        respuesta["session"]["mount_id"] = sesion.mountId;
    }
    crow::response respuestaHttp(estado, respuesta);
    respuestaHttp.set_header("Cache-Control", "no-store");
    return respuestaHttp;
}

}

int main() {
    int puerto = 18080;
    if (const char* valorPuerto = std::getenv("PORT"); valorPuerto && *valorPuerto) {
        const std::string textoPuerto(valorPuerto);
        const auto resultado = std::from_chars(
            textoPuerto.data(),
            textoPuerto.data() + textoPuerto.size(),
            puerto
        );
        if (resultado.ec != std::errc{}
            || resultado.ptr != textoPuerto.data() + textoPuerto.size()
            || puerto < 1 || puerto > 65535) {
            std::cerr << "Error: PORT debe ser un entero entre 1 y 65535.\n";
            return 1;
        }
    }

    crow::App<crow::CORSHandler> app;
    commands::CommandExecutor executor;

    const char* origenConfigurado = std::getenv("FRONTEND_ORIGIN");
    const std::string origenFrontend = origenConfigurado && *origenConfigurado
        ? origenConfigurado
        : "http://localhost:5173";

    app.get_middleware<crow::CORSHandler>()
        .global()
        .origin(origenFrontend)
        .methods(
            crow::HTTPMethod::GET,
            crow::HTTPMethod::POST,
            crow::HTTPMethod::OPTIONS
        )
        .headers("Content-Type");

    CROW_ROUTE(app, "/api/health")([] {
        crow::json::wvalue response;
        response["status"] = "ok";
        response["service"] = "extreamfs-backend";
        return response;
    });

    CROW_ROUTE(app, "/api/session")([&executor](const crow::request& solicitud) {
        if (!solicitud.url_params.keys().empty()) {
            return respuestaSesion({false, "SESSION: esta consulta no acepta parámetros",
                executor.consultarSesion()}, crow::status::BAD_REQUEST);
        }
        return respuestaSesion({true, "", executor.consultarSesion()}, crow::status::OK);
    });

    CROW_ROUTE(app, "/api/login")
        .methods(crow::HTTPMethod::POST)([&executor](const crow::request& solicitud) {
            const auto error = [&](const std::string& mensaje) {
                return respuestaSesion({false, "LOGIN: " + mensaje, executor.consultarSesion()},
                    crow::status::BAD_REQUEST);
            };
            if (!solicitud.url_params.keys().empty()) {
                return error("envía las credenciales únicamente en el cuerpo JSON");
            }
            const auto cuerpo = crow::json::load(solicitud.body);
            if (!cuerpo || cuerpo.t() != crow::json::type::Object || cuerpo.size() != 3) {
                return error("se requiere un objeto JSON con user, pass e id");
            }
            for (const char* campo : {"user", "pass", "id"}) {
                if (!cuerpo.has(campo) || cuerpo[campo].t() != crow::json::type::String) {
                    return error("user, pass e id deben ser cadenas de texto");
                }
                const std::string valor = cuerpo[campo].s();
                if (valor.find_first_not_of(" \t\r\n") == std::string::npos
                    || valor.find('\0') != std::string::npos) {
                    return error("user, pass e id no pueden estar vacíos ni contener bytes NUL");
                }
            }
            const auto resultado = executor.iniciarSesion(
                cuerpo["user"].s(), cuerpo["pass"].s(), cuerpo["id"].s()
            );
            const auto estado = resultado.success ? crow::status::OK
                : resultado.sesion ? crow::status::CONFLICT : crow::status::UNAUTHORIZED;
            return respuestaSesion(resultado, estado);
        });

    CROW_ROUTE(app, "/api/logout")
        .methods(crow::HTTPMethod::POST)([&executor](const crow::request& solicitud) {
            const auto error = [&] {
                return respuestaSesion({false, "LOGOUT: esta operación no acepta parámetros",
                    executor.consultarSesion()}, crow::status::BAD_REQUEST);
            };
            if (!solicitud.url_params.keys().empty()) {
                return error();
            }
            if (solicitud.body.find_first_not_of(" \t\r\n") != std::string::npos) {
                const auto cuerpo = crow::json::load(solicitud.body);
                if (!cuerpo || cuerpo.t() != crow::json::type::Object || cuerpo.size() != 0) {
                    return error();
                }
            }
            const auto resultado = executor.cerrarSesion();
            return respuestaSesion(resultado,
                resultado.success ? crow::status::OK : crow::status::CONFLICT);
        });

    CROW_ROUTE(app, "/api/journaling")([&executor](const crow::request& solicitud) {
        crow::json::wvalue respuesta;
        const auto id = identificadorConsulta(solicitud);
        if (!id) {
            respuesta["success"] = false;
            respuesta["message"] = "JOURNALING: indica un único parámetro id no vacío";
            return crow::response(crow::status::BAD_REQUEST, respuesta);
        }
        const auto lectura = executor.consultarJournal(*id);
        respuesta["success"] = lectura.success;
        respuesta["message"] = lectura.message;
        if (!lectura.success) {
            return crow::response(crow::status::BAD_REQUEST, respuesta);
        }
        respuesta["id"] = *id;
        respuesta["count"] = static_cast<int>(lectura.registros.size());
        respuesta["capacity"] = capacidadJournal;
        respuesta["timezone"] = "UTC";
        crow::json::wvalue::list registros;
        for (const auto& entrada : lectura.registros) {
            const auto& contenido = entrada.j_content;
            crow::json::wvalue registro;
            registro["number"] = entrada.j_count;
            registro["operation"] = campoJournal(contenido.i_operation, sizeof(contenido.i_operation));
            registro["path"] = campoJournal(contenido.i_path, sizeof(contenido.i_path));
            registro["content"] = campoJournal(contenido.i_content, sizeof(contenido.i_content));
            registro["timestamp"] = static_cast<double>(contenido.i_date);
            registro["date"] = fechaUtc(contenido.i_date);
            registros.push_back(std::move(registro));
        }
        respuesta["records"] = std::move(registros);
        return crow::response(crow::status::OK, respuesta);
    });

    CROW_ROUTE(app, "/api/loss-report")([&executor](const crow::request& solicitud) {
        crow::json::wvalue respuesta;
        const auto id = identificadorConsulta(solicitud);
        if (!id) {
            respuesta["success"] = false;
            respuesta["message"] = "LOSS: indica un único parámetro id no vacío";
            return crow::response(crow::status::BAD_REQUEST, respuesta);
        }
        const auto reporte = executor.consultarPerdida(*id);
        respuesta["success"] = reporte.success;
        if (!reporte.success) {
            respuesta["message"] = reporte.message;
            return crow::response(crow::status::BAD_REQUEST, respuesta);
        }
        respuesta["id"] = reporte.id;
        respuesta["before"]["inodes"] = bitmapJson(reporte.antes.inodos);
        respuesta["before"]["blocks"] = bitmapJson(reporte.antes.bloques);
        respuesta["after"]["inodes"] = bitmapJson(reporte.despues.inodos);
        respuesta["after"]["blocks"] = bitmapJson(reporte.despues.bloques);
        return crow::response(crow::status::OK, respuesta);
    });

    CROW_ROUTE(app, "/api/commands")
        .methods(crow::HTTPMethod::POST)([&executor](const crow::request& request) {
            const auto body = crow::json::load(request.body);

            if (!body || !body.has("script") || body["script"].t() != crow::json::type::String) {
                crow::json::wvalue response;
                response["success"] = false;
                response["output"] = "Error: el campo 'script' es obligatorio.";
                return crow::response(crow::status::BAD_REQUEST, response);
            }

            const std::string script = body["script"].s();
            if (script.find_first_not_of(" \t\r\n") == std::string::npos) {
                crow::json::wvalue response;
                response["success"] = false;
                response["output"] = "Error: ingresa al menos un comando.";
                return crow::response(crow::status::BAD_REQUEST, response);
            }

            bool confirmDeletions = false;
            if (body.has("confirm_deletions")) {
                const auto type = body["confirm_deletions"].t();
                if (type != crow::json::type::True && type != crow::json::type::False) {
                    crow::json::wvalue response;
                    response["success"] = false;
                    response["output"] = "Error: 'confirm_deletions' debe ser booleano.";
                    return crow::response(crow::status::BAD_REQUEST, response);
                }
                confirmDeletions = body["confirm_deletions"].b();
            }
            const commands::ExecutionResult result = executor.executeScript(
                script, confirmDeletions
            );
            crow::json::wvalue response;
            response["success"] = result.success;
            response["output"] = result.output;
            response["requires_confirmation"] = result.requiresConfirmation;
            return crow::response(crow::status::OK, response);
        });

    app.port(static_cast<std::uint16_t>(puerto)).multithreaded().run();
}
