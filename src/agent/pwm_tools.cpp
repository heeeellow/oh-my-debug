#include "pwm_tools.h"
#include "core/toolbox/toolbox_contract.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <thread>
#ifdef __linux__
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace testtools::agent {
namespace fs = std::filesystem;
namespace {
std::string firstLine(const fs::path& path)
{
    std::ifstream input(path);
    std::string line;
    std::getline(input, line);
    return line;
}
std::string controllerId(const fs::path& chip)
{
    std::error_code ec;
    auto path = fs::canonical(chip / "device", ec);
    if (ec)
        path = fs::canonical(chip, ec);
    return ec ? std::string{} : path.generic_string();
}
using Consumers = std::map<std::pair<std::string, int>, std::string>;
Consumers consumers(const fs::path& root)
{
    std::ifstream in(root / "kernel/debug/pwm");
    Consumers result;
    std::string row, controller;
    while (std::getline(in, row)) {
        if (row.empty())
            continue;
        if (row[0] != ' ' && row[0] != '\t') {
            const auto comma = row.find(',');
            controller = fs::path(row.substr(0, comma)).filename().string();
            continue;
        }
        const auto number = row.find("pwm-"), start = row.find('('), end = row.find(')');
        if (number == row.npos || start == row.npos || end <= start || end == row.npos)
            continue;
        auto owner = row.substr(start + 1, end - start - 1);
        const auto first = owner.find_first_not_of(" \t");
        owner = first == owner.npos
                    ? ""
                    : owner.substr(first, owner.find_last_not_of(" \t") - first + 1);
        if (owner == "(null" || owner == "null")
            owner.clear();
        if (owner.empty() && row.find("requested", end) == row.npos &&
            row.find("enabled", end) == row.npos)
            continue;
        int channel = -1;
        std::istringstream(row.substr(number + 4)) >> channel;
        if (channel >= 0)
            result[{controller, channel}] = owner.empty() ? "内核驱动" : owner;
    }
    return result;
}
#ifdef __linux__
class Directory {
  public:
    explicit Directory(const fs::path& path)
        : fd(::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC))
    {
        if (fd < 0)
            throw std::runtime_error("PWM 控制器已离线或不可访问");
    }
    ~Directory()
    {
        ::close(fd);
    }
    Directory(const Directory&) = delete;
    void write(const std::string& name, const std::string& value) const
    {
        const int attr = ::openat(fd, name.c_str(), O_WRONLY | O_CLOEXEC);
        if (attr < 0)
            throw std::runtime_error("无法打开 PWM " + name + "：" + std::strerror(errno));
        const auto count = ::write(attr, value.data(), value.size());
        const int err = errno;
        ::close(attr);
        if (count != static_cast<ssize_t>(value.size()))
            throw std::runtime_error("PWM " + name + " 写入失败：" + std::strerror(err));
    }
    std::string read(const std::string& name) const
    {
        const int attr = ::openat(fd, name.c_str(), O_RDONLY | O_CLOEXEC);
        if (attr < 0)
            return {};
        char buf[64]{};
        auto count = ::read(attr, buf, sizeof(buf) - 1);
        ::close(attr);
        if (count <= 0)
            return {};
        std::string value(buf, count);
        return value.substr(0, value.find_first_of("\r\n"));
    }
    int fd;
};
#endif
} // namespace
bool PwmTools::available() const
{
    std::error_code error;
    return fs::is_directory(root_ / "class/pwm", error);
}
JsonValue PwmTools::inventory() const
{
    JsonValue::Array rows;
    std::error_code error;
    const auto usage = consumers(root_);
    for (const auto& entry : fs::directory_iterator(root_ / "class/pwm", error)) {
        const auto chip = entry.path().filename().string(), identity = controllerId(entry.path());
        if (chip.rfind("pwmchip", 0) != 0 || identity.empty())
            continue;
        int count = 0;
        std::istringstream(firstLine(entry.path() / "npwm")) >> count;
        for (int channel = 0; channel < std::min(count, 4096) && rows.size() < 1024; ++channel) {
            const auto dir = entry.path() / ("pwm" + std::to_string(channel));
            const bool exported = fs::is_directory(dir, error);
            const auto used = usage.find({fs::path(identity).filename().string(), channel});
            std::string reason = used != usage.end() ? used->second
                                 : exported          ? "已由用户空间导出"
                                                     : "";
#ifdef __linux__
            if (reason.empty() && ::access((entry.path() / "export").c_str(), W_OK) != 0)
                reason = "没有输出权限";
#endif
            rows.push_back(
                JsonValue::object({{"chip", JsonValue(chip)},
                                   {"channel", JsonValue(channel)},
                                   {"controller", JsonValue(identity)},
                                   {"name", JsonValue(fs::path(identity).filename().string())},
                                   {"available", JsonValue(reason.empty())},
                                   {"reason", JsonValue(reason)},
                                   {"period_ns", JsonValue(firstLine(dir / "period"))},
                                   {"duty_ns", JsonValue(firstLine(dir / "duty_cycle"))},
                                   {"enable", JsonValue(firstLine(dir / "enable"))}}));
        }
    }
    return JsonValue::object({{"schema", JsonValue("pwm.inventory/v1")},
                              {"channels", JsonValue::array(std::move(rows))}});
}
BoardTestRunResult PwmTools::output(const BoardTestRunRequest& request,
                                    const std::atomic_bool& cancel) const
{
    BoardTestRunResult result;
    result.provider = {"agent_native", "pwm_sysfs", 1};
    result.observationSchema = "pwm.output/v1";
    result.observations = JsonValue::object();
#ifdef __linux__
    const auto& args = request.toolbox->arguments;
    try {
        std::string error;
        if (!validateToolArguments("pwm.output", args, error))
            throw std::runtime_error(error);
        const auto chip = jsonString(args, "chip"), identity = jsonString(args, "controller");
        const int channel = static_cast<int>(jsonInteger(args, "channel"));
        const auto number = std::to_string(channel), prefix = "pwm" + number + "/";
        auto inventoryNow = inventory();
        const auto& channels = inventoryNow.find("channels")->arrayItems();
        auto it = std::find_if(channels.begin(), channels.end(), [&](const auto& row) {
            return jsonString(row, "chip") == chip && jsonInteger(row, "channel") == channel &&
                   jsonString(row, "controller") == identity;
        });
        if (it == channels.end() || !jsonBoolean(*it, "available"))
            throw std::runtime_error("PWM 通道已变化、被占用或无权限，请刷新");
        const auto path = root_ / "class/pwm" / chip;
        Directory handle(path);
        if (controllerId(path) != identity || cancel || request.toolbox->expired())
            throw std::runtime_error("PWM 通道已变化或请求已停止");
        const auto hz = jsonInteger(args, "frequency_hz");
        const auto period = (1000000000LL + hz / 2) / hz;
        const auto duty = (period * jsonInteger(args, "duty_permille") + 500) / 1000;
        handle.write("export", number); // EBUSY leaves the existing owner untouched.
        bool enabled = false;
        try {
            for (int attempt = 0; attempt < 30 && handle.read(prefix + "enable").empty(); ++attempt)
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            if (handle.read(prefix + "enable") != "0")
                throw std::runtime_error("导出后的 PWM 非停用状态");
            const auto oldDuty = handle.read(prefix + "duty_cycle");
            if (oldDuty.empty())
                throw std::runtime_error("无法读取 PWM 初始占空时间");
            if (std::stoll(oldDuty) > period)
                handle.write(prefix + "duty_cycle", "0");
            handle.write(prefix + "period", std::to_string(period));
            handle.write(prefix + "duty_cycle", std::to_string(duty));
            if (cancel || request.toolbox->expired())
                throw std::runtime_error("输出前已停止");
            enabled = true;
            handle.write(prefix + "enable", "1");
            const auto actualPeriod = handle.read(prefix + "period"),
                       actualDuty = handle.read(prefix + "duty_cycle");
            result.observations =
                JsonValue::object({{"period_ns", JsonValue(actualPeriod)},
                                   {"duty_ns", JsonValue(actualDuty)},
                                   {"polarity", JsonValue(handle.read(prefix + "polarity"))}});
            if (actualPeriod != std::to_string(period) || actualDuty != std::to_string(duty) ||
                handle.read(prefix + "enable") != "1")
                throw std::runtime_error("PWM 参数或使能读回不一致");
            request.toolbox->update("pwm_output", result.observations);
            const auto end = std::chrono::steady_clock::now() +
                             std::chrono::seconds(jsonInteger(args, "duration_sec"));
            while (std::chrono::steady_clock::now() < end && !cancel && !request.toolbox->expired())
                std::this_thread::sleep_for(std::chrono::milliseconds(25));
        } catch (const std::exception& e) {
            error = e.what();
        }
        request.toolbox->update("releasing");
        try {
            if (enabled) {
                handle.write(prefix + "enable", "0");
                if (handle.read(prefix + "enable") != "0")
                    throw std::runtime_error("PWM 停止状态未确认");
            }
        } catch (const std::exception& e) {
            error += std::string(" ") + e.what();
        }
        try {
            handle.write("unexport", number);
            result.observations.objectItems()["released"] = JsonValue(true);
        } catch (const std::exception& e) {
            error += std::string(" ") + e.what();
        }
        if (!error.empty())
            throw std::runtime_error(error);
        result.cancelled = cancel.load();
        result.timedOut = !cancel && request.toolbox->expired();
        result.succeeded = !result.cancelled && !result.timedOut;
        result.exitCode = result.succeeded ? 0 : 1;
        result.summary = result.timedOut ? "租约到期，已停止并释放 PWM" : "已停止并释放 PWM 通道";
    } catch (const std::exception& e) {
        result.summary = e.what();
    }
#else
    (void)request;
    (void)cancel;
    result.summary = "目标系统没有 PWM sysfs";
#endif
    return result;
}
} // namespace testtools::agent
