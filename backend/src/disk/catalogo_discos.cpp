#include "disk/catalogo_discos.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <utility>

CatalogoDiscos::CatalogoDiscos(std::string archivo) : archivo_(std::move(archivo)) {
    if (archivo_.empty()) {
        return;
    }
    std::ifstream entrada(archivo_);
    std::string ruta;
    while (entrada >> std::quoted(ruta)) {
        if (!ruta.empty() && ruta.find('\0') == std::string::npos) {
            ruta = normalizar(ruta);
            if (std::find(rutas_.begin(), rutas_.end(), ruta) == rutas_.end()) {
                rutas_.push_back(ruta);
            }
        }
    }
}

std::string CatalogoDiscos::normalizar(const std::string& ruta) {
    std::error_code error;
    auto resultado = std::filesystem::weakly_canonical(ruta, error);
    if (!error) {
        return resultado.string();
    }
    resultado = std::filesystem::absolute(ruta, error);
    return error ? std::filesystem::path(ruta).lexically_normal().string()
        : resultado.lexically_normal().string();
}

bool CatalogoDiscos::contiene(const std::string& ruta) const {
    const auto normalizada = normalizar(ruta);
    return std::find(rutas_.begin(), rutas_.end(), normalizada) != rutas_.end();
}

bool CatalogoDiscos::registrar(const std::string& ruta) {
    if (!contiene(ruta)) {
        rutas_.push_back(normalizar(ruta));
        return guardar();
    }
    return true;
}

bool CatalogoDiscos::eliminar(const std::string& ruta) {
    const auto normalizada = normalizar(ruta);
    const auto fin = std::remove(rutas_.begin(), rutas_.end(), normalizada);
    if (fin == rutas_.end()) {
        return true;
    }
    rutas_.erase(fin, rutas_.end());
    return guardar();
}

const std::vector<std::string>& CatalogoDiscos::rutas() const {
    return rutas_;
}

bool CatalogoDiscos::guardar() const {
    if (archivo_.empty()) {
        return true;
    }
    const std::filesystem::path destino(archivo_);
    std::error_code error;
    if (!destino.parent_path().empty()) {
        std::filesystem::create_directories(destino.parent_path(), error);
        if (error) {
            return false;
        }
    }
    const std::string temporal = archivo_ + ".tmp";
    std::ofstream salida(temporal, std::ios::trunc);
    if (!salida) {
        return false;
    }
    for (const auto& ruta : rutas_) {
        salida << std::quoted(ruta) << '\n';
    }
    salida.flush();
    const bool escrito = salida.good();
    salida.close();
    if (escrito) {
        std::filesystem::rename(temporal, destino, error);
    }
    if (!escrito || error) {
        std::filesystem::remove(temporal, error);
        return false;
    }
    return true;
}
