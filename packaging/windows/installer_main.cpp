#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

using Microsoft::WRL::ComPtr;

#pragma pack(push, 1)
struct InstallerFooter {
    char magic[8];
    uint64_t payload_offset;
    uint64_t payload_size;
    uint8_t sha256[32];
};
#pragma pack(pop)

static_assert(sizeof(InstallerFooter) == 56, "InstallerFooter must be 56 bytes");

constexpr char kFooterMagic[8] = {'T', 'W', 'D', 'P', 'K', 'G', '0', '1'};
constexpr wchar_t kUninstallKey[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\TypewriterDaemon";
constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

struct SetupOptions {
    bool silent = false;
    bool uninstall = false;
    bool create_shortcuts = true;
    bool add_to_path = true;
    bool autostart = true;
    bool launch_after = true;
    bool write_registry = true;
    std::filesystem::path install_dir;
};

std::filesystem::path self_exe_path() {
    std::vector<wchar_t> buf(1024, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (n == 0 || n >= buf.size()) {
        return {};
    }
    return std::filesystem::path(std::wstring_view(buf.data(), n));
}

std::filesystem::path default_install_dir() {
    wchar_t* local = nullptr;
    size_t len = 0;
    if (_wdupenv_s(&local, &len, L"LOCALAPPDATA") == 0 && local != nullptr) {
        std::filesystem::path p(local);
        std::free(local);
        if (!p.empty()) {
            return p / L"Programs" / L"TypewriterDaemon";
        }
    }
    PWSTR known = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &known)) && known) {
        std::filesystem::path p(known);
        CoTaskMemFree(known);
        return p / L"Programs" / L"TypewriterDaemon";
    }
    return L"C:\\TypewriterDaemon";
}

std::filesystem::path start_menu_folder() {
    PWSTR programs = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Programs, 0, nullptr, &programs)) && programs) {
        std::filesystem::path p(programs);
        CoTaskMemFree(programs);
        return p / L"TypewriterDaemon";
    }
    return {};
}

bool compute_sha256(const uint8_t* data, size_t len, uint8_t out_hash[32]) noexcept {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) {
        return false;
    }
    DWORD obj_len = 0;
    DWORD res_len = 0;
    bool ok = false;
    if (BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH,
                          reinterpret_cast<PUCHAR>(&obj_len), sizeof(obj_len), &res_len, 0) == 0) {
        std::vector<uint8_t> obj(obj_len);
        if (BCryptCreateHash(alg, &hash, obj.data(), obj_len, nullptr, 0, 0) == 0) {
            if (BCryptHashData(hash, const_cast<PUCHAR>(data), static_cast<ULONG>(len), 0) == 0 &&
                BCryptFinishHash(hash, out_hash, 32, 0) == 0) {
                ok = true;
            }
            BCryptDestroyHash(hash);
        }
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

bool run_process_hidden(const std::wstring& exe, const std::wstring& args, DWORD timeout_ms) {
    std::wstring cmd = L"\"" + exe + L"\" " + args;
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        return false;
    }
    const DWORD w = WaitForSingleObject(pi.hProcess, timeout_ms);
    DWORD exit_code = 1;
    if (w == WAIT_OBJECT_0) {
        GetExitCodeProcess(pi.hProcess, &exit_code);
    } else {
        TerminateProcess(pi.hProcess, 1);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (w == WAIT_OBJECT_0 && exit_code == 0);
}

void stop_running_daemon(const std::filesystem::path& install_dir) {
    std::error_code ec;
    const auto ctl = install_dir / L"typewriterctl.exe";
    if (std::filesystem::exists(ctl, ec)) {
        (void)run_process_hidden(ctl.wstring(), L"shutdown", 3000);
        Sleep(250);
    }
}

bool create_shortcut(const std::filesystem::path& link_path,
                     const std::filesystem::path& target_path,
                     const std::wstring& args,
                     const std::wstring& description) {
    ComPtr<IShellLinkW> link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&link))) || !link) {
        return false;
    }
    link->SetPath(target_path.c_str());
    if (!args.empty()) {
        link->SetArguments(args.c_str());
    }
    link->SetWorkingDirectory(target_path.parent_path().c_str());
    link->SetDescription(description.c_str());
    link->SetIconLocation(target_path.c_str(), 0);

    ComPtr<IPersistFile> pf;
    if (FAILED(link.As(&pf)) || !pf) {
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(link_path.parent_path(), ec);
    return SUCCEEDED(pf->Save(link_path.c_str(), TRUE));
}

