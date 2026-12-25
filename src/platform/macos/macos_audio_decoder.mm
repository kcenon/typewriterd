#import <AudioToolbox/ExtendedAudioFile.h>
#import <CoreFoundation/CoreFoundation.h>
#import <Foundation/Foundation.h>

#include "platform/macos/macos_audio_decoder.hpp"

#include <vector>

namespace typewriter::macos {
namespace {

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
