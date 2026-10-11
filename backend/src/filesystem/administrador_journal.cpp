#include "filesystem/administrador_journal.hpp"
#include "filesystem/filesystem_manager.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>

namespace {

std::string cadenaFija(const char* datos, std::size_t longitud) {
    return std::string(datos, std::find(datos, datos + longitud, '\0'));
}

std::string textoVisible(const std::string& valor) {
    std::ostringstream salida;
    for (unsigned char caracter : valor) {
        if (caracter == '\n') {
            salida << "\\n";
        } else if (caracter == '\r') {
            salida << "\\r";
        } else if (caracter == '\t') {
            salida << "\\t";
        } else if (caracter == '\\') {
            salida << "\\\\";
        } else if (caracter < 32 || caracter == 127) {
            salida << "\\x" << std::hex << std::setw(2) << std::setfill('0')
                << static_cast<int>(caracter) << std::dec;
        } else {
            salida << static_cast<char>(caracter);
        }
    }
    return salida.str();
}

std::string fechaVisible(float valor) {
    const auto fecha = static_cast<std::time_t>(valor);
    std::tm calendario{};
    if (!localtime_r(&fecha, &calendario)) {
        return "Fecha inválida";
    }
    std::ostringstream salida;
    salida << std::put_time(&calendario, "%d/%m/%Y %H:%M:%S");
    return salida.str();
}

}

LecturaJournal AdministradorJournal::leer(const MountedPartition& particion) const {
    const auto superbloque = FilesystemManager{}.readSuperblock(particion);
    if (!superbloque) {
        return {false, "JOURNALING: la partición no contiene un sistema de archivos válido", {}};
    }
    if (superbloque->s_filesystem_type != 3) {
        return {false, "JOURNALING: la partición EXT2 no tiene journal", {}};
    }

    std::ifstream disco(particion.path, std::ios::binary);
    disco.seekg(static_cast<std::streamoff>(particion.start) + sizeof(Superblock));
    std::array<Journal, capacidadJournal> entradas{};
    if (!disco.read(reinterpret_cast<char*>(entradas.data()), sizeof(entradas))) {
        return {false, "JOURNALING: no fue posible leer los registros", {}};
    }

    LecturaJournal resultado{true, "", {}};
    bool espacioVacio = false;
    for (const auto& entrada : entradas) {
        if (entrada.j_count == 0) {
            espacioVacio = true;
            continue;
        }
        const double fecha = entrada.j_content.i_date;
        if (espacioVacio || entrada.j_count != static_cast<int>(resultado.registros.size()) + 1
            || entrada.j_content.i_operation[0] == '\0'
            || !std::isfinite(fecha) || fecha <= 0
            || fecha > 253402300799.0
            || static_cast<long double>(fecha) > std::numeric_limits<std::time_t>::max()) {
            return {false, "JOURNALING: se encontraron registros corruptos", {}};
        }
        resultado.registros.push_back(entrada);
    }
    return resultado;
}

ResultadoJournal AdministradorJournal::verificarEspacio(const MountedPartition& particion) const {
    const auto lectura = leer(particion);
    if (!lectura.success) {
        return {false, lectura.message};
    }
    if (lectura.registros.size() >= static_cast<std::size_t>(capacidadJournal)) {
        return {false, "JOURNALING: el journal está lleno; la operación no se ejecutó"};
    }
    std::fstream disco(particion.path, std::ios::binary | std::ios::in | std::ios::out);
    if (!disco) {
        return {false, "JOURNALING: no fue posible abrir el journal para escritura"};
    }
    return {true, ""};
}

ResultadoJournal AdministradorJournal::registrar(
    const MountedPartition& particion,
    const std::string& operacion,
    const std::string& ruta,
    const std::string& contenido
) const {
    if (operacion.empty() || operacion.size() > sizeof(Information::i_operation)
        || operacion.find('\0') != std::string::npos) {
        return {false, "JOURNALING: el nombre de la operación es inválido"};
    }
    const auto lectura = leer(particion);
    if (!lectura.success) {
        return {false, lectura.message};
    }
    if (lectura.registros.size() >= static_cast<std::size_t>(capacidadJournal)) {
        return {false, "JOURNALING: no hay espacio para otro registro"};
    }

    Journal entrada{};
    entrada.j_count = static_cast<int>(lectura.registros.size()) + 1;
    std::memcpy(entrada.j_content.i_operation, operacion.data(), operacion.size());
    std::memcpy(entrada.j_content.i_path, ruta.data(),
        std::min(ruta.size(), sizeof(entrada.j_content.i_path)));
    std::memcpy(entrada.j_content.i_content, contenido.data(),
        std::min(contenido.size(), sizeof(entrada.j_content.i_content)));
    entrada.j_content.i_date = static_cast<float>(std::time(nullptr));

    std::fstream disco(particion.path, std::ios::binary | std::ios::in | std::ios::out);
    const std::streamoff posicion = static_cast<std::streamoff>(particion.start)
        + sizeof(Superblock)
        + static_cast<std::streamoff>(lectura.registros.size()) * sizeof(Journal);
    disco.seekp(posicion);
    disco.write(reinterpret_cast<const char*>(&entrada), sizeof(entrada));
    disco.flush();
    if (!disco.good()) {
        return {false, "JOURNALING: no fue posible guardar la operación"};
    }

    std::string aviso;
    if (ruta.size() > sizeof(entrada.j_content.i_path)) {
        aviso = "JOURNALING: la ruta del registro se limitó a 32 bytes";
    }
    if (contenido.size() > sizeof(entrada.j_content.i_content)) {
        if (!aviso.empty()) {
            aviso += '\n';
        }
        aviso += "JOURNALING: el contenido del registro se limitó a 64 bytes";
    }
    return {true, aviso};
}

ResultadoJournal AdministradorJournal::ejecutarConsulta(
    const commands::Command& comando,
    const MountManager& montajes
) const {
    if (comando.name != "journaling") {
        return {false, "JOURNALING: el comando recibido no es válido"};
    }
    std::string id;
    for (const auto& parametro : comando.parameters) {
        if (parametro.name != "id") {
            return {false, "JOURNALING: el parámetro -" + parametro.name + " no es reconocido"};
        }
        if (!parametro.value) {
            return {false, "JOURNALING: el parámetro -id requiere un valor"};
        }
        id = *parametro.value;
    }
    if (id.empty()) {
        return {false, "JOURNALING: falta el parámetro obligatorio -id"};
    }
    const auto particion = montajes.findById(id);
    if (!particion) {
        return {false, "JOURNALING: no existe una partición montada con el id indicado"};
    }
    const auto lectura = leer(*particion);
    if (!lectura.success) {
        return {false, lectura.message};
    }
    if (lectura.registros.empty()) {
        return {true, "JOURNALING: no hay operaciones registradas"};
    }

    std::ostringstream salida;
    salida << "JOURNALING: " << lectura.registros.size() << " de " << capacidadJournal
        << " registros\nN.º | Operación | Ruta | Contenido | Fecha y hora";
    for (const auto& entrada : lectura.registros) {
        const auto& informacion = entrada.j_content;
        salida << '\n' << entrada.j_count << " | "
            << textoVisible(cadenaFija(informacion.i_operation, sizeof(informacion.i_operation)))
            << " | " << textoVisible(cadenaFija(informacion.i_path, sizeof(informacion.i_path)))
            << " | " << textoVisible(cadenaFija(informacion.i_content, sizeof(informacion.i_content)))
            << " | " << fechaVisible(informacion.i_date);
    }
    return {true, salida.str()};
}
