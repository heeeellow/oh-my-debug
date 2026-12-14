#include "core/device/loader_support.h"
#include <algorithm>
#include <sstream>
#include <vector>

namespace testtools {
const std::string& loaderProbeScript()
{
    static const std::string script = R"SH(echo OMD_LOADER_V2
sdk=
if [ -x /system/bin/getprop ]; then sdk=$(/system/bin/getprop ro.build.version.sdk) || exit 1; fi
case "$sdk" in
 ''|*[!0-9]*)
  PATH=/usr/sbin:/usr/bin:/sbin:/bin
  uid=$(id -u) || exit 1
  if [ "$uid" != 0 ]; then
   echo LINUX_ROOT_REQUIRED
  elif [ "$(cat /proc/1/comm 2>/dev/null)" = systemd ] && command -v systemctl >/dev/null 2>&1; then
   if systemctl --no-pager --help 2>/dev/null | grep -q -- '--reboot-argument='; then
    echo LINUX_SYSTEMCTL
   else
    reboot_target=$(readlink -f "$(command -v reboot)" 2>/dev/null)
    systemctl_target=$(readlink -f "$(command -v systemctl)" 2>/dev/null)
    if [ -n "$reboot_target" ] && [ "$reboot_target" = "$systemctl_target" ]; then
     echo LINUX_REBOOT
    else
     echo LINUX_UNSUPPORTED
    fi
   fi
  elif command -v rk-reboot >/dev/null 2>&1; then
   echo LINUX_RK_REBOOT
  else
   echo LINUX_UNSUPPORTED
  fi
  ;;
 *) echo ANDROID_ADB ;;
esac
echo PLATFORM
tr '\000' '\n' < /sys/firmware/devicetree/base/compatible || exit 1
echo ENDPLATFORM
n=0
for d in /sys/bus/platform/drivers/syscon-reboot-mode/*; do
 [ -d "$d/of_node" ] || continue
 n=$((n+1)); [ "$n" -le 16 ] || exit 1
 echo NODE
 tr '\000' '\n' < "$d/of_node/compatible" || exit 1
 echo MAGIC
 if [ -e "$d/of_node/mode-loader" ]; then od -An -tx1 "$d/of_node/mode-loader" || exit 1; fi
 echo ENDNODE
done
echo END)SH";
    return script;
}
LoaderSupport parseLoaderProbe(const std::string& output)
{
    const LoaderSupport invalid{LoaderSupportState::Unknown, "Loader 检查结果不完整", output.substr(0, 16384)};
    if (output.size() > 16384 || output.find('\0') != std::string::npos) return invalid;
    std::istringstream input(output); std::vector<std::string> lines; std::string line;
    while (std::getline(input, line)) {
        while (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() > 512 || lines.size() >= 256) return invalid;
        lines.push_back(line);
    }
    std::size_t i = 0;
    auto take = [&](const char* value) { return i < lines.size() && lines[i++] == value; };
    if (!take("OMD_LOADER_V2") || i == lines.size()) return invalid;
    const auto& methodName = lines[i++];
    if (!take("PLATFORM")) return invalid;
    bool rockchip = false; int platforms = 0;
    while (i < lines.size() && lines[i] != "ENDPLATFORM") {
        if (lines[i].rfind("rockchip,", 0) == 0) rockchip = true;
        ++i; ++platforms;
    }
    if (!platforms || !take("ENDPLATFORM")) return invalid;
    int nodes = 0, confirmed = 0;
    while (i < lines.size() && lines[i] == "NODE") {
        ++i; if (++nodes > 16) return invalid;
        bool compatible = false;
        while (i < lines.size() && lines[i] != "MAGIC") {
            if (lines[i] == "syscon-reboot-mode") compatible = true;
            ++i;
        }
        if (!take("MAGIC")) return invalid;
        std::string magic;
        while (i < lines.size() && lines[i] != "ENDNODE") { magic += lines[i++] + " "; }
        if (!take("ENDNODE")) return invalid;
        std::istringstream bytes(magic); std::string token, compact;
        while (bytes >> token) compact += token;
        // BSP BOOT_BL_DOWNLOAD = REBOOT_FLAG(0x5242c300) + 1, DT big endian.
        if (compatible && compact == "5242c301") ++confirmed;
    }
    if (!take("END") || i != lines.size()) return invalid;
    if (!rockchip || confirmed != 1)
        return {LoaderSupportState::Unsupported, "未识别到固件的 Loader 重启接口", output};

    LoaderMethod method;
    if (methodName == "ANDROID_ADB") method = LoaderMethod::AndroidAdb;
    else if (methodName == "LINUX_SYSTEMCTL") method = LoaderMethod::LinuxSystemctl;
    else if (methodName == "LINUX_REBOOT") method = LoaderMethod::LinuxReboot;
    else if (methodName == "LINUX_RK_REBOOT") method = LoaderMethod::LinuxRockchipReboot;
    else if (methodName == "LINUX_ROOT_REQUIRED")
        return {LoaderSupportState::Unsupported, "Linux 进入 Loader 需要 Root 权限", output};
    else if (methodName == "LINUX_UNSUPPORTED")
        return {LoaderSupportState::Unsupported, "未找到支持 Loader 参数的 Linux 重启命令", output};
    else return invalid;
    return {LoaderSupportState::Supported, "Loader 可用", output, method};
}
} // namespace testtools
