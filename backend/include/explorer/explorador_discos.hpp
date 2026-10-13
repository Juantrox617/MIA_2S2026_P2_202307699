#pragma once

#include "auth/session.hpp"
#include "explorer/estructuras_explorador.hpp"
#include "mount/mount_manager.hpp"

#include <optional>

class ExploradorDiscos {
public:
    DiscoExplorador consultar(const std::string& ruta,
        const std::vector<MountedPartition>& montajes,
        const std::optional<SessionInfo>& sesion) const;
};
