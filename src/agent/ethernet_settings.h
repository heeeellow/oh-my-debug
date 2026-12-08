#pragma once
#include "toolbox.h"
#include <filesystem>

namespace testtools::agent {
bool wirelessInterface(const std::string& name, const std::filesystem::path& netRoot = "/sys/class/net");
bool ethernetSettingsAvailable();
JsonValue ethernetDetails(const std::string& interface, const std::filesystem::path& netRoot = "/sys/class/net");
BoardTestRunResult configureEthernet(const BoardTestRunRequest& request, const std::atomic_bool& cancel,
                                    const std::filesystem::path& netRoot = "/sys/class/net");
} // namespace testtools::agent
