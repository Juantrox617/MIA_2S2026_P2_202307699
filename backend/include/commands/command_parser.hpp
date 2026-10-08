#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace commands {

struct Parameter {
    std::string name;
    std::optional<std::string> value;
};

struct Command {
    std::string name;
    std::vector<Parameter> parameters;
    std::size_t line{};
};

struct ParsedLine {
    enum class Kind { Empty, Comment, Command, Error };

    Kind kind{Kind::Empty};
    Command command;
    std::string text;
};

std::string lower(std::string_view value);
ParsedLine parseLine(std::string_view line, std::size_t lineNumber);
std::vector<ParsedLine> parseScript(std::string_view script);

}
