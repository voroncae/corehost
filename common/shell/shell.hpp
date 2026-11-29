#pragma once

#include <windows.h>
#include <shlobj.h>

#include <array>
#include <string>
#include <string_view>

#include "utility/abi_string.hpp"
#include "win32/string.hpp"

namespace shell
{
struct get_shell_result
{
    win32::u16cstring_view name;
    std::u16string path;
};

namespace details
{
// 保证路径结尾不包含反斜线
class known_folder_path
{
    PWSTR m_path = nullptr;
    size_t m_size = 0;

  public:
    explicit known_folder_path(REFKNOWNFOLDERID rfid) noexcept
    {
        if (SUCCEEDED(::SHGetKnownFolderPath(rfid, 0, nullptr, &m_path)))
            m_size = wcslen(m_path);
    }

    ~known_folder_path() noexcept
    {
        if (m_path)
            ::CoTaskMemFree(m_path);
    }

    known_folder_path(const known_folder_path &) = delete;
    known_folder_path &operator=(const known_folder_path &) = delete;

    const wchar_t *c_str() const noexcept
    {
        return m_path;
    }

    size_t size() const noexcept
    {
        return m_size;
    }

    bool empty() const noexcept
    {
        return m_path == nullptr;
    }
};
} // namespace details

// Windows 商店应用的别名是一种特殊的重分析点
inline bool file_exists(win32::u16cstring_view file_path) noexcept
{
    HANDLE hFile = ::CreateFileW(corehost::utility::as_win32_c_str(file_path), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (hFile != INVALID_HANDLE_VALUE)
    {
        ::CloseHandle(hFile);
        return true;
    }
    return false;
}

inline get_shell_result get_shell() noexcept
{
    constexpr std::u16string_view prefix = u"\\\\?\\";
    // 直接假定存在pwsh别名，因此不需要判断是否安装了包
    constexpr std::u16string_view pwsh_suffix = u"\\Microsoft\\WindowsApps\\pwsh.exe";
    constexpr std::u16string_view powershell_suffix = u"\\WindowsPowerShell\\v1.0\\powershell.exe";
    constexpr std::u16string_view cmd_exe_suffix = u"\\cmd.exe";

    details::known_folder_path local_app_data(FOLDERID_LocalAppData);
    if (!local_app_data.empty())
    {
        const std::u16string folder{corehost::utility::as_u16({local_app_data.c_str(), local_app_data.size()})};
        std::u16string pwsh_path;
        pwsh_path.reserve(prefix.size() + folder.size() + pwsh_suffix.size());
        pwsh_path.append(prefix);
        pwsh_path.append(folder);
        pwsh_path.append(pwsh_suffix);

        if (file_exists(pwsh_path))
            return {u"PowerShell", std::move(pwsh_path)};
    }

    details::known_folder_path system_dir(FOLDERID_System);
    if (system_dir.empty())
        return {};

    const std::u16string system_folder{corehost::utility::as_u16({system_dir.c_str(), system_dir.size()})};
    std::u16string powershell_path;
    powershell_path.reserve(prefix.size() + system_folder.size() + powershell_suffix.size());
    powershell_path.append(prefix);
    powershell_path.append(system_folder);
    powershell_path.append(powershell_suffix);
    if (file_exists(powershell_path))
        return {u"Windows PowerShell", std::move(powershell_path)};

    std::u16string cmd_path;
    cmd_path.reserve(prefix.size() + system_folder.size() + cmd_exe_suffix.size());
    cmd_path.append(prefix);
    cmd_path.append(system_folder);
    cmd_path.append(cmd_exe_suffix);
    return {u"cmd", std::move(cmd_path)};
}

inline std::u16string get_module_path() noexcept
{
    std::array<char16_t, 32768> buffer{};
    const auto length = ::GetModuleFileNameW(nullptr, reinterpret_cast<wchar_t *>(buffer.data()),
                                             static_cast<DWORD>(buffer.size()));
    return std::u16string(buffer.data(), length);
}

inline std::u16string get_module_dir_path() noexcept
{
    std::u16string module_path = get_module_path();

    if (module_path.empty())
        return {};

    auto it = module_path.end();
    while (it != module_path.begin())
    {
        --it;
        if (*it == u'\\')
            break;
    }

    size_t dir_length = static_cast<size_t>(it - module_path.begin()) + 1;
    module_path.resize(dir_length);
    return module_path;
}
} // namespace shell