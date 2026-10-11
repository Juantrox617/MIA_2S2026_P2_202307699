#include "users/user_manager.hpp"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

struct UserRecord {
    int id{};
    char type{};
    std::string group;
    std::string user;
    std::string password;
};

struct UsersFile {
    std::vector<UserRecord> records;
    int inodeIndex{-1};
};

UserResult userError(const std::string& command, std::string message) {
    return {false, command + ": " + std::move(message)};
}

std::string trim(std::string value) {
    const auto first = std::find_if_not(
        value.begin(),
        value.end(),
        [](unsigned char character) {
            return std::isspace(character) != 0;
        }
    );
    const auto last = std::find_if_not(
        value.rbegin(),
        value.rend(),
        [](unsigned char character) {
            return std::isspace(character) != 0;
        }
    ).base();
    if (first >= last) {
        return "";
    }
    return std::string(first, last);
}

std::vector<std::string> splitRecord(const std::string& line) {
    std::vector<std::string> fields;
    std::size_t start = 0;
    while (start <= line.size()) {
        const std::size_t end = line.find(',', start);
        fields.push_back(trim(line.substr(start, end - start)));
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    return fields;
}

std::optional<UsersFile> parseUsersFile(const FileReadResult& file) {
    UsersFile result;
    result.inodeIndex = file.inodeIndex;
    std::istringstream input(file.content);
    std::string line;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (trim(line).empty()) {
            continue;
        }

        const std::vector<std::string> fields = splitRecord(line);
        if (fields.size() != 3 && fields.size() != 5) {
            return std::nullopt;
        }
        int id = -1;
        const char* begin = fields[0].data();
        const char* end = begin + fields[0].size();
        const auto conversion = std::from_chars(begin, end, id);
        if (conversion.ec != std::errc{} || conversion.ptr != end || id < 0
            || fields[1].size() != 1) {
            return std::nullopt;
        }

        const char type = fields[1][0];
        if ((type == 'G' || type == 'g') && fields.size() == 3 && !fields[2].empty()) {
            result.records.push_back({id, 'G', fields[2], "", ""});
        } else if ((type == 'U' || type == 'u') && fields.size() == 5
            && !fields[2].empty() && !fields[3].empty()) {
            result.records.push_back({id, 'U', fields[2], fields[3], fields[4]});
        } else {
            return std::nullopt;
        }
    }
    return result;
}

std::string serializeUsersFile(const UsersFile& file) {
    std::ostringstream output;
    for (const UserRecord& record : file.records) {
        output << record.id << ',' << record.type << ',' << record.group;
        if (record.type == 'U') {
            output << ',' << record.user << ',' << record.password;
        }
        output << '\n';
    }
    return output.str();
}

std::optional<UsersFile> loadUsers(
    const MountedPartition& partition,
    const FilesystemManager& filesystemManager,
    std::string& error
) {
    const FileReadResult file = filesystemManager.readFile(partition, "/users.txt");
    if (!file.success) {
        error = file.message;
        return std::nullopt;
    }
    auto parsed = parseUsersFile(file);
    if (!parsed) {
        error = "el archivo /users.txt contiene registros inválidos";
    }
    return parsed;
}

bool validValue(const std::string& value) {
    return !trim(value).empty() && value.size() <= 10
        && value.find_first_of(",\r\n") == std::string::npos;
}

std::optional<std::unordered_map<std::string, std::string>> readParameters(
    const commands::Command& command,
    const std::unordered_set<std::string>& allowed,
    const std::string& label,
    UserResult& error
) {
    std::unordered_map<std::string, std::string> values;
    for (const commands::Parameter& parameter : command.parameters) {
        if (allowed.find(parameter.name) == allowed.end()) {
            error = userError(label, "el parámetro -" + parameter.name + " no es reconocido");
            return std::nullopt;
        }
        if (!parameter.value) {
            error = userError(label, "el parámetro -" + parameter.name + " requiere un valor");
            return std::nullopt;
        }
        values.emplace(parameter.name, *parameter.value);
    }
    for (const std::string& required : allowed) {
        if (values.find(required) == values.end()) {
            error = userError(label, "falta el parámetro obligatorio -" + required);
            return std::nullopt;
        }
    }
    return values;
}