bool update_user_path(const std::filesystem::path& dir, bool add) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Environment", 0,
                      KEY_QUERY_VALUE | KEY_SET_VALUE, &key) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = REG_EXPAND_SZ;
    DWORD cb = 0;
    std::wstring current;
    if (RegQueryValueExW(key, L"Path", nullptr, &type, nullptr, &cb) == ERROR_SUCCESS && cb > 0) {
        current.resize(cb / sizeof(wchar_t), L'\0');
        RegQueryValueExW(key, L"Path", nullptr, &type,
                         reinterpret_cast<LPBYTE>(current.data()), &cb);
        while (!current.empty() && current.back() == L'\0') {
            current.pop_back();
        }
    }

    const std::wstring target = dir.wstring();
    std::vector<std::wstring> parts;
    std::wstringstream ss(current);
    std::wstring item;
    bool found = false;
    while (std::getline(ss, item, L';')) {
        if (item.empty()) continue;
        if (_wcsicmp(item.c_str(), target.c_str()) == 0) {
            found = true;
            if (add) {
                parts.push_back(item);
            }
        } else {
            parts.push_back(item);
        }
    }
    if (add && !found) {
        parts.push_back(target);
    }

    std::wstring joined;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) joined.push_back(L';');
        joined += parts[i];
    }

    const LONG rc = RegSetValueExW(
        key, L"Path", 0, REG_EXPAND_SZ,
        reinterpret_cast<const BYTE*>(joined.c_str()),
        static_cast<DWORD>((joined.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    if (rc == ERROR_SUCCESS) {
        SendMessageTimeoutW(
            HWND_BROADCAST, WM_SETTINGCHANGE, 0,
            reinterpret_cast<LPARAM>(L"Environment"),
            SMTO_ABORTIFHUNG, 1000, nullptr);
        return true;
    }
    return false;
}

void write_reg_sz(HKEY key, const wchar_t* name, const std::wstring& val) {
    (void)RegSetValueExW(
        key, name, 0, REG_SZ,
        reinterpret_cast<const BYTE*>(val.c_str()),
        static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
}

void write_reg_dword(HKEY key, const wchar_t* name, DWORD val) {
    (void)RegSetValueExW(
        key, name, 0, REG_DWORD,
        reinterpret_cast<const BYTE*>(&val),
        sizeof(val));
}

bool extract_embedded_zip(const std::filesystem::path& install_dir, std::wstring& err) {
    const std::filesystem::path self = self_exe_path();
    std::ifstream in(self, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        err = L"Failed opening installer executable.";
        return false;
    }
    const std::streamoff file_sz = in.tellg();
    if (file_sz < static_cast<std::streamoff>(sizeof(InstallerFooter))) {
        err = L"Installer package footer missing.";
        return false;
    }
    InstallerFooter footer{};
    in.seekg(file_sz - static_cast<std::streamoff>(sizeof(InstallerFooter)), std::ios::beg);
    if (!in.read(reinterpret_cast<char*>(&footer), sizeof(footer))) {
        err = L"Failed reading installer footer.";
        return false;
    }
    if (std::memcmp(footer.magic, kFooterMagic, sizeof(kFooterMagic)) != 0 ||
        footer.payload_size == 0 ||
        footer.payload_offset + footer.payload_size + sizeof(InstallerFooter) >
            static_cast<uint64_t>(file_sz)) {
        err = L"No valid embedded release payload found. Build via scripts/package-windows.ps1.";
        return false;
    }

    std::vector<uint8_t> payload(static_cast<size_t>(footer.payload_size));
    in.seekg(static_cast<std::streamoff>(footer.payload_offset), std::ios::beg);
    if (!in.read(reinterpret_cast<char*>(payload.data()),
                 static_cast<std::streamsize>(payload.size()))) {
        err = L"Failed reading embedded payload.";
        return false;
    }
    in.close();

    uint8_t actual_sha[32]{};
    if (!compute_sha256(payload.data(), payload.size(), actual_sha) ||
        std::memcmp(actual_sha, footer.sha256, 32) != 0) {
        err = L"Payload SHA-256 integrity verification failed.";
        return false;
    }

    std::error_code ec;
    std::filesystem::create_directories(install_dir, ec);
    if (ec) {
        err = L"Failed creating install directory.";
        return false;
    }

    const auto tmp_zip = std::filesystem::temp_directory_path(ec) /
                         (L"twd_setup_" + std::to_wstring(GetCurrentProcessId()) + L".zip");
    {
        std::ofstream zout(tmp_zip, std::ios::binary | std::ios::trunc);
        if (!zout.is_open()) {
            err = L"Failed creating temporary archive for extraction.";
            return false;
        }
        zout.write(reinterpret_cast<const char*>(payload.data()),
                   static_cast<std::streamsize>(payload.size()));
    }

    const std::wstring tar_exe = L"C:\\Windows\\System32\\tar.exe";
    const std::wstring tar_args =
        L"-xf \"" + tmp_zip.wstring() + L"\" -C \"" + install_dir.wstring() + L"\"";
    const bool extracted = run_process_hidden(tar_exe, tar_args, 60000);
    std::filesystem::remove(tmp_zip, ec);
    if (!extracted) {
        err = L"Failed extracting release payload via Windows tar.exe.";
        return false;
    }
    return true;
}

bool perform_install(const SetupOptions& opts, std::wstring& err) {
    stop_running_daemon(opts.install_dir);

    if (!extract_embedded_zip(opts.install_dir, err)) {
        return false;
    }

    std::error_code ec;
    const auto self = self_exe_path();
    const auto uninstaller = opts.install_dir / L"uninstall.exe";
    if (!self.empty() && self != uninstaller) {
        std::filesystem::copy_file(
            self, uninstaller, std::filesystem::copy_options::overwrite_existing, ec);
    }

    const auto daemon_exe = opts.install_dir / L"typewriterd.exe";
    if (opts.create_shortcuts) {
        const auto menu_dir = start_menu_folder();
        if (!menu_dir.empty()) {
            (void)create_shortcut(menu_dir / L"TypewriterDaemon.lnk", daemon_exe, L"",
                                  L"TypewriterDaemon - Keystroke Audio Daemon");
            (void)create_shortcut(menu_dir / L"Uninstall TypewriterDaemon.lnk", uninstaller,
                                  L"--uninstall", L"Uninstall TypewriterDaemon");
        }
    }

    if (opts.write_registry) {
        HKEY ukey = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, kUninstallKey, 0, nullptr, 0,
                            KEY_SET_VALUE, nullptr, &ukey, nullptr) == ERROR_SUCCESS && ukey) {
            write_reg_sz(ukey, L"DisplayName", L"TypewriterDaemon");
            write_reg_sz(ukey, L"DisplayVersion", L"" TYPEWRITERD_VERSION);
            write_reg_sz(ukey, L"Publisher", L"kcenon");
            write_reg_sz(ukey, L"InstallLocation", opts.install_dir.wstring());
            write_reg_sz(ukey, L"DisplayIcon", daemon_exe.wstring() + L",0");
            write_reg_sz(ukey, L"UninstallString", L"\"" + uninstaller.wstring() + L"\" --uninstall");
            write_reg_sz(ukey, L"QuietUninstallString",
                         L"\"" + uninstaller.wstring() + L"\" --uninstall --silent");
            write_reg_dword(ukey, L"NoModify", 1);
            write_reg_dword(ukey, L"NoRepair", 1);
            write_reg_dword(ukey, L"EstimatedSize", 8192);
            RegCloseKey(ukey);
        }

        if (opts.autostart) {
            HKEY rkey = nullptr;
            if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0,
                                KEY_SET_VALUE, nullptr, &rkey, nullptr) == ERROR_SUCCESS && rkey) {
                write_reg_sz(rkey, L"TypewriterDaemon", L"\"" + daemon_exe.wstring() + L"\"");
                RegCloseKey(rkey);
            }
        }
    }

    if (opts.add_to_path) {
        (void)update_user_path(opts.install_dir, true);
    }

    if (opts.launch_after && std::filesystem::exists(daemon_exe, ec)) {
        ShellExecuteW(nullptr, L"open", daemon_exe.c_str(), nullptr,
                      opts.install_dir.c_str(), SW_SHOWNORMAL);
    }
    return true;
}

