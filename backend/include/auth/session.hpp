#pragma once

#include <string>

struct SessionInfo {
    int uid{};
    int gid{};
    std::string user;
    std::string group;
    std::string mountId;
};
