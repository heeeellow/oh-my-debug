#pragma once
#include "toolbox.h"
#include <filesystem>
namespace testtools::agent {
class PwmTools {
  public:
    explicit PwmTools(std::filesystem::path sysRoot = "/sys") : root_(std::move(sysRoot)) {}
    bool available() const;
    JsonValue inventory() const;
    BoardTestRunResult output(const BoardTestRunRequest&, const std::atomic_bool&) const;

  private:
    std::filesystem::path root_;
};
} // namespace testtools::agent