bool perform_uninstall(const SetupOptions& opts) {
    stop_running_daemon(opts.install_dir);

    if (opts.write_registry) {
        (void)RegDeleteTreeW(HKEY_CURRENT_USER, kUninstallKey);
        HKEY rkey = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &rkey) == ERROR_SUCCESS) {
            (void)RegDeleteValueW(rkey, L"TypewriterDaemon");
            RegCloseKey(rkey);
        }
    }

    if (opts.add_to_path) {
        (void)update_user_path(opts.install_dir, false);
    }

    if (opts.create_shortcuts) {
        const auto menu_dir = start_menu_folder();
        std::error_code ec;
        if (!menu_dir.empty()) {
            std::filesystem::remove_all(menu_dir, ec);
        }
    }

    std::error_code ec;
    const auto self = self_exe_path();
    const auto norm_self = std::filesystem::weakly_canonical(self, ec);
    const auto norm_dir = std::filesystem::weakly_canonical(opts.install_dir, ec);

    // Delete installed artifacts immediately; schedule self-removal if running from inside install_dir.
    for (const auto& entry : std::filesystem::directory_iterator(opts.install_dir, ec)) {
        const auto p = std::filesystem::weakly_canonical(entry.path(), ec);
        if (p == norm_self) {
            continue;
        }
        std::filesystem::remove_all(entry.path(), ec);
    }

    const std::wstring self_str = norm_self.wstring();
    const std::wstring dir_str = norm_dir.wstring();
    if (!dir_str.empty() && self_str.rfind(dir_str, 0) == 0) {
        const std::wstring cmd =
            L"/C ping 127.0.0.1 -n 2 > NUL & rmdir /S /Q \"" + opts.install_dir.wstring() + L"\"";
        ShellExecuteW(nullptr, L"open", L"cmd.exe", cmd.c_str(), nullptr, SW_HIDE);
    } else {
        std::filesystem::remove_all(opts.install_dir, ec);
    }
    return true;
}