std::optional<MountedPartition> sessionPartition(
    const std::optional<SessionInfo>& session,
    const MountManager& mountManager,
    const std::string& label,
    UserResult& error
) {
    if (!session) {
        error = userError(label, "debe iniciar sesión antes de ejecutar este comando");
        return std::nullopt;
    }
    if (session->user != "root") {
        error = userError(label, "solo el usuario root puede ejecutar este comando");
        return std::nullopt;
    }
    const auto mounted = mountManager.findById(session->mountId);
    if (!mounted) {
        error = userError(label, "la partición de la sesión ya no está montada");
        return std::nullopt;
    }
    return mounted;
}

int nextId(const UsersFile& file, char type) {
    int maximum = 0;
    int count = 0;
    for (const UserRecord& record : file.records) {
        if (record.type == type) {
            maximum = std::max(maximum, record.id);
            ++count;
        }
    }
    return std::max(maximum, count) + 1;
}

UserResult saveUsers(
    const std::string& label,
    const MountedPartition& partition,
    const UsersFile& file,
    const FilesystemManager& filesystemManager,
    const std::string& successMessage
) {
    const FilesystemResult result = filesystemManager.writeFile(
        partition,
        file.inodeIndex,
        serializeUsersFile(file)
    );
    if (!result.success) {
        return userError(label, result.message);
    }
    return {true, label + ": " + successMessage};
}

}

UserResult UserManager::execute(
    const commands::Command& command,
    const MountManager& mountManager,
    const FilesystemManager& filesystemManager
) {
    if (command.name == "login") {
        return executeLogin(command, mountManager, filesystemManager);
    }
    if (command.name == "logout") {
        return executeLogout(command);
    }
    if (command.name == "mkgrp") {
        return executeMkgrp(command, mountManager, filesystemManager);
    }
    if (command.name == "rmgrp") {
        return executeRmgrp(command, mountManager, filesystemManager);
    }
    if (command.name == "mkusr") {
        return executeMkusr(command, mountManager, filesystemManager);
    }
    if (command.name == "rmusr") {
        return executeRmusr(command, mountManager, filesystemManager);
    }
    if (command.name == "chgrp") {
        return executeChgrp(command, mountManager, filesystemManager);
    }
    return userError("USERS", "el comando recibido no es válido");
}

const std::optional<SessionInfo>& UserManager::activeSession() const {
    return session_;
}

std::optional<int> UserManager::buscarIdUsuario(
    const MountedPartition& particion,
    const FilesystemManager& sistema,
    const std::string& usuario,
    std::string& error
) const {
    if (!validValue(usuario) || usuario.find('\0') != std::string::npos) {
        error = "el nombre de usuario es inválido";
        return std::nullopt;
    }
    const auto archivo = loadUsers(particion, sistema, error);
    if (!archivo) {
        return std::nullopt;
    }
    const auto encontrado = std::find_if(archivo->records.begin(), archivo->records.end(),
        [&](const UserRecord& registro) {
            return registro.id > 0 && registro.type == 'U' && registro.user == usuario;
        });
    if (encontrado == archivo->records.end()) {
        error = "el nuevo propietario no existe o está eliminado";
        return std::nullopt;
    }
    return encontrado->id;
}

