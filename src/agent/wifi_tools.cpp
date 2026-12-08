#include "wifi_tools.h"
#include "core/toolbox/toolbox_contract.h"
#include "platform_command.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <stdexcept>
#include <thread>
#ifdef __linux__
#include <unistd.h>
#endif

namespace testtools::agent {
#ifdef __linux__
namespace {
using Clock = std::chrono::steady_clock;
std::string lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return text;
}
#ifdef __ANDROID__
JsonValue androidWifi(const std::string& action,
                      const JsonValue& args,
                      const std::string& credential,
                      const Stop& stop)
{
    auto input = args;
    if (!credential.empty())
        input.objectItems()["credential"] = JsonValue(credential);
    const auto text = execute("/system/bin/app_process",
                              {"/system/bin", "com.ohmydebug.WifiTools", action},
                              stop,
                              12,
                              networkHelperPath(),
                              serializeJson(input) + "\n");
    JsonValue result;
    std::string error;
    if (!parseJson(text, result, error) || !result.isObject())
        throw std::runtime_error("固件 WLAN 服务返回无效结果");
    if (const auto* failure = result.find("error"))
        throw std::runtime_error(failure->stringValue());
    return result;
}
#else
std::string nm()
{
    return firstExecutable({"/usr/bin/nmcli", "/bin/nmcli"});
}
Strings columns(const std::string& text)
{
    Strings fields(1);
    bool escape = false;
    for (char c : text) {
        if (escape) {
            fields.back() += c;
            escape = false;
        } else if (c == '\\')
            escape = true;
        else if (c == ':')
            fields.emplace_back();
        else
            fields.back() += c;
    }
    return fields;
}
std::string securityType(const std::string& flags)
{
    if (flags.empty() || flags == "--")
        return "open";
    if (flags.find("802.1X") != flags.npos || flags.find("EAP") != flags.npos ||
        flags.find("OWE") != flags.npos)
        return "unsupported";
    if (flags.find("WPA2") != flags.npos)
        return "wpa2";
    if (flags.find("WPA3") != flags.npos)
        return "wpa3";
    return "unsupported";
}
JsonValue linuxStatus(const std::string& requested, const Stop& stop, bool rescan)
{
    const auto program = nm();
    const bool radio =
        execute(program, {"radio", "wifi"}, stop).find("enabled") != std::string::npos;
    JsonValue::Array interfaces, aps, addresses;
    std::string selected, ssid, bssid;
    for (const auto& row :
         lines(execute(program, {"-t", "-f", "DEVICE,TYPE", "device", "status"}, stop))) {
        auto c = columns(row);
        if (c.size() != 2 || c[1] != "wifi" || !validInterfaceName(c[0]))
            continue;
        interfaces.emplace_back(c[0]);
        if (selected.empty() || c[0] == requested)
            selected = c[0];
    }
    if (!requested.empty() && selected != requested)
        throw std::runtime_error("所选无线网卡已消失");
    if (radio && !selected.empty()) {
        const auto scan = execute(program,
                                  {"-t",
                                   "--escape",
                                   "yes",
                                   "-f",
                                   "IN-USE,SSID,BSSID,FREQ,SIGNAL,SECURITY",
                                   "device",
                                   "wifi",
                                   "list",
                                   "ifname",
                                   selected,
                                   "--rescan",
                                   rescan ? "yes" : "no"},
                                  stop,
                                  rescan ? 18 : 4);
        for (const auto& row : lines(scan)) {
            const auto c = columns(row);
            if (c.size() != 6)
                continue;
            if (c[0] == "*") {
                ssid = c[1];
                bssid = lower(c[2]);
            }
            if (aps.size() < 192 && !c[1].empty())
                aps.push_back(JsonValue::object({{"ssid", JsonValue(c[1])},
                                                 {"bssid", JsonValue(lower(c[2]))},
                                                 {"frequency", JsonValue(c[3])},
                                                 {"signal", JsonValue(c[4] + "%")},
                                                 {"security", JsonValue(securityType(c[5]))},
                                                 {"security_label", JsonValue(c[5])}}));
        }
        for (const auto& ip :
             lines(execute(program,
                           {"--escape", "no", "-g", "IP4.ADDRESS", "device", "show", selected},
                           stop)))
            if (!ip.empty())
                addresses.emplace_back(ip);
    }
    return JsonValue::object({{"schema", JsonValue("wlan.status/v1")},
                              {"radio", JsonValue(radio)},
                              {"interfaces", JsonValue::array(std::move(interfaces))},
                              {"interface", JsonValue(selected)},
                              {"associated", JsonValue(!bssid.empty())},
                              {"ssid", JsonValue(ssid)},
                              {"bssid", JsonValue(bssid)},
                              {"ipv4", JsonValue::array(std::move(addresses))},
                              {"aps", JsonValue::array(std::move(aps))}});
}
#endif
JsonValue status(const std::string& iface, const Stop& stop)
{
#ifdef __ANDROID__
    return androidWifi("status", JsonValue::object({{"interface", JsonValue(iface)}}), {}, stop);
#else
    return linuxStatus(iface, stop, false);
#endif
}
} // namespace
#endif

