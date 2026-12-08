#include "platform_command.h"
#include <chrono>
#include <filesystem>
#include <sstream>
#include <stdexcept>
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
Strings lines(const std::string& source)
{
    Strings list;
    std::istringstream in(source);
    for (std::string line; std::getline(in, line);)
        list.push_back(line);
    return list;
}
#ifdef __linux__
using Clock = std::chrono::steady_clock;
std::string firstExecutable(std::initializer_list<const char*> paths)
{
    for (auto path : paths)
        if (::access(path, X_OK) == 0)
            return path;
    return {};
}

// Only fixed platform subcommands reach this helper. All arguments are separate execve entries.
std::string execute(const std::string& program,
                    Strings arguments,
                    const Stop& stop,
                    int seconds,
                    const std::string& classPath,
                    const std::string& input)
{
    if (program.empty())
        throw std::runtime_error("板上缺少所需的网络工具");
    if (stop && stop())
        throw std::runtime_error("操作已停止");
    arguments.insert(arguments.begin(), program);
    std::vector<char*> argv, envp;
    for (auto& arg : arguments)
        argv.push_back(arg.data());
    argv.push_back(nullptr);
    std::string locale = "LC_ALL=C", classes = "CLASSPATH=" + classPath;
    for (char** p = environ; *p; ++p)
        if (std::strncmp(*p, "LC_ALL=", 7) &&
            (classPath.empty() || std::strncmp(*p, "CLASSPATH=", 10)))
            envp.push_back(*p);
    envp.push_back(locale.data());
    if (!classPath.empty())
        envp.push_back(classes.data());
    envp.push_back(nullptr);
    int pipes[2];
    if (::pipe2(pipes, O_CLOEXEC) < 0)
        throw std::runtime_error("创建网络工具管道失败");
    int inputPipe[2];
    if (::pipe2(inputPipe, O_CLOEXEC) < 0) {
        ::close(pipes[0]);
        ::close(pipes[1]);
        throw std::runtime_error("创建输入管道失败");
    }
    // Input is bounded below PIPE_BUF; preload before fork so a cancelled child cannot cause
    // SIGPIPE.
    if (input.size() > 2048 ||
        (!input.empty() &&
         ::write(inputPipe[1], input.data(), input.size()) != static_cast<ssize_t>(input.size()))) {
        ::close(inputPipe[0]);
        ::close(inputPipe[1]);
        ::close(pipes[0]);
        ::close(pipes[1]);
        throw std::runtime_error("传递网络服务参数失败");
    }
    ::close(inputPipe[1]);
    const pid_t pid = ::fork();
    if (pid == 0) {
        ::dup2(inputPipe[0], STDIN_FILENO);
        ::close(inputPipe[0]);
        ::close(pipes[0]);
        ::dup2(pipes[1], STDOUT_FILENO);
        ::dup2(pipes[1], STDERR_FILENO);
        ::close(pipes[1]);
        ::execve(program.c_str(), argv.data(), envp.data());
        ::_exit(127);
    }
    ::close(pipes[1]);
    ::close(inputPipe[0]);
    if (pid < 0) {
        ::close(pipes[0]);
        throw std::runtime_error("启动网络工具失败");
    }
    ::fcntl(pipes[0], F_SETFL, O_NONBLOCK);
    const auto deadline = Clock::now() + std::chrono::seconds(seconds);
    std::string out, failure;
    int status = 0;
    bool reaped = false, eof = false;
    while (!eof || !reaped) {
        char data[4096];
        const auto n = ::read(pipes[0], data, sizeof(data));
        if (n > 0)
            out.append(data, n);
        else if (n == 0)
            eof = true;
        else if (errno != EAGAIN && errno != EINTR) {
            failure = "网络工具输出读取失败";
            break;
        }
        if (!reaped) {
            const auto waited = ::waitpid(pid, &status, WNOHANG);
            if (waited < 0 && errno != EINTR) {
                failure = "无法确认网络工具退出状态";
                break;
            }
            reaped = waited == pid;
        }
        if (eof && reaped)
            break;
        if (out.size() > 65536) {
            failure = "网络工具输出超过上限";
            break;
        }
        if ((stop && stop()) || Clock::now() >= deadline) {
            failure = "网络工具已停止或超时";
            break;
        }
        if (n <= 0) {
            pollfd descriptor{eof ? -1 : pipes[0], POLLIN, 0};
            ::poll(&descriptor, 1, 25);
        }
    }
    ::close(pipes[0]);
    if (!reaped) {
        ::kill(pid, SIGKILL);
        while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
    }
    if (!failure.empty())
        throw std::runtime_error(failure);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        throw std::runtime_error(!input.empty() || out.empty()
                                     ? "系统拒绝操作，请检查认证信息及服务权限"
                                     : out.substr(0, 1024));
    return out;
}
std::string networkHelperPath()
{
    std::error_code error;
    const auto exe = std::filesystem::read_symlink("/proc/self/exe", error);
    return error ? std::string{} : (exe.parent_path() / "ethernet-settings.jar").string();
}
#endif
} // namespace testtools::agent