UserResult UserManager::executeLogin(
    const commands::Command& command,
    const MountManager& mountManager,
    const FilesystemManager& filesystemManager
) {
    if (session_) {
        return userError("LOGIN", "debe cerrar la sesión actual antes de iniciar otra");
    }
    UserResult error;
    const auto parameters = readParameters(command, {"user", "pass", "id"}, "LOGIN", error);
    if (!parameters) {
        return error;
    }
    const auto mounted = mountManager.findById(parameters->at("id"));
    if (!mounted) {
        return userError("LOGIN", "no existe una partición montada con el id indicado");
    }

    std::string loadError;
    const auto usersFile = loadUsers(*mounted, filesystemManager, loadError);
    if (!usersFile) {
        return userError("LOGIN", loadError);
    }

    const std::string& user = parameters->at("user");
    const auto found = std::find_if(
        usersFile->records.begin(),
        usersFile->records.end(),
        [&user](const UserRecord& record) {
            return record.id > 0 && record.type == 'U' && record.user == user;
        }
    );
    if (found == usersFile->records.end()) {
        return userError("LOGIN", "el usuario no existe");
    }
    if (found->password != parameters->at("pass")) {
        return userError("LOGIN", "autenticación fallida");
    }

    const auto group = std::find_if(
        usersFile->records.begin(),
        usersFile->records.end(),
        [&found](const UserRecord& record) {
            return record.id > 0 && record.type == 'G' && record.group == found->group;
        }
    );
    if (group == usersFile->records.end()) {
        return userError("LOGIN", "el grupo del usuario no existe o está eliminado");
    }

    session_ = SessionInfo{found->id, group->id, found->user, found->group, mounted->id};
    return {true, "LOGIN: sesión iniciada correctamente como " + found->user};
}

UserResult UserManager::executeLogout(const commands::Command& command) {
    if (!command.parameters.empty()) {
        return userError("LOGOUT", "este comando no acepta parámetros");
    }
    if (!session_) {
        return userError("LOGOUT", "no existe una sesión activa");
    }
    const std::string user = session_->user;
    session_.reset();
    return {true, "LOGOUT: sesión finalizada correctamente para " + user};
}

UserResult UserManager::executeMkgrp(
    const commands::Command& command,
    const MountManager& mountManager,
    const FilesystemManager& filesystemManager
) {
    UserResult error;
    const auto parameters = readParameters(command, {"name"}, "MKGRP", error);
    if (!parameters) {
        return error;
    }
    const std::string& name = parameters->at("name");
    if (!validValue(name)) {
        return userError("MKGRP", "el nombre debe contener entre 1 y 10 caracteres y no incluir comas");
    }
    const auto mounted = sessionPartition(session_, mountManager, "MKGRP", error);
    if (!mounted) {
        return error;
    }
    std::string loadError;
    auto usersFile = loadUsers(*mounted, filesystemManager, loadError);
    if (!usersFile) {
        return userError("MKGRP", loadError);
    }
    const bool exists = std::any_of(
        usersFile->records.begin(),
        usersFile->records.end(),
        [&name](const UserRecord& record) {
            return record.id > 0 && record.type == 'G' && record.group == name;
        }
    );
    if (exists) {
        return userError("MKGRP", "el grupo ya existe");
    }
    usersFile->records.push_back({nextId(*usersFile, 'G'), 'G', name, "", ""});
    return saveUsers("MKGRP", *mounted, *usersFile, filesystemManager, "grupo creado correctamente");
}

UserResult UserManager::executeRmgrp(
    const commands::Command& command,
    const MountManager& mountManager,
    const FilesystemManager& filesystemManager
) {
    UserResult error;
    const auto parameters = readParameters(command, {"name"}, "RMGRP", error);
    if (!parameters) {
        return error;
    }
    const auto mounted = sessionPartition(session_, mountManager, "RMGRP", error);
    if (!mounted) {
        return error;
    }
    const std::string& name = parameters->at("name");
    std::string loadError;
    auto usersFile = loadUsers(*mounted, filesystemManager, loadError);
    if (!usersFile) {
        return userError("RMGRP", loadError);
    }
    const auto found = std::find_if(
        usersFile->records.begin(),
        usersFile->records.end(),
        [&name](const UserRecord& record) {
            return record.id > 0 && record.type == 'G' && record.group == name;
        }
    );
    if (found == usersFile->records.end()) {
        return userError("RMGRP", "el grupo no existe o ya fue eliminado");
    }
    found->id = 0;
    return saveUsers("RMGRP", *mounted, *usersFile, filesystemManager, "grupo eliminado correctamente");
}

