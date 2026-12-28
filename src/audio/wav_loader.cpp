#include "typewriter/audio/wav_loader.hpp"

#include "typewriter/audio/typewriter_synth.hpp"
#include "typewriter/core/json.hpp"
#include "typewriter/core/path_utils.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <sstream>

namespace typewriter {
namespace {

uint16_t read_u16_le(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(p[0]) |
           (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t read_u32_le(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

void write_u16_le(std::ofstream& out, uint16_t v) {
    const uint8_t b[2] = {
        static_cast<uint8_t>(v & 0xFFu),
        static_cast<uint8_t>((v >> 8) & 0xFFu),
    };
    out.write(reinterpret_cast<const char*>(b), 2);
}

void write_u32_le(std::ofstream& out, uint32_t v) {
    const uint8_t b[4] = {
        static_cast<uint8_t>(v & 0xFFu),
        static_cast<uint8_t>((v >> 8) & 0xFFu),
        static_cast<uint8_t>((v >> 16) & 0xFFu),
        static_cast<uint8_t>((v >> 24) & 0xFFu),
    };
    out.write(reinterpret_cast<const char*>(b), 4);
}

bool iequals(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

bool is_safe_relative_path(const std::filesystem::path& base,
                           const std::filesystem::path& rel) {
    if (rel.empty() || rel.is_absolute()) {
        return false;
    }
    for (const auto& part : rel) {
        if (part == "..") {
            return false;
        }
    }
    std::error_code ec;
    const auto canon_base = std::filesystem::weakly_canonical(base, ec);
    const auto canon_target = std::filesystem::weakly_canonical(base / rel, ec);
    if (ec) {
        return false;
    }
    const auto [it_base, it_target] = std::mismatch(
        canon_base.begin(), canon_base.end(),
        canon_target.begin(), canon_target.end());
    return it_base == canon_base.end();
}

}  // namespace

std::vector<float> resample_linear_mono(
    const float* input,
    size_t input_frames,
    double src_sr,
    double dst_sr) {
    if (!input || input_frames == 0 || src_sr <= 0.0 || dst_sr <= 0.0) {
        return {};
    }
    if (std::abs(src_sr - dst_sr) < 1e-3) {
        return std::vector<float>(input, input + input_frames);
    }
    const double ratio = dst_sr / src_sr;
    const size_t dst_frames = std::max<size_t>(
        1, static_cast<size_t>(std::llround(static_cast<double>(input_frames) * ratio)));
    std::vector<float> out(dst_frames, 0.0f);
    const double step = src_sr / dst_sr;
    for (size_t i = 0; i < dst_frames; ++i) {
        const double src_pos = static_cast<double>(i) * step;
        const size_t idx0 = std::min(static_cast<size_t>(src_pos), input_frames - 1);
        const size_t idx1 = std::min(idx0 + 1, input_frames - 1);
        const float frac = static_cast<float>(src_pos - static_cast<double>(idx0));
        out[i] = input[idx0] + frac * (input[idx1] - input[idx0]);
    }
    return out;
}

bool load_wav_file(const std::filesystem::path& path,
                   double target_sr,
                   SampleBuffer& out,
                   std::string& err) {
    out.samples.clear();
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        err = "cannot open wav file: " + path_to_utf8(path);
        return false;
    }

    in.seekg(0, std::ios::end);
    const std::streamoff file_size_off = in.tellg();
    if (file_size_off < 44) {
        err = "wav file too small: " + path_to_utf8(path);
        return false;
    }
    const size_t file_size = static_cast<size_t>(file_size_off);
    if (file_size > 64u * 1024u * 1024u) {
        err = "wav file exceeds 64MB limit: " + path_to_utf8(path);
        return false;
    }
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(file_size);
    if (!in.read(reinterpret_cast<char*>(bytes.data()), file_size_off)) {
        err = "failed reading wav file: " + path_to_utf8(path);
        return false;
    }

    if (std::memcmp(bytes.data(), "RIFF", 4) != 0 ||
        std::memcmp(bytes.data() + 8, "WAVE", 4) != 0) {
        err = "invalid RIFF/WAVE header: " + path_to_utf8(path);
        return false;
    }

    bool has_fmt = false;
    bool has_data = false;
    uint16_t audio_format = 0;
    uint16_t channels = 0;
    uint32_t sample_rate = 0;
    uint16_t bits_per_sample = 0;
    size_t data_offset = 0;
    size_t data_size = 0;

    size_t pos = 12;
    while (pos + 8 <= bytes.size()) {
        const char* id = reinterpret_cast<const char*>(bytes.data() + pos);
        const uint32_t chunk_size = read_u32_le(bytes.data() + pos + 4);
        const size_t payload_pos = pos + 8;
        if (payload_pos + chunk_size > bytes.size()) {
            err = "truncated RIFF chunk in wav file: " + path_to_utf8(path);
            return false;
        }

        if (std::memcmp(id, "fmt ", 4) == 0) {
            if (chunk_size < 16) {
                err = "invalid fmt chunk size";
                return false;
            }
            audio_format = read_u16_le(bytes.data() + payload_pos);
            channels = read_u16_le(bytes.data() + payload_pos + 2);
            sample_rate = read_u32_le(bytes.data() + payload_pos + 4);
            bits_per_sample = read_u16_le(bytes.data() + payload_pos + 14);
            if (audio_format == 0xFFFE && chunk_size >= 40) {
                audio_format = read_u16_le(bytes.data() + payload_pos + 24);
            }
            has_fmt = true;
        } else if (std::memcmp(id, "data", 4) == 0) {
            data_offset = payload_pos;
            data_size = chunk_size;
            has_data = true;
        }

        const size_t padded = chunk_size + (chunk_size & 1u);
        pos = payload_pos + padded;
    }

    if (!has_fmt || !has_data) {
        err = "missing fmt or data chunk in wav file: " + path_to_utf8(path);
        return false;
    }
    if (channels == 0 || channels > 8 || sample_rate == 0) {
        err = "unsupported channel count or sample rate";
        return false;
    }

    const size_t bytes_per_sample = bits_per_sample / 8;
    const size_t frame_bytes = bytes_per_sample * channels;
    if (frame_bytes == 0 ||
        !((audio_format == 1 && (bits_per_sample == 16 || bits_per_sample == 24)) ||
          (audio_format == 3 && bits_per_sample == 32))) {
        err = "unsupported wav format (requires PCM 16/24-bit or Float 32-bit)";
        return false;
    }

    const size_t frames = data_size / frame_bytes;
    if (frames == 0) {
        err = "empty wav data chunk";
        return false;
    }

    std::vector<float> mono(frames, 0.0f);
    const uint8_t* ptr = bytes.data() + data_offset;
    for (size_t f = 0; f < frames; ++f) {
        double sum = 0.0;
        for (uint16_t c = 0; c < channels; ++c) {
            float sample = 0.0f;
            if (audio_format == 1 && bits_per_sample == 16) {
                const int16_t s = static_cast<int16_t>(read_u16_le(ptr));
                sample = static_cast<float>(s) / 32768.0f;
            } else if (audio_format == 1 && bits_per_sample == 24) {
                int32_t s = static_cast<int32_t>(ptr[0]) |
                            (static_cast<int32_t>(ptr[1]) << 8) |
                            (static_cast<int32_t>(ptr[2]) << 16);
                if (s & 0x800000) {
                    s |= ~0xFFFFFF;
                }
                sample = static_cast<float>(s) / 8388608.0f;
            } else {
                const uint32_t bits = read_u32_le(ptr);
                std::memcpy(&sample, &bits, sizeof(float));
                if (!std::isfinite(sample)) {
                    sample = 0.0f;
                }
            }
            sum += static_cast<double>(sample);
            ptr += bytes_per_sample;
        }
        mono[f] = static_cast<float>(sum / static_cast<double>(channels));
    }

    out.samples = resample_linear_mono(
        mono.data(), mono.size(), static_cast<double>(sample_rate), target_sr);
    if (out.samples.empty()) {
        err = "failed resampling wav file";
        return false;
    }
    return true;
}

bool write_wav_file(const std::filesystem::path& path,
                    const float* interleaved_stereo,
                    size_t frames,
                    double sample_rate) {
    if (!interleaved_stereo || frames == 0 || sample_rate <= 0.0) {
        return false;
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }

    constexpr uint16_t kChannels = 2;
    constexpr uint16_t kBits = 16;
    const uint32_t sr = static_cast<uint32_t>(std::llround(sample_rate));
    const uint32_t data_bytes = static_cast<uint32_t>(frames * kChannels * (kBits / 8));
    const uint32_t riff_size = 36u + data_bytes;

    out.write("RIFF", 4);
    write_u32_le(out, riff_size);
    out.write("WAVE", 4);
    out.write("fmt ", 4);
    write_u32_le(out, 16u);
    write_u16_le(out, 1u);
    write_u16_le(out, kChannels);
    write_u32_le(out, sr);
    write_u32_le(out, sr * kChannels * (kBits / 8));
    write_u16_le(out, static_cast<uint16_t>(kChannels * (kBits / 8)));
    write_u16_le(out, kBits);
    out.write("data", 4);
    write_u32_le(out, data_bytes);

    for (size_t i = 0; i < frames * kChannels; ++i) {
        const float clamped = std::clamp(interleaved_stereo[i], -1.0f, 1.0f);
        const int16_t pcm = static_cast<int16_t>(std::llround(clamped * 32767.0f));
        write_u16_le(out, static_cast<uint16_t>(pcm));
    }
    return out.good();
}

std::unique_ptr<SoundBank> load_sound_pack(
    const std::filesystem::path& pack_dir,
    double target_sr,
    const FallbackDecoderFn& fallback_decoder,
    std::string& err,
    bool normalize) {
    const auto manifest_path = pack_dir / "pack.json";
    std::ifstream in(manifest_path);
    if (!in.is_open()) {
        err = "cannot open pack manifest: " + path_to_utf8(manifest_path);
        return nullptr;
    }
    std::ostringstream ss;
    ss << in.rdbuf();

    JsonValue root;
    if (!JsonValue::parse(ss.str(), root, err)) {
        return nullptr;
    }
    if (!root.is_object()) {
        err = "pack.json root must be a JSON object";
        return nullptr;
    }

    std::string pack_name = path_to_utf8(pack_dir.filename());
    if (const auto* n = root.find("name"); n && n->as_string() && !n->as_string()->empty()) {
        pack_name = *n->as_string();
    }

    // Start with synthesized built-in buckling bank so any omitted category falls back cleanly.
    auto bank = synthesize_builtin_buckling_bank(target_sr);
    auto result = std::make_unique<SoundBank>(pack_name, target_sr);
    std::array<std::vector<SampleBuffer>, kTotalSoundSlots> staged{};

    auto load_one = [&](const std::string& rel_str, SampleBuffer& out) -> bool {
        const std::filesystem::path rel = path_from_utf8(rel_str);
        if (!is_safe_relative_path(pack_dir, rel)) {
            err = "unsafe file path in pack.json: " + rel_str;
            return false;
        }
        const auto full = pack_dir / rel;
        if (iequals(path_to_utf8(full.extension()), ".wav")) {
            return load_wav_file(full, target_sr, out, err);
        }
        if (fallback_decoder) {
            return fallback_decoder(full, target_sr, out, err);
        }
        err = "no decoder available for audio file: " + path_to_utf8(full);
        return false;
    };

    auto apply_group = [&](std::string_view key, const std::vector<uint16_t>& slots) -> bool {
        const auto* arr_val = root.find(key);
        if (!arr_val) {
            return true;
        }
        const auto* arr = arr_val->as_array();
        if (!arr) {
            err = "pack.json field '" + std::string(key) + "' must be an array of paths";
            return false;
        }
        std::vector<SampleBuffer> loaded;
        loaded.reserve(arr->size());
        for (const auto& item : *arr) {
            const auto* rel_str = item.as_string();
            if (!rel_str) {
                err = "pack.json array element must be a string";
                return false;
            }
            SampleBuffer buf;
            if (!load_one(*rel_str, buf)) {
                return false;
            }
            loaded.push_back(std::move(buf));
        }
        if (!loaded.empty()) {
            for (uint16_t s : slots) {
                if (s < kTotalSoundSlots) {
                    staged[s] = loaded;
                }
            }
        }
        return true;
    };

    // Shorthand alias groups first (more specific keys below override them)
    if (!apply_group("modifier", {
            static_cast<uint16_t>(KeyCategory::ModifierShift),
            static_cast<uint16_t>(KeyCategory::ModifierControl),
            static_cast<uint16_t>(KeyCategory::ModifierOption),
            static_cast<uint16_t>(KeyCategory::ModifierCommand),
            static_cast<uint16_t>(KeyCategory::CapsLock),
            static_cast<uint16_t>(KeyCategory::FnGlobe),
        })) {
        return nullptr;
    }
    if (!apply_group("aux", {
            static_cast<uint16_t>(KeyCategory::Escape),
            static_cast<uint16_t>(KeyCategory::Arrow),
            static_cast<uint16_t>(KeyCategory::Navigation),
            static_cast<uint16_t>(KeyCategory::FunctionKey),
            static_cast<uint16_t>(KeyCategory::MediaVolume),
            static_cast<uint16_t>(KeyCategory::MediaBrightness),
            static_cast<uint16_t>(KeyCategory::MediaPlayback),
            static_cast<uint16_t>(KeyCategory::SystemAux),
        })) {
        return nullptr;
    }

    for (uint16_t i = 0; i < kKeyCategoryCount; ++i) {
        const KeyCategory cat = static_cast<KeyCategory>(i);
        if (!apply_group(to_string(cat), {i})) {
            return nullptr;
        }
    }
    if (!apply_group("key_up", {kSlotKeyUp}) ||
        !apply_group("modifier_up", {kSlotModifierUp}) ||
        !apply_group("margin_bell", {kSlotMarginBell})) {
        return nullptr;
    }

    if (normalize) {
        std::vector<float> key_peaks;
        auto collect_peaks = [&](uint16_t slot_limit) {
            for (uint16_t s = 0; s < slot_limit; ++s) {
                if (s == kSlotMarginBell) {
                    continue;
                }
                for (const auto& buf : staged[s]) {
                    float pk = 0.0f;
                    for (float v : buf.samples) {
                        pk = std::max(pk, std::abs(v));
                    }
                    if (pk > 0.0f) {
                        key_peaks.push_back(pk);
                    }
                }
            }
        };
        // Base gain on median key-down peak so isolated loud key-up transients cannot attenuate the pack.
        collect_peaks(kKeyCategoryCount);
        if (key_peaks.empty()) {
            collect_peaks(static_cast<uint16_t>(kTotalSoundSlots));
        }
        float ref_peak = 0.0f;
        if (!key_peaks.empty()) {
            std::sort(key_peaks.begin(), key_peaks.end());
            ref_peak = key_peaks[key_peaks.size() / 2];
        }
        if (ref_peak > 0.02f) {
            const float gain = std::clamp(0.85f / ref_peak, 0.25f, 4.0f);
            if (std::abs(gain - 1.0f) > 1e-3f) {
                for (uint16_t s = 0; s < kTotalSoundSlots; ++s) {
                    if (s == kSlotMarginBell) {
                        continue;
                    }
                    for (auto& buf : staged[s]) {
                        for (float& v : buf.samples) {
                            v = std::clamp(v * gain, -0.98f, 0.98f);
                        }
                    }
                }
            }
        }
    }

    for (uint16_t s = 0; s < kTotalSoundSlots; ++s) {
        if (!staged[s].empty()) {
            result->set_slot(s, std::move(staged[s]));
        } else {
            const uint16_t n = bank->raw_variant_count(s);
            for (uint16_t idx = 0; idx < n; ++idx) {
                if (const auto* b = bank->get(s, idx)) {
                    result->add_sample(s, *b);
                }
            }
        }
    }
    return result;
}

}  // namespace typewriter
