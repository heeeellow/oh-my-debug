#include "ethernet_settings.h"
#include "platform_command.h"
#include "core/toolbox/toolbox_contract.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <thread>

#ifdef __linux__
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <net/if.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace testtools::agent {
#ifdef __linux__
namespace {
using Clock = std::chrono::steady_clock;


std::string sys(const std::filesystem::path& netRoot, const std::string& name, const char* attribute)
{
    std::ifstream in(netRoot / name / attribute);
    std::string value; std::getline(in, value); return value;
}
void requireInterface(const std::string& name)
{
    if (!validInterfaceName(name) || name.front() == '-' || !::if_nametoindex(name.c_str()))
        throw std::runtime_error("网口已消失，请刷新列表");
}
void requireIdentity(const JsonValue& args, const std::filesystem::path& netRoot)
{
    const auto name = jsonString(args, "interface");
    requireInterface(name);
    const auto base = netRoot / name;
    if (!std::filesystem::exists(base / "device") || wirelessInterface(name, netRoot) ||
        sys(netRoot, name, "type") != "1" || ::if_nametoindex(name.c_str()) != jsonInteger(args, "index") ||
        sys(netRoot, name, "address") != jsonString(args, "mac"))
        throw std::runtime_error("物理以太网口身份已变化，请重新选择");
}
JsonValue list(const Strings& items)
{
    JsonValue::Array out;
    for (const auto& item : items) if (!item.empty()) out.emplace_back(item);
    return JsonValue::array(std::move(out));
}
std::string serverList(const JsonValue& args)
{
    std::string out;
    if (const auto* servers = args.find("dns"))
        for (const auto& ip : servers->arrayItems()) { if (!out.empty()) out += ','; out += ip.stringValue(); }
    return out;
}
#ifdef __ANDROID__
JsonValue androidSettings(Strings args, const Stop& stop)
{
    args.insert(args.begin(), {"/system/bin", "com.ohmydebug.EthernetSettings"});
    const auto output = execute("/system/bin/app_process", std::move(args), stop, 5, networkHelperPath());
    JsonValue result; std::string error;
    if (!parseJson(output, result, error) || !result.isObject() || !result.find("mode"))
        throw std::runtime_error("Android 以太网服务返回了无法识别的配置");
    return result;
}
JsonValue readProfile(const std::string& name, const Stop& stop, const std::filesystem::path& netRoot)
{
    return androidSettings({"read", name}, stop);
}
#else
std::string nm() { return firstExecutable({"/usr/bin/nmcli", "/bin/nmcli"}); }
Strings activeConnections(const Stop& stop)
{
    return lines(execute(nm(), {"-t", "--escape", "no", "-f", "UUID,DEVICE", "connection", "show", "--active"}, stop));
}
std::string activeProfile(const std::string& name, const Strings& rows)
{
    std::string uuid;
    for (const auto& row : rows) {
        const auto colon = row.find(':');
        if (colon == 36 && row.substr(colon + 1) == name) uuid = row.substr(0, colon);
    }
    if (uuid.empty()) return {};
    const auto uses = std::count_if(rows.begin(), rows.end(), [&](const auto& row) { return row.rfind(uuid + ":", 0) == 0; });
    if (uses != 1) throw std::runtime_error("多个网口共用此配置，仅支持查看");
    return uuid;
}
std::string savedEthernetProfile(const std::string& name, const Stop& stop, const std::filesystem::path& netRoot)
{
    const auto state = execute(nm(), {"-g", "GENERAL.STATE", "device", "show", name}, stop);
    if (std::stoi(state) <= 10) throw std::runtime_error("该网口未由 NetworkManager 管理");
    const auto mac = sys(netRoot, name, "address");
    std::string selected;
    const auto profiles = lines(execute(nm(), {"-t", "-f", "UUID,TYPE", "connection", "show"}, stop));
    for (const auto& row : profiles) {
        const auto sep = row.find(':');
        if (sep != 36 || (row.substr(sep+1) != "ethernet" && row.substr(sep+1) != "802-3-ethernet")) continue;
        const auto uuid = row.substr(0, sep);
        const auto bind = lines(execute(nm(), {"--escape", "no", "-g", "connection.interface-name,802-3-ethernet.mac-address",
                                               "connection", "show", "uuid", uuid}, stop));
        if (bind.empty()) continue;
        auto hw = bind.size() > 1 ? bind[1] : std::string{};
        std::transform(hw.begin(), hw.end(), hw.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        if ((!bind[0].empty() && bind[0] != name) || (!hw.empty() && hw != mac) || (bind[0].empty() && hw.empty())) continue;
        if (!selected.empty()) throw std::runtime_error("有多个匹配的离线配置，请先在系统中选择配置");
        selected = uuid;
    }
    return selected;
}
JsonValue readSavedProfile(const std::string& uuid, const Stop& stop)
{
    auto fields = lines(execute(nm(), {"--escape", "no", "-g", "ipv4.method,ipv4.addresses,ipv4.gateway,ipv4.dns,connection.type,connection.multi-connect",
                                         "connection", "show", "uuid", uuid}, stop));
    if (fields.empty() || (fields[0] != "auto" && fields[0] != "manual"))
        throw std::runtime_error("当前 NetworkManager 配置模式不支持编辑");
    if (fields.size() < 6 || fields[4] != "802-3-ethernet" ||
        (fields[5].rfind("0", 0) != 0 && fields[5].rfind("1", 0) != 0 && fields[5] != "default" && fields[5] != "single"))
        throw std::runtime_error("该配置不是独占的有线连接，仅支持查看");
    fields.resize(4);
    auto dns = fields[3];
    std::replace(dns.begin(), dns.end(), ',', ' ');
    std::istringstream stream(dns);
    Strings servers;
    for (std::string ip; stream >> ip;) servers.push_back(ip);
    return JsonValue::object({{"profile", JsonValue(uuid)}, {"mode", JsonValue(fields[0] == "auto" ? "dhcp" : "static")},
        {"cidr", JsonValue(fields[1])}, {"gateway", JsonValue(fields[2])}, {"dns", list(servers)}});
}
JsonValue readProfile(const std::string& name, const Stop& stop, const std::filesystem::path& netRoot)
{
    const auto connections = activeConnections(stop);
    const auto active = activeProfile(name, connections);
    const auto uuid = active.empty() ? savedEthernetProfile(name, stop, netRoot) : active;
    if (active.empty() && !uuid.empty() && std::any_of(connections.begin(), connections.end(), [&](const auto& row) { return row.rfind(uuid + ":", 0) == 0; }))
        throw std::runtime_error("该网口的保存配置正在其他接口使用，仅支持查看");
    JsonValue result = uuid.empty() ? JsonValue::object({{"profile", JsonValue("new-ethernet")}, {"mode", JsonValue("unconfigured")}}) :
        readSavedProfile(uuid, stop);
    result.objectItems()["active"] = JsonValue(!active.empty());
    return result;
}
#endif
bool matches(const JsonValue& args, const JsonValue& saved)
{
    const auto mode = jsonString(args, "mode");
    if (jsonString(saved, "mode") != mode || jsonString(saved, "profile") != jsonString(args, "profile")) return false;
    if (mode == "dhcp") return jsonString(saved, "cidr").empty() && jsonString(saved, "gateway").empty() && serverList(saved).empty();
    return jsonString(saved, "cidr") == jsonString(args, "address") + "/" + std::to_string(jsonInteger(args, "prefix")) &&
        jsonString(saved, "gateway") == jsonString(args, "gateway") && serverList(saved) == serverList(args);
}
} // namespace
#endif

bool wirelessInterface(const std::string& name, const std::filesystem::path& netRoot)
{
#ifdef __linux__
    const auto base = netRoot / name;
    std::error_code ec;
    if (std::filesystem::exists(base/"wireless",ec) || std::filesystem::exists(base/"phy80211",ec)) return true;
    std::ifstream uevent(base/"uevent");
    for (std::string s; std::getline(uevent,s);) if (s=="DEVTYPE=wlan") return true;
#else
    (void)name;
#endif
    return false;
}
bool ethernetSettingsAvailable()
{
#ifdef __ANDROID__
    return ::access(networkHelperPath().c_str(), R_OK) == 0 && ::access("/system/bin/app_process", X_OK) == 0;
#elif defined(__linux__)
    return !nm().empty();
#else
    return false;
#endif
}

JsonValue ethernetDetails(const std::string& name, const std::filesystem::path& netRoot)
{
    auto result = JsonValue::object({{"schema", JsonValue("network.interface.details/v1")}, {"interface", JsonValue(name)}});
#ifdef __linux__
    requireInterface(name);
    auto& data = result.objectItems();
    const auto ip = firstExecutable({"/system/bin/ip", "/usr/sbin/ip", "/sbin/ip", "/usr/bin/ip", "/bin/ip"});
    try {
        const auto rows = lines(execute(ip, {"-4", "route", "show", "table", "all", "dev", name}));
        Strings gateways;
        for (const auto& row : rows) {
            std::istringstream stream(row); std::string destination, via, gateway;
            if (stream >> destination >> via >> gateway && destination == "default" && via == "via") gateways.push_back(gateway);
        }
        data["routes"] = list(rows); data["gateways"] = list(gateways);
    } catch (const std::exception& e) { data["route_error"] = JsonValue(e.what()); }
    try {
        Strings addresses;
        for (const auto& row : lines(execute(ip, {"-o", "-4", "addr", "show", "dev", name}))) {
            std::istringstream stream(row); std::string word, cidr;
            while (stream >> word) if (word == "inet" && stream >> cidr) { addresses.push_back(cidr); break; }
        }
        data["addresses"] = list(addresses);
    } catch (const std::exception& e) { data["address_error"] = JsonValue(e.what()); }
    const auto net = netRoot/name;
    std::error_code ec;
    if (!std::filesystem::exists(net/"device",ec) || wirelessInterface(name, netRoot) || sys(netRoot, name,"type")!="1") return result;
    try {
        data["settings"] = readProfile(name, {}, netRoot);
#ifndef __ANDROID__
        data["dns"] = list(lines(execute(nm(), {"-g", "IP4.DNS", "device", "show", name})));
#endif
    } catch (const std::exception& e) { data["settings_error"] = JsonValue(e.what()); }
#else
    result.objectItems()["settings_error"] = JsonValue("需要 Android 或 Linux 板端服务");
#endif
    return result;
}

BoardTestRunResult configureEthernet(const BoardTestRunRequest& request, const std::atomic_bool& cancel, const std::filesystem::path& netRoot)
{
    BoardTestRunResult result;
    result.provider = {"agent_native", "toolbox_native", 1};
    result.observationSchema = "network.ipv4.configure/v1";
    result.observations = JsonValue::object();
#ifdef __linux__
    bool submitted = false;
    try {
        const auto& args = request.toolbox->arguments;
        std::string error;
        if (!validateToolArguments(request.capabilityId, args, error)) throw std::runtime_error(error);
        const auto name = jsonString(args, "interface"), mode = jsonString(args, "mode"), profile = jsonString(args, "profile");
        const Stop stop = [&] { return cancel.load() || request.toolbox->expired(); };
        requireIdentity(args, netRoot);
        auto expected = args;
        const auto before = readProfile(name, stop, netRoot);
        result.observations.objectItems()["before"] = before;
        if (jsonString(before, "profile") != profile) throw std::runtime_error("网口配置已变化，请刷新后重试");
        const auto cidr = mode == "static" ? jsonString(args, "address") + "/" + std::to_string(jsonInteger(args, "prefix")) : "";
        requireIdentity(args, netRoot);
        if (stop()) throw std::runtime_error("配置已取消");
        request.toolbox->update("applying");
        submitted = true;
#ifdef __ANDROID__
        androidSettings({mode, name, cidr, jsonString(args, "gateway"), serverList(args)}, stop);
#else
        std::string uuid = profile;
        Strings change;
        if (profile == "new-ethernet") {
            auto suffix = sys(netRoot, name, "address");
            suffix.erase(std::remove(suffix.begin(), suffix.end(), ':'), suffix.end());
            uuid = "f1aefc20-5769-4c0a-83d2-" + suffix;
            change = {"connection", "add", "type", "ethernet", "ifname", name, "con-name", "Oh My Debug " + name,
                      "connection.uuid", uuid, "802-3-ethernet.mac-address", sys(netRoot, name, "address"),
                      "connection.autoconnect-priority", "100"};
            expected.objectItems()["profile"] = JsonValue(uuid);
        } else {
            change = {"connection", "modify", "uuid", uuid, "connection.interface-name", name};
        }
        change.insert(change.end(), {"connection.autoconnect", "yes", "ipv4.method", mode == "static" ? "manual" : "auto",
            "ipv4.addresses", cidr, "ipv4.gateway", jsonString(args, "gateway"), "ipv4.dns", serverList(args), "ipv4.ignore-auto-dns", "no"});
        execute(nm(), std::move(change), stop, 8);
        requireIdentity(args, netRoot);
        const auto current = activeProfile(name, activeConnections(stop));
        if (!current.empty() && current != uuid) throw std::runtime_error("保存后该网口的活动配置已变化");
        if (sys(netRoot, name, "carrier") == "1")
            execute(nm(), {"--wait", "12", "connection", "up", "uuid", uuid, "ifname", name}, stop, 15);
#endif
        const auto readbackDeadline = Clock::now() + std::chrono::seconds(3);
        for (;;) {
            requireIdentity(args, netRoot);
            const auto saved = readProfile(name, stop, netRoot);
            result.observations.objectItems()["readback"] = saved;
            if (matches(expected, saved)) break;
            if (stop() || Clock::now() >= readbackDeadline) throw std::runtime_error("配置读回与请求不符");
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
        result.succeeded = true; result.exitCode = 0;
        const bool waiting = sys(netRoot, name, "carrier") != "1";
        result.observations.objectItems()["waiting_for_link"] = JsonValue(waiting);
        if (waiting) result.summary = "配置已保存并读回，等待接入网线";
        else result.summary = mode == "dhcp" ? "已保存并读回 DHCP 配置，租约地址请见当前网口" : "已保存并读回固定 IPv4 配置";
    } catch (const std::exception& e) {
        result.summary = std::string(e.what()) + (submitted ? "。设置可能已生效，请刷新核对" : "");
        result.cancelled = cancel.load(); result.timedOut = request.toolbox->expired() && !result.cancelled;
    }
    result.observations.objectItems()["write_attempted"] = JsonValue(submitted);
#else
    (void)request; (void)cancel; result.summary = "需要 Android 或 Linux 板端服务";
#endif
    return result;
}
} // namespace testtools::agent