UserResult UserManager::executeMkusr(
    const commands::Command& command,
    const MountManager& mountManager,
    const FilesystemManager& filesystemManager
) {
    UserResult error;
    const auto parameters = readParameters(command, {"user", "pass", "grp"}, "MKUSR", error);
    if (!parameters) {
        return error;
    }
    for (const char* name : {"user", "pass", "grp"}) {
        if (!validValue(parameters->at(name))) {
            return userError(
                "MKUSR",
                "los valores de -user, -pass y -grp deben contener entre 1 y 10 caracteres y no incluir comas"
            );
        }
    }
    const auto mounted = sessionPartition(session_, mountManager, "MKUSR", error);
    if (!mounted) {
        return error;
    }
    std::string loadError;
    auto usersFile = loadUsers(*mounted, filesystemManager, loadError);
    if (!usersFile) {
        return userError("MKUSR", loadError);
    }

    const std::string& user = parameters->at("user");
    const std::string& group = parameters->at("grp");
    const bool groupExists = std::any_of(
        usersFile->records.begin(),
        usersFile->records.end(),
        [&group](const UserRecord& record) {
            return record.id > 0 && record.type == 'G' && record.group == group;
        }
    );
    if (!groupExists) {
        return userError("MKUSR", "el grupo no existe o está eliminado");
    }
    const bool userExists = std::any_of(
        usersFile->records.begin(),
        usersFile->records.end(),
        [&user](const UserRecord& record) {
            return record.id > 0 && record.type == 'U' && record.user == user;
        }
    );
    if (userExists) {
        return userError("MKUSR", "el usuario ya existe");
    }
    usersFile->records.push_back({
        nextId(*usersFile, 'U'),
        'U',
        group,
        user,
        parameters->at("pass")
    });
    return saveUsers("MKUSR", *mounted, *usersFile, filesystemManager, "usuario creado correctamente");
}

UserResult UserManager::executeRmusr(
    const commands::Command& command,
    const MountManager& mountManager,
    const FilesystemManager& filesystemManager
) {
    UserResult error;
    const auto parameters = readParameters(command, {"user"}, "RMUSR", error);
    if (!parameters) {
        return error;
    }
    const auto mounted = sessionPartition(session_, mountManager, "RMUSR", error);
    if (!mounted) {
        return error;
    }
    const std::string& user = parameters->at("user");
    std::string loadError;
    auto usersFile = loadUsers(*mounted, filesystemManager, loadError);
    if (!usersFile) {
        return userError("RMUSR", loadError);
    }
    const auto found = std::find_if(
        usersFile->records.begin(),
        usersFile->records.end(),
        [&user](const UserRecord& record) {
            return record.id > 0 && record.type == 'U' && record.user == user;
        }
    );
    if (found == usersFile->records.end()) {
        return userError("RMUSR", "el usuario no existe o ya fue eliminado");
    }
    found->id = 0;
    return saveUsers("RMUSR", *mounted, *usersFile, filesystemManager, "usuario eliminado correctamente");
}

UserResult UserManager::executeChgrp(
    const commands::Command& command,
    const MountManager& mountManager,
    const FilesystemManager& filesystemManager
) {
    UserResult error;
    const auto parameters = readParameters(command, {"user", "grp"}, "CHGRP", error);
    if (!parameters) {
        return error;
    }
    const auto mounted = sessionPartition(session_, mountManager, "CHGRP", error);
    if (!mounted) {
        return error;
    }
    const std::string& user = parameters->at("user");
    const std::string& group = parameters->at("grp");
    std::string loadError;
    auto usersFile = loadUsers(*mounted, filesystemManager, loadError);
    if (!usersFile) {
        return userError("CHGRP", loadError);
    }
    const bool groupExists = std::any_of(
        usersFile->records.begin(),
        usersFile->records.end(),
        [&group](const UserRecord& record) {
            return record.id > 0 && record.type == 'G' && record.group == group;
        }
    );
    if (!groupExists) {
        return userError("CHGRP", "el grupo no existe o está eliminado");
    }
    const auto found = std::find_if(
        usersFile->records.begin(),
        usersFile->records.end(),
        [&user](const UserRecord& record) {
            return record.id > 0 && record.type == 'U' && record.user == user;
        }
    );
    if (found == usersFile->records.end()) {
        return userError("CHGRP", "el usuario no existe o está eliminado");
    }
    found->group = group;
    return saveUsers("CHGRP", *mounted, *usersFile, filesystemManager, "grupo del usuario actualizado correctamente");
}
