#include "tipe/candidate_theme.hpp"
#include "tipe/learning.hpp"

#include <cerrno>
#include <fcntl.h>
#include <filesystem>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <unistd.h>

namespace {

using tipe::CloudWorkerState;
using tipe::ModelBackend;
using tipe::painter::Theme;
namespace fs = std::filesystem;

constexpr auto usage = R"(Usage:
  tipe status
  tipe theme light|dark
  tipe model tip|local-small|cloud
  tipe cloud-key-file PATH
  tipe cloud-key-file --clear
  tipe learning pause|resume|enable|disable|clear|rollback
  tipe learning export PATH

Commands return one JSON object. Errors use stderr and a nonzero exit status.
Learning operations use the current user's data directory.
Cloud requests require the existing opt-in settings in the Fcitx environment.
)";

std::string_view model_name(ModelBackend model) {
  switch (model) {
    case ModelBackend::TiP: return "tip";
    case ModelBackend::LocalSmall: return "local-small";
    case ModelBackend::Cloud: return "cloud";
  }
  return "tip";
}

std::string_view cloud_state(CloudWorkerState state) {
  switch (state) {
    case CloudWorkerState::Disabled: return "disabled";
    case CloudWorkerState::Idle: return "idle";
    case CloudWorkerState::Sending: return "sending";
    case CloudWorkerState::Backoff: return "backoff";
    case CloudWorkerState::Paused: return "paused";
    case CloudWorkerState::Stopped: return "stopped";
  }
  return "disabled";
}

int error(const char *code, const char *message, int status = 1) {
  std::cerr << "{\"ok\":false,\"error\":\"" << code
            << "\",\"message\":\"" << message << "\"}\n";
  return status;
}

int result(bool ok, const char *reason) {
  if (!ok) return error("operation_failed", reason);
  std::cout << "{\"ok\":true}\n";
  return 0;
}

int status(const tipe::Learner &learner) {
  const auto learning = learner.status_snapshot();
  const auto cloud = learner.cloud_status();
  const auto theme = tipe::painter::read_theme() == Theme::WarmLight ? "light" : "dark";
  std::cout << std::boolalpha << "{\"ok\":true,\"schema_version\":1"
            << ",\"theme\":\"" << theme << "\""
            << ",\"model\":\"" << model_name(learner.models().configured()) << "\""
            << ",\"learning\":{\"enabled\":" << learning.enabled
            << ",\"paused\":" << learning.paused
            << ",\"has_snapshot\":" << learning.valid
            << ",\"revision\":" << learning.ack
            << ",\"observed\":" << learning.observed
            << ",\"learned\":" << learning.learned
            << ",\"model_version\":" << learning.version << "}"
            << ",\"cloud\":{\"state\":\"" << cloud_state(cloud.state) << "\""
            << ",\"key_file_configured\":" << !learner.models().cloud_api_key_path().empty()
            << ",\"queued\":" << cloud.queued
            << ",\"sent\":" << cloud.sent
            << ",\"failed\":" << cloud.failed
            << ",\"retries\":" << cloud.retries << "}}\n";
  return 0;
}

bool save_theme(std::string_view theme) {
  const auto path = tipe::painter::theme_path();
  if (path.empty()) return false;
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  if (ec) return false;
  std::string temporary = path.string() + ".XXXXXX";
  const int fd = ::mkostemp(temporary.data(), O_CLOEXEC);
  if (fd < 0) return false;
  const std::string value = std::string(theme) + '\n';
  ssize_t written;
  do {
    written = ::write(fd, value.data(), value.size());
  } while (written < 0 && errno == EINTR);
  const bool ready = written == static_cast<ssize_t>(value.size()) && ::fsync(fd) == 0;
  const bool closed = ::close(fd) == 0;
  if (ready && closed) {
    fs::rename(temporary, path, ec);
    if (!ec) return true;
  }
  fs::remove(temporary, ec);
  return false;
}

int learning_command(std::span<char *> args) {
  const std::string_view action = args[0];
  if (action == "export" && args.size() == 2) {
    tipe::Learner learner({}, tipe::LearnerMode::Control);
    return result(learner.export_data(args[1]), "Could not export learning data");
  }
  if (args.size() == 1) {
    if (action == "pause" || action == "resume") {
      tipe::Learner learner({}, tipe::LearnerMode::Control);
      return result(learner.pause(action == "pause"), "Learning state change was not acknowledged");
    }
    if (action == "enable" || action == "disable") {
      tipe::Learner learner({}, tipe::LearnerMode::Control);
      return result(learner.set_enabled(action == "enable"), "Learning state change was not acknowledged");
    }
    if (action == "clear" || action == "rollback") {
      tipe::Learner learner({}, tipe::LearnerMode::Control);
      if (action == "clear") return result(learner.clear(), "Clear was not acknowledged");
      return result(learner.rollback(), "No previous model was restored");
    }
  }
  return error("invalid_arguments", "See tipe help", 2);
}

int run(std::span<char *> args) {
  if (args.empty() || (args.size() == 1 &&
      (std::string_view(args[0]) == "help" || std::string_view(args[0]) == "--help"))) {
    std::cout << usage;
    return 0;
  }
  const std::string_view command = args[0];
  if (command == "status" && args.size() == 1)
    return status(tipe::Learner({}, tipe::LearnerMode::Control));
  if (command == "learning" && args.size() >= 2) return learning_command(args.subspan(1));
  if (args.size() == 2) {
    const std::string_view value = args[1];
    if (command == "theme" && (value == "light" || value == "dark"))
      return result(save_theme(value), "Could not save candidate theme");
    if (command == "model") {
      for (const auto backend : {ModelBackend::TiP, ModelBackend::LocalSmall, ModelBackend::Cloud}) {
        if (value == model_name(backend))
          return result(tipe::ModelSettings().configure(backend), "Could not save model setting");
      }
    }
    if (command == "cloud-key-file" && !value.empty()) {
      if (value != "--clear" && !fs::path(value).is_absolute())
        return error("invalid_arguments", "Use an absolute key-file path or --clear", 2);
      return result(tipe::ModelSettings().set_cloud_api_key_path(
                        value == "--clear" ? std::string{} : std::string(value)),
                    "Could not save key-file setting");
    }
  }
  return error("invalid_arguments", "See tipe help", 2);
}

}  // namespace

int main(int argc, char **argv) {
  try {
    return run({argv + 1, static_cast<size_t>(argc - 1)});
  } catch (const std::exception &) {
    return error("operation_failed", "Could not access TiPE settings");
  }
}
