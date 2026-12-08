#pragma once
#include <functional>
#include <initializer_list>
#include <string>
#include <vector>
namespace testtools::agent {
using Strings = std::vector<std::string>;
using Stop = std::function<bool()>;
std::string firstExecutable(std::initializer_list<const char*> paths);
std::string execute(const std::string& program,
                    Strings arguments,
                    const Stop& stop = {},
                    int seconds = 3,
                    const std::string& classPath = {},
                    const std::string& input = {});
Strings lines(const std::string& text);
std::string networkHelperPath();
} // namespace testtools::agent
