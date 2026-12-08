#include "toolbox_contract.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <random>
#include <sstream>
#include <regex>

namespace testtools {
bool convertRockchipGpio(const std::string& input, RockchipGpioNumber& result, std::string& error)
{
    std::string value;
    for (const unsigned char c : input) if (!std::isspace(c)) value.push_back(static_cast<char>(std::toupper(c)));
    if (value.size() > 16) { error = "请输入 GPIO3_B4 或 108 这样的管脚号"; return false; }
    std::smatch match;
    int bank = 0, offset = 0;
    if (std::regex_match(value, match, std::regex("(?:GPIO)?([0-9]{1,3})_([A-D])([0-7])"))) {
        bank = std::stoi(match[1].str()); offset = (match[2].str()[0] - 'A') * 8 + std::stoi(match[3].str());
    } else if (!value.empty() && value.size() <= 4 && std::all_of(value.begin(), value.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        const auto number = std::stoi(value); bank = number / 32; offset = number % 32;
    } else { error = "请输入 GPIO3_B4 或 108 这样的管脚号"; return false; }
    if (bank > 127) { error = "换算范围为 0–4095（bank 0–127）"; return false; }
    result.bank = bank; result.offset = offset; result.number = bank * 32 + offset;
    result.name = "GPIO" + std::to_string(bank) + "_" + static_cast<char>('A' + offset / 8) + std::to_string(offset % 8);
    error.clear(); return true;
}
bool onlyFields(const JsonValue& value, const std::vector<std::string>& fields)
{
    if (!value.isObject()) return false;
    for (const auto& item : value.objectItems())
        if (std::find(fields.begin(), fields.end(), item.first) == fields.end()) return false;
    return true;
}
std::string jsonString(const JsonValue& value, const std::string& key, const std::string& fallback)
{
    const auto* v = value.find(key);
    return v && v->isString() ? v->stringValue() : fallback;
}
std::int64_t jsonInteger(const JsonValue& value, const std::string& key, std::int64_t fallback)
{
    const auto* v = value.find(key);
    return v && v->isInt64() ? v->int64Value() : fallback;
}
bool jsonBoolean(const JsonValue& value, const std::string& key, bool fallback)
{
    const auto* v = value.find(key);
    return v && v->isBool() ? v->boolValue() : fallback;
}
bool validToolToken(const std::string& value)
{
    return value.size() == 32 && std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}
std::string makeToolToken()
{
    std::random_device random;
    static const char hex[] = "0123456789abcdef";
    std::string result(32, '0');
    for (auto& c : result) c = hex[random() & 15];
    return result;
}
bool validInterfaceName(const std::string& value)
{
    return !value.empty() && value.size() < 16 && value != "." && value != ".." &&
        std::all_of(value.begin(), value.end(), [](unsigned char c) {
            return std::isalnum(c) || c == '_' || c == '-' || c == '.' || c == ':';
        });
}
bool validIpv4(const std::string& value)
{
    std::istringstream stream(value);
    std::string part;
    int count = 0;
    int first = -1;
    while (std::getline(stream, part, '.')) {
        if (part.empty() || part.size() > 3 || (part.size() > 1 && part[0] == '0') ||
            !std::all_of(part.begin(), part.end(), [](unsigned char c) { return c >= '0' && c <= '9'; })) return false;
        const int octet = std::stoi(part);
        if (octet > 255) return false;
        if (count == 0) first = octet;
        ++count;
    }
    return count == 4 && value.back() != '.' && first > 0 && first < 224 && first != 127;
}
bool isToolCapability(const std::string& id)
{
    static const std::vector<std::string> ids{
        "gpio.pin.read", "gpio.pin.write", "gpio.pin.pulse", "gpio.edge.monitor", "gpio.board.read", "gpio.board.set", "network.iperf3.server", "network.ipv4.configure",
        "wlan.radio", "wlan.scan", "wlan.connect", "wlan.disconnect", "pwm.output"};
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}
bool validWifiCredential(const std::string& security, const std::string& secret)
{
    if (security == "open") return secret.empty();
    const bool safe = std::all_of(secret.begin(), secret.end(), [](unsigned char c) { return c >= 32 && c != 127; });
    if (security == "wpa3") return safe && !secret.empty() && secret.size() <= 63;
    if (security != "wpa2") return false;
    return (safe && secret.size() >= 8 && secret.size() <= 63) || (secret.size() == 64 &&
        std::all_of(secret.begin(), secret.end(), [](unsigned char c) { return std::isxdigit(c); }));
}
bool validateToolArguments(const std::string& id, const JsonValue& args, std::string& error)
{
    const auto fail = [&](const std::string& text) { error = text; return false; };
    const auto integer = [&](const char* key, std::int64_t low, std::int64_t high) {
        const auto* v = args.find(key);
        return v && v->isInt64() && v->int64Value() >= low && v->int64Value() <= high;
    };
    const auto enumeration = [&](const char* key, const std::vector<std::string>& allowed) {
        const auto* v = args.find(key);
        return v && v->isString() && std::find(allowed.begin(), allowed.end(), v->stringValue()) != allowed.end();
    };
    if (!args.isObject() || !isToolCapability(id)) return fail("unsupported tool capability");
    if (id == "pwm.output") {
        const auto chip = jsonString(args, "chip"), controller = jsonString(args, "controller");
        if (!onlyFields(args, {"chip", "controller", "channel", "frequency_hz", "duty_permille", "duration_sec"}) ||
            chip.rfind("pwmchip", 0) != 0 || chip.size() < 8 || chip.size() > 16 ||
            !std::all_of(chip.begin()+7, chip.end(), [](unsigned char c) { return c >= '0' && c <= '9'; }) ||
            controller.empty() || controller.size() > 512 || !integer("channel", 0, 4095) ||
            !integer("frequency_hz", 1, 1000000) || !integer("duty_permille", 0, 1000) || !integer("duration_sec", 1, 300))
            return fail("PWM 通道、频率、占空比或输出时长无效");
        return true;
    }
    if (id == "wlan.radio") return (onlyFields(args, {"enabled"}) && args.find("enabled") && args.find("enabled")->isBool()) || fail("WLAN 开关值无效");
    if (id.rfind("wlan.", 0) == 0) {
        const auto iface = jsonString(args, "interface");
        if (!validInterfaceName(iface) || iface.front() == '-') return fail("无线接口无效");
        if (id != "wlan.connect") return onlyFields(args, {"interface"}) || fail("无线操作参数无效");
        const auto ssid = jsonString(args, "ssid"), bssid = jsonString(args, "bssid");
        if (!onlyFields(args, {"interface", "ssid", "bssid", "security"}) || ssid.empty() || ssid.size() > 32 ||
            std::any_of(ssid.begin(), ssid.end(), [](unsigned char c) { return c < 32 || c == 127; }) ||
            bssid.size() != 17 || !enumeration("security", {"open", "wpa2", "wpa3"})) return fail("热点标识或认证方式无效");
        for (std::size_t i = 0; i < bssid.size(); ++i)
            if (i%3 == 2 ? bssid[i] != ':' : !std::isxdigit(static_cast<unsigned char>(bssid[i]))) return fail("热点 BSSID 无效");
        return true;
    }
    if (id == "gpio.board.read" || id == "gpio.board.set") {
        const bool write = id == "gpio.board.set";
        if (!validToolToken(jsonString(args, "endpoint_id")) ||
            !enumeration("adapter", {"rocktech-gpio/v1", "rk-gpio/v1"}) ||
            !onlyFields(args, write ? std::vector<std::string>{"endpoint_id", "adapter", "level"} :
                std::vector<std::string>{"endpoint_id", "adapter"}) || (write && !integer("level", 0, 1)))
            return fail("invalid board GPIO endpoint or level");
        return true;
    }
    if (id == "network.ipv4.configure") {
        const auto iface = jsonString(args, "interface"), profile = jsonString(args, "profile");
        const auto mac = jsonString(args, "mac");
        bool validProfile = profile == "android-ethernet" || profile == "new-ethernet";
        if (profile.size() == 36) {
            validProfile = true;
            for (std::size_t i = 0; i < profile.size(); ++i) {
                const bool hyphen = i == 8 || i == 13 || i == 18 || i == 23;
                if (hyphen ? profile[i] != '-' : !std::isxdigit(static_cast<unsigned char>(profile[i]))) { validProfile = false; break; }
            }
        }
        if (!validInterfaceName(iface) || iface.front() == '-' || !integer("index", 1, 2147483647) ||
            !validProfile || mac.size() != 17 || !enumeration("mode", {"static", "dhcp"}))
            return fail("网口、配置标识或地址模式无效，请重新读取网口");
        for (std::size_t i = 0; i < mac.size(); ++i)
            if (i % 3 == 2 ? mac[i] != ':' : !std::isxdigit(static_cast<unsigned char>(mac[i])))
                return fail("网口 MAC 地址无效");
        std::vector<std::string> fields{"interface", "index", "mac", "profile", "mode"};
        if (jsonString(args, "mode") == "dhcp")
            return onlyFields(args, fields) || fail("DHCP 模式不能包含固定地址");
        fields.insert(fields.end(), {"address", "prefix", "gateway", "dns"});
        const auto address = jsonString(args, "address"), gateway = jsonString(args, "gateway");
        const auto* dns = args.find("dns");
        if (!onlyFields(args, fields) || !validIpv4(address) || !integer("prefix", 1, 32) ||
            !args.find("gateway") || !args.find("gateway")->isString() ||
            (!gateway.empty() && !validIpv4(gateway)) || !dns || !dns->isArray() || dns->arrayItems().size() > 2)
            return fail("请填写有效的 IPv4 地址、1–32 位前缀和最多两个 DNS 地址");
        auto number = [](const std::string& ip) {
            std::uint32_t value = 0;
            std::istringstream stream(ip);
            std::string part;
            while (std::getline(stream, part, '.')) value = (value << 8) | std::stoul(part);
            return value;
        };
        const int prefix = static_cast<int>(jsonInteger(args, "prefix"));
        const std::uint32_t mask = UINT32_MAX << (32 - prefix), ip = number(address);
        auto usable = [&](std::uint32_t value) { return prefix >= 31 || ((value & ~mask) != 0 && (value & ~mask) != ~mask); };
        if (!usable(ip)) return fail("固定 IP 不能使用子网地址或广播地址");
        if (!gateway.empty() && (address == gateway || (number(gateway) & mask) != (ip & mask) || !usable(number(gateway))))
            return fail("网关必须是本子网内与固定 IP 不同的可用地址");
        std::string previous;
        for (const auto& server : dns->arrayItems()) {
            if (!server.isString() || !validIpv4(server.stringValue()) || server.stringValue() == previous)
                return fail("DNS 地址无效或重复");
            previous = server.stringValue();
        }
        return true;
    }
    if (id == "network.iperf3.server") {
        if (!onlyFields(args, {"interface", "bind_ip", "peer_ip", "port", "duration_sec", "protocol", "parallel", "udp_bps"}) ||
            !validInterfaceName(jsonString(args, "interface")) || !validIpv4(jsonString(args, "bind_ip")) ||
            !validIpv4(jsonString(args, "peer_ip")) || !integer("port", 5201, 5210) ||
            !integer("duration_sec", 1, 60) || !enumeration("protocol", {"tcp", "udp"}) ||
            !integer("parallel", 1, 8) || !integer("udp_bps", 1000000, 1000000000))
            return fail("invalid network parameters");
        if (jsonString(args, "protocol") == "udp" && jsonInteger(args, "parallel") != 1)
            return fail("UDP requires one stream");
        return true;
    }
    const auto chip = jsonString(args, "chip");
    if (chip.size() < 9 || chip.size() > 13 || chip.rfind("gpiochip", 0) != 0 ||
        !std::all_of(chip.begin() + 8, chip.end(), [](unsigned char c) { return c >= '0' && c <= '9'; }) ||
        !integer("offset", 0, 4095)) return fail("invalid GPIO identity");
    std::vector<std::string> fields{"chip", "offset"};
    if (id == "gpio.pin.write") {
        fields.insert(fields.end(), {"level", "hold_sec", "drive"});
        if (!integer("level", 0, 1) || !integer("hold_sec", 1, 300)) return fail("invalid output parameters");
    } else if (id == "gpio.pin.pulse") {
        fields.insert(fields.end(), {"idle_level", "pulse_level", "pulse_ms", "drive"});
        if (!integer("idle_level", 0, 1) || !integer("pulse_level", 0, 1) || !integer("pulse_ms", 10, 10000) ||
            jsonInteger(args, "idle_level") == jsonInteger(args, "pulse_level")) return fail("invalid pulse parameters");
    } else if (id == "gpio.edge.monitor") {
        fields.insert(fields.end(), {"edge", "duration_sec"});
        if (!enumeration("edge", {"rising", "falling", "both"}) || !integer("duration_sec", 1, 300))
            return fail("invalid monitor parameters");
    }
    if ((id == "gpio.pin.write" || id == "gpio.pin.pulse") &&
        !enumeration("drive", {"push_pull", "open_drain", "open_source"})) return fail("invalid drive mode");
    if (!onlyFields(args, fields)) return fail("unexpected GPIO parameter");
    return true;
}
} // namespace testtools
