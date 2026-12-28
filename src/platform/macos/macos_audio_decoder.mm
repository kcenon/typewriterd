#import <AudioToolbox/ExtendedAudioFile.h>
#import <CoreFoundation/CoreFoundation.h>
#import <Foundation/Foundation.h>

#include "platform/macos/macos_audio_decoder.hpp"
#include "typewriter/audio/wav_loader.hpp"
#include "typewriter/platform/i_audio_decoder.hpp"

#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <unistd.h>
#include <vector>

namespace typewriter::macos {
namespace {

std::string find_ffmpeg_executable() {
    const char* fixed[] = {
        "/opt/homebrew/bin/ffmpeg",
        "/usr/local/bin/ffmpeg",
        "/usr/bin/ffmpeg",
    };
    for (const char* p : fixed) {
        if (::access(p, X_OK) == 0) {
            return std::string(p);
        }
    }
    if (const char* path_env = std::getenv("PATH")) {
        std::istringstream ss(path_env);
        std::string dir;
        while (std::getline(ss, dir, ':')) {
            if (dir.empty()) {
                continue;
            }
            const auto candidate = std::filesystem::path(dir) / "ffmpeg";
            if (::access(candidate.c_str(), X_OK) == 0) {
                return candidate.string();
            }
        }
    }
    return {};
}

bool decode_ogg_via_ffmpeg(const std::filesystem::path& path,
                           double target_sr,
                           SampleBuffer& out,
                           std::string& err) {
    const std::string ffmpeg = find_ffmpeg_executable();
    if (ffmpeg.empty()) {
        err = "macOS ExtAudioFile cannot decode .ogg natively; install ffmpeg "
              "(brew install ffmpeg) or convert audio to .wav/.m4a";
        return false;
    }

    std::error_code ec;
    const auto tmp_dir = std::filesystem::temp_directory_path(ec);
    const auto tmp_wav =
        tmp_dir / ("twd_ogg_" + std::to_string(::getpid()) + ".wav");
    std::filesystem::remove(tmp_wav, ec);

    NSString* ffmpeg_ns = [NSString stringWithUTF8String:ffmpeg.c_str()];
    NSString* in_ns = [NSString stringWithUTF8String:path.c_str()];
    NSString* out_ns = [NSString stringWithUTF8String:tmp_wav.c_str()];
    NSString* sr_ns = [NSString stringWithFormat:@"%.0f", target_sr];
    if (!ffmpeg_ns || !in_ns || !out_ns) {
        err = "invalid UTF-8 path for ffmpeg fallback";
        return false;
    }

    int status = -1;
    @try {
        NSTask* task = [[NSTask alloc] init];
        task.executableURL = [NSURL fileURLWithPath:ffmpeg_ns];
        task.arguments = @[
            @"-v", @"error", @"-y", @"-i", in_ns,
            @"-ar", sr_ns, @"-ac", @"1", out_ns
        ];
        NSFileHandle* null_dev = [NSFileHandle fileHandleWithNullDevice];
        task.standardInput = null_dev;
        task.standardOutput = null_dev;
        task.standardError = null_dev;
        NSError* launch_err = nil;
        if (![task launchAndReturnError:&launch_err]) {
            err = "failed launching ffmpeg: " +
                  std::string(launch_err ? launch_err.localizedDescription.UTF8String : "unknown");
            return false;
        }
        [task waitUntilExit];
        status = task.terminationStatus;
    } @catch (NSException* ex) {
        err = std::string("ffmpeg exception: ") + (ex.reason ? ex.reason.UTF8String : "unknown");
        std::filesystem::remove(tmp_wav, ec);
        return false;
    }

    if (status != 0 || !std::filesystem::exists(tmp_wav, ec)) {
        std::filesystem::remove(tmp_wav, ec);
        err = "ffmpeg failed decoding OGG file: " + path.string();
        return false;
    }

    const bool ok = typewriter::load_wav_file(tmp_wav, target_sr, out, err);
    std::filesystem::remove(tmp_wav, ec);
    return ok;
}

struct ExtAudioFileGuard {
    ExtAudioFileRef ref = nullptr;
    ~ExtAudioFileGuard() {
        if (ref) {
            ExtAudioFileDispose(ref);
        }
    }
};

}  // namespace

bool decode_audio_file_macos(const std::filesystem::path& path,
                             double target_sr,
                             SampleBuffer& out,
                             std::string& err) {
    out.samples.clear();
    if (target_sr <= 0.0) {
        err = "invalid target sample rate";
        return false;
    }

    @autoreleasepool {
        NSString* ns_path = [NSString stringWithUTF8String:path.c_str()];
        if (!ns_path) {
            err = "invalid UTF-8 file path";
            return false;
        }
        NSURL* url = [NSURL fileURLWithPath:ns_path];
        ExtAudioFileGuard file;
        OSStatus st = ExtAudioFileOpenURL((__bridge CFURLRef)url, &file.ref);
        if (st != noErr || !file.ref) {
            std::string ext = path.extension().string();
            for (char& c : ext) {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            if (ext == ".ogg") {
                return decode_ogg_via_ffmpeg(path, target_sr, out, err);
            }
            err = "ExtAudioFileOpenURL failed (" + std::to_string(st) + "): " + path.string();
            return false;
        }

        AudioStreamBasicDescription client_fmt{};
        client_fmt.mSampleRate = target_sr;
        client_fmt.mFormatID = kAudioFormatLinearPCM;
        client_fmt.mFormatFlags = kAudioFormatFlagIsFloat |
                                  kAudioFormatFlagIsPacked;
        client_fmt.mFramesPerPacket = 1;
        client_fmt.mChannelsPerFrame = 1;
        client_fmt.mBitsPerChannel = 32;
        client_fmt.mBytesPerFrame = sizeof(float);
        client_fmt.mBytesPerPacket = sizeof(float);

        st = ExtAudioFileSetProperty(file.ref,
                                     kExtAudioFileProperty_ClientDataFormat,
                                     sizeof(client_fmt),
                                     &client_fmt);
        if (st != noErr) {
            err = "ExtAudioFileSetProperty(ClientDataFormat) failed (" + std::to_string(st) + ")";
            return false;
        }

        constexpr UInt32 kChunkFrames = 4096;
        constexpr size_t kMaxFrames = 48000u * 60u;
        std::vector<float> chunk(kChunkFrames, 0.0f);

        while (out.samples.size() < kMaxFrames) {
            AudioBufferList abl{};
            abl.mNumberBuffers = 1;
            abl.mBuffers[0].mNumberChannels = 1;
            abl.mBuffers[0].mDataByteSize = kChunkFrames * sizeof(float);
            abl.mBuffers[0].mData = chunk.data();

            UInt32 io_frames = kChunkFrames;
            st = ExtAudioFileRead(file.ref, &io_frames, &abl);
            if (st != noErr) {
                err = "ExtAudioFileRead failed (" + std::to_string(st) + ")";
                out.samples.clear();
                return false;
            }
            if (io_frames == 0) {
                break;
            }
            out.samples.insert(out.samples.end(), chunk.begin(), chunk.begin() + io_frames);
        }

        if (out.samples.empty()) {
            err = "decoded audio file is empty: " + path.string();
            return false;
        }
        return true;
    }
}

}  // namespace typewriter::macos

namespace typewriter {

bool decode_platform_audio_file(const std::filesystem::path& path,
                                double target_sr,
                                SampleBuffer& out,
                                std::string& err) {
    return macos::decode_audio_file_macos(path, target_sr, out, err);
}

}  // namespace typewriter
