//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/library/System.hpp"
#include <cerrno>
#include <cstdlib>
#include <sys/stat.h>
#include "script/Paths.hpp"
#include "script/Token.hpp"
using namespace fbide::script;

auto fbide::script::environmentVariable(const std::string& name) -> std::string {
#ifdef _WIN32
    // The narrow version has the system code page instead of UTF-8.
    const auto wideName = toPath(name).wstring();
    std::size_t size = 0;
    if (wideName.empty() || _wgetenv_s(&size, nullptr, 0, wideName.c_str()) != 0 || size == 0) {
        return {};
    }
    std::wstring value(size, L'\0');
    if (_wgetenv_s(&size, value.data(), value.size(), wideName.c_str()) != 0) {
        return {};
    }
    value.resize(value.find(L'\0'));
    const auto text = std::filesystem::path { value }.u8string();
    return { text.begin(), text.end() };
#else
    const auto* value = std::getenv(name.c_str());
    return value == nullptr ? std::string {} : std::string { value };
#endif
}

auto EnvironmentVariables::NameOrder::operator()(const std::string& left, const std::string& right) const -> bool {
#ifdef _WIN32
    return toLower(left) < toLower(right);
#else
    return left < right;
#endif
}

auto EnvironmentVariables::get(const std::string& name) const -> std::string {
    const auto it = m_changes.find(name);
    return it == m_changes.end() ? environmentVariable(name) : it->second;
}

auto fbide::script::describe(const std::error_code& error) -> std::string {
    static constexpr std::array kReasons {
        std::pair { std::errc::no_such_file_or_directory, std::string_view { "no such file or folder" } },
        std::pair { std::errc::file_exists, std::string_view { "it already exists" } },
        std::pair { std::errc::permission_denied, std::string_view { "access denied, or it is in use" } },
        std::pair { std::errc::operation_not_permitted, std::string_view { "access denied" } },
        std::pair { std::errc::directory_not_empty, std::string_view { "the folder isn't empty" } },
        std::pair { std::errc::not_a_directory, std::string_view { "it isn't a folder" } },
        std::pair { std::errc::is_a_directory, std::string_view { "it is a folder" } },
        std::pair { std::errc::no_space_on_device, std::string_view { "the disk is full" } },
        std::pair { std::errc::cross_device_link, std::string_view { "the new name is on another drive" } },
        std::pair { std::errc::read_only_file_system, std::string_view { "the drive is read-only" } },
        std::pair { std::errc::filename_too_long, std::string_view { "the name is too long" } },
        std::pair { std::errc::executable_format_error, std::string_view { "it isn't a program for this system" } },
        std::pair { std::errc::invalid_argument, std::string_view { "the name isn't valid" } },
    };
    for (const auto& [reason, text] : kReasons) {
        if (error == reason) {
            return std::string { text };
        }
    }
    // The text of the system can be in any language and encoding.
    return "system error " + std::to_string(error.value());
}

auto fbide::script::streamError() -> std::string {
    return errno == 0 ? "unknown reason" : describe(std::error_code { errno, std::generic_category() });
}

auto fbide::script::failure(const std::string& action, const std::string& reason, const std::int64_t code) -> Status {
    return { .code = code, .message = "Can't " + action + ": " + reason };
}

auto fbide::script::localTime(const std::time_t time) -> std::tm {
    std::tm local {};
#ifdef _WIN32
    localtime_s(&local, &time);
#else
    localtime_r(&time, &local);
#endif
    return local;
}

auto fbide::script::isFolder(const std::filesystem::path& path) -> bool {
    std::error_code error;
    return std::filesystem::is_directory(path, error);
}

auto fbide::script::pathExists(const std::filesystem::path& path) -> bool {
    std::error_code error;
    return std::filesystem::exists(std::filesystem::symlink_status(path, error));
}

auto fbide::script::lastChange(const std::filesystem::path& path) -> std::optional<std::time_t> {
    // The clock of `std::filesystem` can't be converted with all compilers yet.
#ifdef _WIN32
    struct _stat64 info {};
    const auto result = _wstat64(path.c_str(), &info);
#else
    struct stat info {};
    const auto result = stat(path.c_str(), &info);
#endif
    return result == 0 ? std::optional { static_cast<std::time_t>(info.st_mtime) } : std::nullopt;
}