bool run_gui_wizard(SetupOptions& opts) {
    std::wstring prompt;
    if (opts.uninstall) {
        prompt = L"Uninstall TypewriterDaemon from:\n" + opts.install_dir.wstring() +
                 L"\n\nYour configuration in %APPDATA%\\typewriterd will be preserved.";
        return MessageBoxW(nullptr, prompt.c_str(), L"TypewriterDaemon Setup",
                           MB_YESNO | MB_ICONQUESTION) == IDYES;
    }

    prompt = L"Install TypewriterDaemon v" L"" TYPEWRITERD_VERSION L" to:\n" +
             opts.install_dir.wstring() +
             L"\n\nThis will:\n"
             L"  - Install typewriterd.exe, typewriterctl.exe, and bundled sound packs\n"
             L"  - Create Start Menu shortcuts and register Add/Remove Programs\n"
             L"  - Add typewriterctl to your user PATH and enable Launch at Login\n\n"
             L"Proceed with installation?";
    return MessageBoxW(nullptr, prompt.c_str(), L"TypewriterDaemon Setup",
                       MB_YESNO | MB_ICONINFORMATION) == IDYES;
}

}  // namespace

int main(int, char**) {
    const HRESULT hr_com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool com_ok = (hr_com == S_OK || hr_com == S_FALSE);

    SetupOptions opts;
    const auto self = self_exe_path();
    if (_wcsicmp(self.filename().c_str(), L"uninstall.exe") == 0) {
        opts.uninstall = true;
        opts.install_dir = self.parent_path();
    } else {
        opts.install_dir = default_install_dir();
    }

    int wargc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (wargv) {
        for (int i = 1; i < wargc; ++i) {
            const std::wstring_view arg(wargv[i]);
            if (arg == L"--silent" || arg == L"/S" || arg == L"/s" || arg == L"/quiet") {
                opts.silent = true;
            } else if (arg == L"--uninstall" || arg == L"/uninstall") {
                opts.uninstall = true;
            } else if (arg == L"--no-autostart") {
                opts.autostart = false;
            } else if (arg == L"--no-launch") {
                opts.launch_after = false;
            } else if (arg == L"--no-path") {
                opts.add_to_path = false;
            } else if (arg == L"--no-shortcuts") {
                opts.create_shortcuts = false;
            } else if (arg == L"--no-registry") {
                opts.write_registry = false;
            } else if (arg == L"--install-dir" && i + 1 < wargc) {
                opts.install_dir = std::filesystem::path(wargv[++i]);
            }
        }
        LocalFree(wargv);
    }

    if (!opts.silent && !run_gui_wizard(opts)) {
        if (com_ok) CoUninitialize();
        return 0;
    }

    int rc = 0;
    if (opts.uninstall) {
        perform_uninstall(opts);
        if (!opts.silent) {
            MessageBoxW(nullptr, L"TypewriterDaemon has been uninstalled.",
                        L"TypewriterDaemon Setup", MB_OK | MB_ICONINFORMATION);
        }
    } else {
        std::wstring err;
        if (!perform_install(opts, err)) {
            if (!opts.silent) {
                MessageBoxW(nullptr, err.c_str(),
                            L"TypewriterDaemon Setup Failed", MB_OK | MB_ICONERROR);
            }
            rc = 1;
        } else if (!opts.silent) {
            MessageBoxW(nullptr,
                        L"TypewriterDaemon has been installed successfully!\n"
                        L"Look for the keycap icon in the Windows system tray.",
                        L"TypewriterDaemon Setup", MB_OK | MB_ICONINFORMATION);
        }
    }

    if (com_ok) {
        CoUninitialize();
    }
    return rc;
}
