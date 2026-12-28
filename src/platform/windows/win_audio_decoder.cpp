#include "typewriter/platform/i_audio_decoder.hpp"

#include "platform/windows/win_l10n.hpp"
#include "typewriter/audio/wav_loader.hpp"
#include "typewriter/core/path_utils.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <wrl/client.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <sstream>
#include <string>
#include <vector>

namespace typewriter {
namespace {

using Microsoft::WRL::ComPtr;

std::wstring quote_win32_arg(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        return arg;
    }
    std::wstring out;
    out.push_back(L'"');
    for (auto it = arg.begin();; ++it) {
        size_t backslashes = 0;
        while (it != arg.end() && *it == L'\\') {
            ++it;
            ++backslashes;
        }
        if (it == arg.end()) {
            out.append(backslashes * 2, L'\\');
            break;
        }
        if (*it == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
        } else {
            out.append(backslashes, L'\\');
            out.push_back(*it);
        }
    }
    out.push_back(L'"');
    return out;
}

std::filesystem::path find_ffmpeg_windows() {
    std::error_code ec;
    wchar_t found[MAX_PATH]{};
    if (SearchPathW(nullptr, L"ffmpeg.exe", nullptr, MAX_PATH, found, nullptr) > 0) {
        return std::filesystem::path(found);
    }
    auto check_env_rel = [&](const wchar_t* env_name, const wchar_t* rel) -> std::filesystem::path {
        wchar_t* val = nullptr;
        size_t len = 0;
        if (_wdupenv_s(&val, &len, env_name) == 0 && val != nullptr) {
            std::filesystem::path p = std::filesystem::path(val) / rel;
            std::free(val);
            if (std::filesystem::exists(p, ec)) {
                return p;
            }
        }
        return {};
    };
    if (auto p = check_env_rel(L"LOCALAPPDATA", L"Microsoft\\WinGet\\Links\\ffmpeg.exe"); !p.empty()) {
        return p;
    }
    if (auto p = check_env_rel(L"USERPROFILE", L"scoop\\shims\\ffmpeg.exe"); !p.empty()) {
        return p;
    }
    const std::filesystem::path choco(L"C:\\ProgramData\\chocolatey\\bin\\ffmpeg.exe");
    if (std::filesystem::exists(choco, ec)) {
        return choco;
    }
    return {};
}

bool decode_ogg_via_ffmpeg(const std::filesystem::path& path,
                           double target_sr,
                           SampleBuffer& out,
                           std::string& err) {
    const std::filesystem::path ffmpeg = find_ffmpeg_windows();
    if (ffmpeg.empty()) {
        err = "Windows Media Foundation cannot decode .ogg natively on this system; "
              "install ffmpeg (winget install Gyan.FFmpeg) or convert audio to .wav/.m4a/.flac";
        return false;
    }

    std::error_code ec;
    const auto tmp_wav = std::filesystem::temp_directory_path(ec) /
                         ("twd_ogg_" + std::to_string(GetCurrentProcessId()) + ".wav");
    std::filesystem::remove(tmp_wav, ec);

    std::wostringstream cmd;
    cmd << quote_win32_arg(ffmpeg.wstring())
        << L" -v error -y -i " << quote_win32_arg(path.wstring())
        << L" -ar " << static_cast<int>(std::llround(target_sr))
        << L" -ac 1 " << quote_win32_arg(tmp_wav.wstring());
    std::wstring cmdline = cmd.str();

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(ffmpeg.c_str(),
                        cmdline.data(),
                        nullptr,
                        nullptr,
                        FALSE,
                        CREATE_NO_WINDOW,
                        nullptr,
                        nullptr,
                        &si,
                        &pi)) {
        err = "failed launching ffmpeg (" + std::to_string(GetLastError()) + ")";
        return false;
    }

    const DWORD wait_rc = WaitForSingleObject(pi.hProcess, 30000);
    DWORD exit_code = 1;
    if (wait_rc == WAIT_OBJECT_0) {
        GetExitCodeProcess(pi.hProcess, &exit_code);
    } else {
        TerminateProcess(pi.hProcess, 1);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    if (exit_code != 0 || !std::filesystem::exists(tmp_wav, ec)) {
        std::filesystem::remove(tmp_wav, ec);
        err = "ffmpeg failed decoding OGG file: " + path_to_utf8(path);
        return false;
    }

    const bool ok = load_wav_file(tmp_wav, target_sr, out, err);
    std::filesystem::remove(tmp_wav, ec);
    return ok;
}

struct MfScope {
    bool com_inited = false;
    bool mf_started = false;

    MfScope() {
        const HRESULT hr_com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        com_inited = (hr_com == S_OK || hr_com == S_FALSE);
        mf_started = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
    }

    ~MfScope() {
        if (mf_started) {
            MFShutdown();
        }
        if (com_inited) {
            CoUninitialize();
        }
    }
};

}  // namespace