bool wifiAvailable()
{
#ifdef __ANDROID__
    return ::access(networkHelperPath().c_str(), R_OK) == 0 &&
           ::access("/system/bin/app_process", X_OK) == 0;
#elif defined(__linux__)
    return !nm().empty();
#else
    return false;
#endif
}
JsonValue wifiStatus(const std::string& iface)
{
#ifdef __linux__
    return status(iface, {});
#else
    (void)iface;
    throw std::runtime_error("目标平台未提供 WLAN 服务");
#endif
}
BoardTestRunResult runWifi(const BoardTestRunRequest& request, const std::atomic_bool& cancel)
{
    BoardTestRunResult result;
    result.provider = {"agent_native", "board_wlan", 1};
    result.observationSchema = "wlan.operation/v1";
    result.observations = JsonValue::object();
#ifdef __linux__
    bool submitted = false;
    auto secret = std::move(request.toolbox->wifiCredential);
    try {
        const auto& args = request.toolbox->arguments;
        const auto& id = request.capabilityId;
        const auto iface = jsonString(args, "interface"), bssid = lower(jsonString(args, "bssid"));
        const bool radio = id == "wlan.radio", connect = id == "wlan.connect",
                   scan = id == "wlan.scan";
        const Stop stop = [&] { return cancel.load() || request.toolbox->expired(); };
        auto before = status(iface, stop);
        if (!radio && (!jsonBoolean(before, "radio") || jsonString(before, "interface") != iface))
            throw std::runtime_error("请先打开 WLAN 并重新选择无线接口");
        if (connect) {
            const auto* aps = before.find("aps");
            if (!aps ||
                std::none_of(
                    aps->arrayItems().begin(), aps->arrayItems().end(), [&](const auto& ap) {
                        return lower(jsonString(ap, "bssid")) == bssid &&
                               jsonString(ap, "ssid") == jsonString(args, "ssid") &&
                               jsonString(ap, "security") == jsonString(args, "security");
                    }))
                throw std::runtime_error("热点已变化，请重新扫描并选择");
        }
        request.toolbox->update(scan ? "wifi_scanning" : connect ? "wifi_connecting" : "applying");
        if (stop())
            throw std::runtime_error("操作已停止");
        submitted = true;
#ifdef __ANDROID__
        androidWifi(id.substr(5), args, secret, stop);
#else
        if (radio)
            execute(nm(), {"radio", "wifi", jsonBoolean(args, "enabled") ? "on" : "off"}, stop);
        else if (scan)
            linuxStatus(iface, stop, true);
        else if (connect)
            execute(nm(),
                    {"--ask", "--wait", "22", "device", "wifi", "connect", bssid, "ifname", iface},
                    stop,
                    25,
                    {},
                    secret.empty() ? "" : secret + "\n");
        else
            execute(nm(), {"--wait", "8", "device", "disconnect", iface}, stop, 10);
#endif
        secret.clear();
        const auto end = Clock::now() + std::chrono::seconds(connect ? 18 : 8);
        bool verified = false;
        do {
            if (stop())
                throw std::runtime_error("操作已停止");
            const auto current = status(radio ? "" : iface, stop);
            const bool associated = jsonBoolean(current, "associated");
            if (radio)
                verified = jsonBoolean(current, "radio") == jsonBoolean(args, "enabled");
            else if (scan) {
#ifdef __ANDROID__
                verified =
                    jsonInteger(current, "latest_scan_us") > jsonInteger(before, "latest_scan_us");
#else
                verified = true;
#endif
            } else
                verified = connect ? associated && lower(jsonString(current, "bssid")) == bssid
                                   : !associated;
            if (verified) {
                auto& obs = result.observations.objectItems();
                for (const char* key :
                     {"interface", "radio", "associated", "ssid", "bssid", "ipv4"})
                    if (const auto* v = current.find(key))
                        obs[key] = *v;
                bool ip = current.find("ipv4") && !current.find("ipv4")->arrayItems().empty();
                result.summary =
                    radio      ? (jsonBoolean(args, "enabled") ? "WLAN 已开启" : "WLAN 已关闭")
                    : scan     ? "热点扫描已完成"
                    : !connect ? "已断开热点"
                    : ip       ? "已连接热点并取得 IPv4"
                               : "已连接热点，等待 IPv4";
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(350));
        } while (Clock::now() < end);
        if (!verified)
            throw std::runtime_error(scan ? "未收到更新的扫描结果" : "在等待时间内未确认目标状态");
        result.succeeded = true;
        result.exitCode = 0;
    } catch (const std::exception& e) {
        result.summary = std::string(e.what()) + (submitted ? "。请刷新板端状态核对" : "");
        result.cancelled = cancel.load();
        result.timedOut = !result.cancelled && request.toolbox->expired();
    }
#else
    (void)request;
    (void)cancel;
    result.summary = "目标平台未提供 WLAN 服务";
#endif
    return result;
}
} // namespace testtools::agent
