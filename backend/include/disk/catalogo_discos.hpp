#pragma once

#include <string>
#include <vector>

class CatalogoDiscos {
public:
    explicit CatalogoDiscos(std::string archivo = "");
    bool registrar(const std::string& ruta);
    bool eliminar(const std::string& ruta);
    bool contiene(const std::string& ruta) const;
    const std::vector<std::string>& rutas() const;
    static std::string normalizar(const std::string& ruta);

private:
    bool guardar() const;
    std::string archivo_;
    std::vector<std::string> rutas_;
};
