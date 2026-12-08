#include "agent/ethernet_settings.h"
#include "agent/platform_command.h"
#include "agent/pwm_tools.h"
#include "agent/wifi_tools.h"
#include "core/toolbox/toolbox_contract.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <net/if.h>
#include <sstream>
#include <stdexcept>
#include <thread>

using namespace testtools;
using namespace testtools::agent;
namespace fs = std::filesystem;
namespace {
void check(bool ok, const char* message)
{
    if (!ok)
        throw std::runtime_error(message);
}
std::string line(const fs::path& p)
{
    std::string s;
    std::ifstream f(p);
    std::getline(f, s);
    return s;
}
std::string activeInterface = "lo";
std::string profile, active, method, address, gateway, dns;
int added = 0, modified = 0, activated = 0, scans = 0;
bool radio = false, joined = false, shared = false, rejectActivation = false, staleRead = false;
const std::string key = "fixture-private-key";
const std::string uuid = "ccadbc57-b937-44ed-98bc-d78730e14531";
} // namespace
namespace testtools::agent {
bool ToolContext::expired() const
{
    return false;
}
void ToolContext::update(const std::string&, JsonValue, const std::string&) {}
std::string firstExecutable(std::initializer_list<const char*> paths)
{
    return *paths.begin();
}
Strings lines(const std::string& s)
{
    Strings ret;
    std::istringstream f(s);
    for (std::string v; std::getline(f, v);)
        ret.push_back(v);
    return ret;
}
std::string execute(const std::string& cmd,
                    Strings args,
                    const Stop& stop,
                    int,
                    const std::string&,
                    const std::string& input)
{
    if (stop && stop())
        throw std::runtime_error("cancelled");
    auto contains = [&](std::string v) {
        return std::find(args.begin(), args.end(), v) != args.end();
    };
    auto value = [&](std::string k) {
        auto it = std::find(args.begin(), args.end(), k);
        check(it != args.end() && std::next(it) != args.end(), "missing command field");
        return *std::next(it);
    };
    check(!contains(key), "passphrase exposed in argv");
    if (cmd.find("nmcli") == cmd.npos)
        return {};
    if (contains("--active"))
        return active.empty() ? "" : active + ":" + activeInterface + "\n";
    if (contains("UUID,TYPE"))
        return profile.empty() ? ""
                               : profile + ":ethernet\n" + (shared ? uuid + ":ethernet\n" : "");
    if (contains("GENERAL.STATE"))
        return "20 (unavailable)\n";
    if (contains("connection.interface-name,802-3-ethernet.mac-address"))
        return "lo\n02:00:00:00:00:10\n";
    if (contains("ipv4.method,ipv4.addresses,ipv4.gateway,ipv4.dns,connection.type,connection."
                 "multi-connect"))
        return method + "\n" + address + "\n" + gateway + "\n" + dns +
               "\n802-3-ethernet\n0 (default)\n";
    if (contains("IP4.DNS"))
        return dns + "\n";
    if (contains("add") || contains("modify")) {
        if (contains("add")) {
            ++added;
            profile = value("connection.uuid");
            check(value("ifname") == "lo", "wrong preset interface");
        } else {
            ++modified;
            check(value("uuid") == profile, "modified other profile");
        }
        check(value("connection.autoconnect") == "yes", "preset not enabled for cable insertion");
        if (!staleRead) {
            method = value("ipv4.method");
            address = value("ipv4.addresses");
            gateway = value("ipv4.gateway");
            dns = value("ipv4.dns");
        }
        return {};
    }
    if (contains("up")) {
        ++activated;
        if (rejectActivation)
            throw std::runtime_error("activation failed");
        active = profile;
        return {};
    }
    if (args[0] == "radio") {
        if (args.size() == 2)
            return radio ? "enabled\n" : "disabled\n";
        radio = args[2] == "on";
        if (!radio)
            joined = false;
        return {};
    }
    if (contains("DEVICE,TYPE"))
        return "wlan0:wifi\n";
    if (contains("IP4.ADDRESS"))
        return {};
    if (contains("list")) {
        if (value("--rescan") == "yes")
            ++scans;
        return std::string(joined ? "*" : "") +
               ":Bench\\:5G:02\\:00\\:00\\:00\\:00\\:22:5180 MHz:75:WPA2\n";
    }
    if (contains("connect")) {
        check(input == key + "\n" && value("connect") == "02:00:00:00:00:22",
              "missing private stdin or wrong AP");
        joined = true;
        return {};
    }
    if (contains("disconnect")) {
        joined = false;
        return {};
    }
    throw std::runtime_error("unexpected system operation");
}
} // namespace testtools::agent
namespace {
BoardTestRunRequest job(std::string id, JsonValue args)
{
    BoardTestRunRequest r;
    r.capabilityId = std::move(id);
    r.toolbox = std::make_shared<ToolContext>();
    r.toolbox->arguments = std::move(args);
    return r;
}
void ethernet(const fs::path& root)
{
    fs::create_directories(root / "lo/device");
    std::ofstream(root / "lo/address") << "02:00:00:00:00:10";
    std::ofstream(root / "lo/type") << "1";
    std::ofstream(root / "lo/carrier") << "0";
    auto info = ethernetDetails("lo", root);
    check(added == 0 && modified == 0 &&
              jsonString(*info.find("settings"), "profile") == "new-ethernet",
          "inventory created a profile");
    auto args = JsonValue::object({{"interface", JsonValue("lo")},
                                   {"index", JsonValue(if_nametoindex("lo"))},
                                   {"mac", JsonValue("02:00:00:00:00:10")},
                                   {"profile", JsonValue("new-ethernet")},
                                   {"mode", JsonValue("static")},
                                   {"address", JsonValue("192.0.2.22")},
                                   {"prefix", JsonValue(24)},
                                   {"gateway", JsonValue("")},
                                   {"dns", JsonValue::array()}});
    std::atomic_bool cancel{false};
    auto run = [&] { return configureEthernet(job("network.ipv4.configure", args), cancel, root); };
    auto done = run();
    check(done.succeeded && jsonBoolean(done.observations, "waiting_for_link") && added == 1 &&
              !activated,
          "unplugged preset failed or activated interface");
    check(!run().succeeded && added == 1, "stale create duplicated profile");
    args.objectItems()["profile"] = JsonValue(profile);
    args.objectItems()["address"] = JsonValue("192.0.2.23");
    check(run().succeeded && modified == 1 && address == "192.0.2.23/24" && !activated,
          "inactive profile was not reused");
    shared = true;
    check(!run().succeeded && modified == 1, "ambiguous profiles changed");
    shared = false;
    active = profile;
    activeInterface = "eth1";
    check(!run().succeeded && modified == 1, "profile active on another interface was edited");
    active.clear();
    activeInterface = "lo";
    args.objectItems()["mac"] = JsonValue("02:00:00:00:00:11");
    check(!run().succeeded && modified == 1, "stale MAC wrote");
    args.objectItems()["mac"] = JsonValue("02:00:00:00:00:10");
    std::ofstream(root / "lo/carrier") << "1";
    check(run().succeeded && activated == 1, "connected activation missing");
    rejectActivation = true;
    done = run();
    check(!done.succeeded && jsonBoolean(done.observations, "write_attempted"),
          "partial activation reported success");
    rejectActivation = false;
    staleRead = true;
    args.objectItems()["address"] = JsonValue("192.0.2.56");
    check(!run().succeeded, "different readback reported success");
    staleRead = false;
    args.objectItems()["mode"] = JsonValue("dhcp");
    for (auto k : {"address", "prefix", "gateway", "dns"})
        args.objectItems().erase(k);
    check(run().succeeded && method == "auto" && address.empty(),
          "DHCP did not clear fixed profile");
}
void wifi()
{
    auto iface = JsonValue::object({{"interface", JsonValue("wlan0")}});
    std::atomic_bool cancel{false};
    auto run = [&](std::string cap, JsonValue args, std::string secret = {}) {
        auto r = job(cap, args);
        r.toolbox->wifiCredential = secret;
        return runWifi(r, cancel);
    };
    check(!jsonBoolean(wifiStatus(""), "radio") && scans == 0, "passive inventory sent a scan");
    check(run("wlan.radio", JsonValue::object({{"enabled", JsonValue(true)}})).succeeded,
          "radio enable failed");
    check(run("wlan.scan", iface).succeeded && scans == 1, "explicit scan missing");
    auto args = iface;
    auto& a = args.objectItems();
    a["ssid"] = JsonValue("Bench:5G");
    a["security"] = JsonValue("wpa2");
    a["bssid"] = JsonValue("02:00:00:00:00:22");
    auto done = run("wlan.connect", args, key);
    check(done.succeeded && done.summary.find("等待 IPv4") != done.summary.npos &&
              serializeJson(done.observations).find(key) == std::string::npos,
          "WLAN readback, credential privacy or DHCP pending failed");
    check(run("wlan.disconnect", iface).succeeded && !joined, "WLAN disconnect failed");
    a["ssid"] = JsonValue("changed");
    check(!run("wlan.connect", args, key).succeeded && !joined, "stale hotspot selected");
    check(run("wlan.radio", JsonValue::object({{"enabled", JsonValue(false)}})).succeeded,
          "radio disable failed");
}
void pwm(const fs::path& root)
{
    auto chip = root / "class/pwm/pwmchip0";
    fs::create_directories(chip / "device");
    fs::create_directories(root / "kernel/debug");
    std::ofstream(root / "kernel/debug/pwm")
        << "platform/device, 2 PWM devices\n pwm-1 (backlight): requested enabled\n";
    std::ofstream(chip / "npwm") << "2";
    std::ofstream(chip / "export");
    std::ofstream(chip / "unexport");
    PwmTools tools(root);
    auto inv = tools.inventory();
    auto rows = inv.find("channels")->arrayItems();
    check(rows.size() == 2 && !jsonBoolean(rows[1], "available") && line(chip / "export").empty(),
          "PWM inspection touched hardware or missed consumer");
    auto args = JsonValue::object({{"controller", *rows[0].find("controller")},
                                   {"chip", JsonValue("pwmchip0")},
                                   {"channel", JsonValue(1)},
                                   {"frequency_hz", JsonValue(1000)},
                                   {"duty_permille", JsonValue(250)},
                                   {"duration_sec", JsonValue(1)}});
    std::atomic_bool cancel{false};
    check(!tools.output(job("pwm.output", args), cancel).succeeded && line(chip / "export").empty(),
          "claimed PWM exported");
    auto run = [&](bool interrupt) {
        args.objectItems()["channel"] = JsonValue(0);
        std::ofstream(chip / "export");
        std::ofstream(chip / "unexport");
        auto io = std::async(std::launch::async,
                             [&] { return tools.output(job("pwm.output", args), cancel); });
        auto wait = [&](const fs::path& p, std::string value) {
            for (int i = 0; i < 200 && line(p) != value; ++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            return line(p) == value;
        };
        check(wait(chip / "export", "0"), "PWM export missing");
        auto ch = chip / "pwm0";
        fs::create_directory(ch);
        std::ofstream(ch / "period") << "0";
        std::ofstream(ch / "duty_cycle") << "0";
        std::ofstream(ch / "enable") << "0";
        check(wait(ch / "enable", "1") && line(ch / "period") == "1000000" &&
                  line(ch / "duty_cycle") == "250000",
              "PWM conversion or enable failed");
        if (interrupt)
            cancel = true;
        auto done = io.get();
        check(done.succeeded == !interrupt && done.cancelled == interrupt &&
                  jsonBoolean(done.observations, "released") && line(ch / "enable") == "0" &&
                  line(chip / "unexport") == "0",
              "PWM stop, timeout or release failed");
        fs::remove_all(ch);
        cancel = false;
    };
    run(false);
    run(true);
}
} // namespace
int main()
{
    const auto root = fs::temp_directory_path() / ("omd-board-io-" + makeToolToken());
    try {
        ethernet(root / "net");
        wifi();
        pwm(root / "sys");
        fs::remove_all(root);
        std::cout << "Offline Ethernet, WLAN and PWM platform fixtures passed.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        fs::remove_all(root);
        return 1;
    }
}
