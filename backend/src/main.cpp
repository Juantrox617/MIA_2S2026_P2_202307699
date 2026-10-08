#include <crow.h>

#include "commands/command_executor.hpp"

#include <string>

int main() {
    crow::SimpleApp app;
    commands::CommandExecutor executor;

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

            const commands::ExecutionResult result = executor.executeScript(script);
            crow::json::wvalue response;
            response["success"] = result.success;
            response["output"] = result.output;
            return crow::response(crow::status::OK, response);
        });

    app.port(18080).multithreaded().run();
}
