#pragma once

#include "session/snapshot.hpp"
#include "web/web_share_server.hpp"

#include <string>

namespace pigeon::jni {

[[nodiscard]] std::string SerializeSnapshotJson(const pigeon::SessionSnapshot& s);
[[nodiscard]] std::string SerializeWebShareStatusJson(const pigeon::WebShareStatus& st);

} // namespace pigeon::jni