bool decode_platform_audio_file(const std::filesystem::path& path,
                                double target_sr,
                                SampleBuffer& out,
                                std::string& err) {
    out.samples.clear();
    if (target_sr <= 0.0) {
        err = "invalid target sample rate";
        return false;
    }

    std::string ext = path_to_utf8(path.extension());
    for (char& c : ext) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (ext == ".wav") {
        return load_wav_file(path, target_sr, out, err);
    }

    MfScope scope;
    if (!scope.mf_started) {
        if (ext == ".ogg") {
            return decode_ogg_via_ffmpeg(path, target_sr, out, err);
        }
        err = "MFStartup failed";
        return false;
    }

    ComPtr<IMFSourceReader> reader;
    HRESULT hr = MFCreateSourceReaderFromURL(path.c_str(), nullptr, &reader);
    if (FAILED(hr) || !reader) {
        if (ext == ".ogg") {
            return decode_ogg_via_ffmpeg(path, target_sr, out, err);
        }
        err = "MFCreateSourceReaderFromURL failed for: " + path_to_utf8(path);
        return false;
    }

    (void)reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
    hr = reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), TRUE);
    if (FAILED(hr)) {
        err = "no audio stream found in: " + path_to_utf8(path);
        return false;
    }

    bool use_float = true;
    ComPtr<IMFMediaType> partial;
    if (FAILED(MFCreateMediaType(&partial))) {
        err = "MFCreateMediaType failed";
        return false;
    }
    partial->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    partial->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
    hr = reader->SetCurrentMediaType(
        static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), nullptr, partial.Get());
    if (FAILED(hr)) {
        use_float = false;
        partial->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
        partial->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        hr = reader->SetCurrentMediaType(
            static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), nullptr, partial.Get());
        if (FAILED(hr)) {
            if (ext == ".ogg") {
                return decode_ogg_via_ffmpeg(path, target_sr, out, err);
            }
            err = "Media Foundation failed configuring PCM/Float decoder for: " + path_to_utf8(path);
            return false;
        }
    }

    ComPtr<IMFMediaType> actual;
    hr = reader->GetCurrentMediaType(
        static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), &actual);
    if (FAILED(hr) || !actual) {
        err = "GetCurrentMediaType failed";
        return false;
    }

    UINT32 channels = 1;
    UINT32 sample_rate = 48000;
    (void)actual->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channels);
    (void)actual->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &sample_rate);
    if (channels == 0 || channels > 8 || sample_rate == 0) {
        err = "unsupported decoded channel count or sample rate";
        return false;
    }

    constexpr size_t kMaxFrames = 48000u * 60u;
    std::vector<float> mono;
    mono.reserve(16384);

    while (mono.size() < kMaxFrames) {
        DWORD flags = 0;
        ComPtr<IMFSample> sample;
        hr = reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM),
                                0, nullptr, &flags, nullptr, &sample);
        if (FAILED(hr)) {
            err = "IMFSourceReader::ReadSample failed";
            return false;
        }
        if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0) {
            break;
        }
        if (!sample) {
            continue;
        }

        ComPtr<IMFMediaBuffer> buffer;
        if (FAILED(sample->ConvertToContiguousBuffer(&buffer)) || !buffer) {
            continue;
        }
        BYTE* data = nullptr;
        DWORD cur_len = 0;
        if (FAILED(buffer->Lock(&data, nullptr, &cur_len)) || !data || cur_len == 0) {
            continue;
        }

        if (use_float) {
            const size_t frame_bytes = sizeof(float) * channels;
            const size_t frames = cur_len / frame_bytes;
            const auto* fptr = reinterpret_cast<const float*>(data);
            for (size_t f = 0; f < frames && mono.size() < kMaxFrames; ++f) {
                double sum = 0.0;
                for (UINT32 c = 0; c < channels; ++c) {
                    const float s = fptr[f * channels + c];
                    sum += std::isfinite(s) ? static_cast<double>(s) : 0.0;
                }
                mono.push_back(static_cast<float>(sum / static_cast<double>(channels)));
            }
        } else {
            const size_t frame_bytes = sizeof(int16_t) * channels;
            const size_t frames = cur_len / frame_bytes;
            const auto* iptr = reinterpret_cast<const int16_t*>(data);
            for (size_t f = 0; f < frames && mono.size() < kMaxFrames; ++f) {
                double sum = 0.0;
                for (UINT32 c = 0; c < channels; ++c) {
                    sum += static_cast<double>(iptr[f * channels + c]) / 32768.0;
                }
                mono.push_back(static_cast<float>(sum / static_cast<double>(channels)));
            }
        }
        buffer->Unlock();
    }

    if (mono.empty()) {
        err = "decoded audio file is empty: " + path_to_utf8(path);
        return false;
    }

    out.samples = resample_linear_mono(
        mono.data(), mono.size(), static_cast<double>(sample_rate), target_sr);
    if (out.samples.empty()) {
        err = "failed resampling decoded audio";
        return false;
    }
    return true;
}

}  // namespace typewriter
