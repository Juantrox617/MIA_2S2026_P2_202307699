#include <crow.h>
#include <crow/middlewares/cors.h>

#include "commands/command_executor.hpp"

#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>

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
