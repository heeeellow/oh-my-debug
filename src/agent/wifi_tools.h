#pragma once
#include "toolbox.h"
namespace testtools::agent {
bool wifiAvailable();
JsonValue wifiStatus(const std::string& interface);
BoardTestRunResult runWifi(const BoardTestRunRequest&, const std::atomic_bool&);
} // namespace testtools::agent
