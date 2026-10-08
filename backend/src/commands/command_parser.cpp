#include "commands/command_parser.hpp"

#include <cctype>
#include <unordered_set>

namespace commands {
namespace {

bool isSpace(char value) {
    return std::isspace(static_cast<unsigned char>(value)) != 0;
}

void skipSpaces(std::string_view line, std::size_t& cursor) {
    while (cursor < line.size() && isSpace(line[cursor])) {
        ++cursor;
    }
}

}

std::string lower(std::string_view value) {
    std::string result;
    result.reserve(value.size());
    for (const char character : value) {
        result.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(character))));
    }
    return result;
}

ParsedLine parseLine(std::string_view line, std::size_t lineNumber) {
    ParsedLine result;
    result.text = std::string(line);
    result.command.line = lineNumber;
    std::size_t cursor = 0;
    skipSpaces(line, cursor);

    if (cursor == line.size()) {
        return result;
    }
    if (line[cursor] == '#') {
        result.kind = ParsedLine::Kind::Comment;
        return result;
    }

    const std::size_t commandStart = cursor;
    while (cursor < line.size() && !isSpace(line[cursor])) {
        ++cursor;
    }
    result.command.name = lower(line.substr(commandStart, cursor - commandStart));
    result.kind = ParsedLine::Kind::Command;
    std::unordered_set<std::string> parameterNames;

    while (cursor < line.size()) {
        skipSpaces(line, cursor);
        if (cursor == line.size()) {
            break;
        }
        if (line[cursor] != '-') {
            result.kind = ParsedLine::Kind::Error;
            result.text = "Se esperaba un parámetro iniciado con '-'";
            return result;
        }

        ++cursor;
        const std::size_t nameStart = cursor;
        while (cursor < line.size() && !isSpace(line[cursor]) && line[cursor] != '=') {
            ++cursor;
        }
        if (cursor == nameStart) {
            result.kind = ParsedLine::Kind::Error;
            result.text = "El nombre del parámetro está vacío";
            return result;
        }

        Parameter parameter;
        parameter.name = lower(line.substr(nameStart, cursor - nameStart));
        if (!parameterNames.insert(parameter.name).second) {
            result.kind = ParsedLine::Kind::Error;
            result.text = "El parámetro -" + parameter.name + " está repetido";
            return result;
        }

        if (cursor < line.size() && line[cursor] == '=') {
            ++cursor;
            std::string value;
            if (cursor < line.size() && line[cursor] == '"') {
                ++cursor;
                while (cursor < line.size() && line[cursor] != '"') {
                    value.push_back(line[cursor++]);
                }
                if (cursor == line.size()) {
                    result.kind = ParsedLine::Kind::Error;
                    result.text = "Las comillas del parámetro -" + parameter.name + " no están cerradas";
                    return result;
                }
                ++cursor;
                if (cursor < line.size() && !isSpace(line[cursor])) {
                    result.kind = ParsedLine::Kind::Error;
                    result.text = "Existe texto después del valor de -" + parameter.name;
                    return result;
                }
            } else {
                const std::size_t valueStart = cursor;
                while (cursor < line.size() && !isSpace(line[cursor])) {
                    ++cursor;
                }
                value = std::string(line.substr(valueStart, cursor - valueStart));
            }
            if (value.empty()) {
                result.kind = ParsedLine::Kind::Error;
                result.text = "El parámetro -" + parameter.name + " tiene un valor vacío";
                return result;
            }
            parameter.value = std::move(value);
        }

        result.command.parameters.push_back(std::move(parameter));
    }

    return result;
}

std::vector<ParsedLine> parseScript(std::string_view script) {
    std::vector<ParsedLine> result;
    std::size_t start = 0;
    std::size_t lineNumber = 1;

    while (start <= script.size()) {
        const std::size_t end = script.find('\n', start);
        std::string_view line = end == std::string_view::npos
            ? script.substr(start)
            : script.substr(start, end - start);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        result.push_back(parseLine(line, lineNumber++));
        if (end == std::string_view::npos) {
            break;
        }
        start = end + 1;
    }

    return result;
}

}
