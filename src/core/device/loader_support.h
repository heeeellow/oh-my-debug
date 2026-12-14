#pragma once
#include <string>

namespace testtools {
enum class LoaderSupportState { Unknown, Checking, Supported, Unsupported, Unavailable };
enum class LoaderMethod { None, AndroidAdb, LinuxSystemctl, LinuxReboot, LinuxRockchipReboot };
struct LoaderSupport {
    LoaderSupportState state = LoaderSupportState::Unknown;
    std::string reason = "等待检查 Loader 支持情况", evidence;
    LoaderMethod method = LoaderMethod::None;
};
// Fixed, read-only probe. Never writes boot flags or requests privilege changes.
const std::string& loaderProbeScript();
LoaderSupport parseLoaderProbe(const std::string& output);
} // namespace testtools
