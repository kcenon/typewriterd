#include "typewriter/audio/pack_importer.hpp"

#include "typewriter/core/json.hpp"
#include "typewriter/core/path_utils.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <vector>

namespace typewriter {
namespace {

bool is_safe_rel_path(const std::filesystem::path& base,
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

std::string sanitize_pack_name(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (char c : raw) {
        const unsigned char uc = static_cast<unsigned char>(c);
        if (std::isalnum(uc) || c == '-' || c == '_') {
            out.push_back(static_cast<char>(std::tolower(uc)));
        } else if (c == ' ') {
            out.push_back('-');
        }
    }
    return out.empty() ? std::string("imported-pack") : out;
}

bool decode_mono_audio(const std::filesystem::path& full_path,
                       double target_sr,
                       const FallbackDecoderFn& fallback_decoder,
                       SampleBuffer& out,
                       std::string& err) {
    std::string ext = path_to_utf8(full_path.extension());
    for (char& c : ext) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (ext == ".wav") {
        return load_wav_file(full_path, target_sr, out, err);
    }
    if (fallback_decoder) {
        return fallback_decoder(full_path, target_sr, out, err);
    }
    err = "no decoder available for audio file: " + path_to_utf8(full_path);
    return false;
}

bool write_mono_as_stereo_wav(const std::filesystem::path& dst,
                              const float* mono,
                              size_t frames,
                              double sample_rate) {
    if (!mono || frames == 0) {
        return false;
    }
    std::vector<float> stereo(frames * 2, 0.0f);
    const size_t fade = std::min<size_t>(frames / 4, static_cast<size_t>(sample_rate * 0.001));
    for (size_t i = 0; i < frames; ++i) {
        float env = 1.0f;
        if (fade > 0) {
            if (i < fade) {
                env = static_cast<float>(i) / static_cast<float>(fade);
            } else if (frames - 1 - i < fade) {
                env = static_cast<float>(frames - 1 - i) / static_cast<float>(fade);
            }
        }
        const float v = std::clamp(mono[i] * env, -1.0f, 1.0f);
        stereo[i * 2] = v;
        stereo[i * 2 + 1] = v;
    }
    return write_wav_file(dst, stereo.data(), frames, sample_rate);
}

std::string mechvibes_key_slot(const std::string& key_id) {
    if (key_id == "57") return "space";
    if (key_id == "28" || key_id == "3612") return "return";
    if (key_id == "14") return "backspace";
    if (key_id == "15") return "tab";
    if (key_id == "1") return "escape";
    if (key_id == "42" || key_id == "54") return "modifier_shift";
    if (key_id == "29" || key_id == "3613") return "modifier_control";
    if (key_id == "56" || key_id == "3640") return "modifier_option";
    if (key_id == "3675" || key_id == "3676") return "modifier_command";
    if (key_id == "58") return "caps_lock";
    if (key_id == "57416" || key_id == "57419" || key_id == "57421" || key_id == "57424") return "arrow";
    if (key_id == "57427") return "forward_delete";
    return "normal";
}

std::string mechvibes_v2_key_slot(const std::string& code) {
    if (code == "Space") return "space";
    if (code == "Enter" || code == "NumpadEnter") return "return";
    if (code == "Backspace") return "backspace";
    if (code == "Delete") return "forward_delete";
    if (code == "Tab") return "tab";
    if (code == "Escape") return "escape";
    if (code == "ShiftLeft" || code == "ShiftRight") return "modifier_shift";
    if (code == "ControlLeft" || code == "ControlRight") return "modifier_control";
    if (code == "AltLeft" || code == "AltRight") return "modifier_option";
    if (code == "MetaLeft" || code == "MetaRight") return "modifier_command";
    if (code == "CapsLock") return "caps_lock";
    if (code.rfind("Arrow", 0) == 0) return "arrow";
    if (code == "Home" || code == "End" || code == "PageUp" || code == "PageDown") {
        return "navigation";
    }
    if (code.size() >= 2 && code[0] == 'F' &&
        std::isdigit(static_cast<unsigned char>(code[1]))) {
        return "function_key";
    }
    return "normal";
}

bool is_modifier_slot(const std::string& slot) {
    return slot == "modifier_shift" || slot == "modifier_control" ||
           slot == "modifier_option" || slot == "modifier_command" ||
           slot == "caps_lock";
}

bool write_pack_manifest(const std::filesystem::path& pack_dir,
                         const std::string& pack_name,
                         const std::map<std::string, std::vector<std::string>>& slot_files,
                         std::string& err) {
    JsonValue::Object root;
    root.emplace("name", pack_name);
    for (const auto& [slot, files] : slot_files) {
        if (files.empty()) {
            continue;
        }
        JsonValue::Array arr;
        for (const auto& f : files) {
            arr.emplace_back(f);
        }
        root.emplace(slot, JsonValue(std::move(arr)));
    }
    std::ofstream out(pack_dir / "pack.json", std::ios::trunc);
    if (!out.is_open()) {
        err = "cannot write destination pack.json";
        return false;
    }
    out << JsonValue(std::move(root)).dump(true) << '\n';
    if (!out.good()) {
        err = "failed writing pack.json";
        return false;
    }
    return true;
}

bool import_mechvibes_pack(const std::filesystem::path& source_dir,
                           const std::filesystem::path& dest_dir,
                           const std::string& final_name,
                           const FallbackDecoderFn& fallback_decoder,
                           ImportedPackSummary& summary,
                           std::string& err) {
    std::ifstream in(source_dir / "config.json");
    if (!in.is_open()) {
        err = "cannot open Mechvibes config.json";
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    JsonValue root;
    if (!JsonValue::parse(ss.str(), root, err)) {
        return false;
    }
    if (!root.is_object()) {
        err = "Mechvibes config.json must be an object";
        return false;
    }

    if (const auto* defs_v2 = root.find("definitions"); defs_v2 && defs_v2->as_object()) {
        const auto* audio_val = root.find("audio_file");
        if (!audio_val || !audio_val->as_string() || audio_val->as_string()->empty()) {
            audio_val = root.find("sound");
        }
        if (!audio_val || !audio_val->as_string() || audio_val->as_string()->empty()) {
            err = "Mechvibes v2 config.json missing 'audio_file'";
            return false;
        }
        const std::filesystem::path rel_sound = path_from_utf8(*audio_val->as_string());
        if (!is_safe_rel_path(source_dir, rel_sound)) {
            err = "unsafe audio_file path in Mechvibes v2 config.json";
            return false;
        }
        SampleBuffer sprite;
        if (!decode_mono_audio(source_dir / rel_sound, kCanonicalSampleRate,
                               fallback_decoder, sprite, err)) {
            return false;
        }
        if (sprite.samples.empty()) {
            err = "decoded v2 sprite audio is empty";
            return false;
        }

        summary.format = "mechvibes-v2";
        std::map<std::string, std::vector<std::string>> slot_files;
        size_t written = 0;

        auto slice_v2 = [&](const JsonValue::Array& span,
                            const std::string& slot,
                            const std::string& code,
                            const std::string& phase,
                            size_t cap) -> bool {
            if (span.size() < 2 || !span[0].as_number() || !span[1].as_number()) {
                return true;
            }
            if (slot_files[slot].size() >= cap) {
                return true;
            }
            const double start_ms = std::max(0.0, *span[0].as_number());
            const double end_ms = *span[1].as_number();
            if (end_ms <= start_ms + 5.0) {
                return true;
            }
            const double dur_ms = std::min(1500.0, end_ms - start_ms);
            const size_t start = static_cast<size_t>(start_ms * 0.001 * kCanonicalSampleRate);
            const size_t len = static_cast<size_t>(dur_ms * 0.001 * kCanonicalSampleRate);
            if (start >= sprite.samples.size()) {
                return true;
            }
            const size_t end = std::min(sprite.samples.size(), start + len);
            if (end <= start + 8) {
                return true;
            }
            const std::string out_rel =
                "mv2_" + phase + "_" + sanitize_pack_name(code) + ".wav";
            if (!write_mono_as_stereo_wav(dest_dir / out_rel,
                                          sprite.samples.data() + start,
                                          end - start,
                                          kCanonicalSampleRate)) {
                err = "failed writing WAV slice: " + out_rel;
                return false;
            }
            slot_files[slot].push_back(out_rel);
            ++written;
            return true;
        };

        for (const auto& [code, def_val] : *defs_v2->as_object()) {
            const auto* t_val = def_val.find("timing");
            if (!t_val || !t_val->as_array() || t_val->as_array()->empty()) {
                continue;
            }
            const auto& timing = *t_val->as_array();
            const std::string slot = mechvibes_v2_key_slot(code);
            if (const auto* down_arr = timing[0].as_array()) {
                const size_t down_cap = (slot == "normal") ? 8u : 12u;
                if (!slice_v2(*down_arr, slot, code, "down", down_cap)) {
                    return false;
                }
            }
            if (timing.size() >= 2) {
                if (const auto* up_arr = timing[1].as_array()) {
                    const std::string up_slot =
                        is_modifier_slot(slot) ? "modifier_up" : "key_up";
                    const size_t up_cap = is_modifier_slot(slot) ? 4u : 6u;
                    if (!slice_v2(*up_arr, up_slot, code, "up", up_cap)) {
                        return false;
                    }
                }
            }
        }

        if (written == 0) {
            err = "no valid timing slices found in Mechvibes v2 config.json";
            return false;
        }
        if (!write_pack_manifest(dest_dir, final_name, slot_files, err)) {
            return false;
        }
        summary.pack_name = final_name;
        summary.samples_written = written;
        return true;
    }

    const auto* defines_val = root.find("defines");
    if (!defines_val || !defines_val->as_object()) {
        err = "Mechvibes config.json missing object 'defines'";
        return false;
    }
    const auto& defines = *defines_val->as_object();

    std::string mode = "single";
    if (const auto* m = root.find("key_define_type"); m && m->as_string() && !m->as_string()->empty()) {
        mode = *m->as_string();
    }

    std::map<std::string, std::vector<std::string>> slot_files;
    size_t written = 0;

    if (mode == "single") {
        const auto* sound_val = root.find("sound");
        if (!sound_val || !sound_val->as_string() || sound_val->as_string()->empty()) {
            err = "Mechvibes single-mode config.json missing 'sound' path";
            return false;
        }
        const std::filesystem::path rel_sound = path_from_utf8(*sound_val->as_string());
        if (!is_safe_rel_path(source_dir, rel_sound)) {
            err = "unsafe sound file path in config.json";
            return false;
        }
        SampleBuffer sprite;
        if (!decode_mono_audio(source_dir / rel_sound, kCanonicalSampleRate,
                               fallback_decoder, sprite, err)) {
            return false;
        }
        if (sprite.samples.empty()) {
            err = "decoded sprite audio is empty";
            return false;
        }

        summary.format = "mechvibes-single";
        for (const auto& [key_id, def_val] : defines) {
            const auto* arr = def_val.as_array();
            if (!arr || arr->size() < 2 ||
                !(*arr)[0].as_number() || !(*arr)[1].as_number()) {
                continue;
            }
            const std::string slot = mechvibes_key_slot(key_id);
            if (slot == "normal" && slot_files["normal"].size() >= 8) {
                continue;
            }
            const double off_ms = std::max(0.0, *(*arr)[0].as_number());
            const double dur_ms = std::max(5.0, *(*arr)[1].as_number());
            const size_t start = static_cast<size_t>(off_ms * 0.001 * kCanonicalSampleRate);
            const size_t len = static_cast<size_t>(dur_ms * 0.001 * kCanonicalSampleRate);
            if (start >= sprite.samples.size()) {
                continue;
            }
            const size_t end = std::min(sprite.samples.size(), start + len);
            if (end <= start + 8) {
                continue;
            }
            const std::string out_rel = "mv_" + sanitize_pack_name(key_id) + ".wav";
            if (!write_mono_as_stereo_wav(dest_dir / out_rel,
                                          sprite.samples.data() + start,
                                          end - start,
                                          kCanonicalSampleRate)) {
                err = "failed writing WAV slice: " + out_rel;
                return false;
            }
            slot_files[slot].push_back(out_rel);
            ++written;
        }
    } else if (mode == "multi") {
        summary.format = "mechvibes-multi";
        std::map<std::string, std::string> copied_rel_by_src;
        for (const auto& [key_id, def_val] : defines) {
            const auto* rel_s = def_val.as_string();
            if (!rel_s || rel_s->empty()) {
                continue;
            }
            const std::string slot = mechvibes_key_slot(key_id);
            if (slot == "normal" && slot_files["normal"].size() >= 12) {
                continue;
            }
            const std::filesystem::path rel = path_from_utf8(*rel_s);
            if (!is_safe_rel_path(source_dir, rel)) {
                err = "unsafe path in multi-mode defines: " + *rel_s;
                return false;
            }
            const std::filesystem::path full = source_dir / rel;
            if (!std::filesystem::exists(full)) {
                continue;
            }
            std::string dst_rel;
            if (const auto it = copied_rel_by_src.find(*rel_s); it != copied_rel_by_src.end()) {
                dst_rel = it->second;
            } else {
                SampleBuffer clip;
                if (!decode_mono_audio(full, kCanonicalSampleRate, fallback_decoder, clip, err)) {
                    return false;
                }
                dst_rel = "mv_" + std::to_string(written) + "_" + sanitize_pack_name(key_id) + ".wav";
                if (!write_mono_as_stereo_wav(dest_dir / dst_rel,
                                              clip.samples.data(),
                                              clip.samples.size(),
                                              kCanonicalSampleRate)) {
                    err = "failed writing clip: " + dst_rel;
                    return false;
                }
                copied_rel_by_src[*rel_s] = dst_rel;
                ++written;
            }
            slot_files[slot].push_back(dst_rel);
        }
    } else {
        err = "unsupported Mechvibes key_define_type: " + mode;
        return false;
    }

    if (written == 0) {
        err = "no valid keystroke samples found in Mechvibes config.json";
        return false;
    }
    if (!write_pack_manifest(dest_dir, final_name, slot_files, err)) {
        return false;
    }
    summary.pack_name = final_name;
    summary.samples_written = written;
    return true;
}

bool import_bucklespring_dir(const std::filesystem::path& source_dir,
                             const std::filesystem::path& dest_dir,
                             const std::string& final_name,
                             ImportedPackSummary& summary,
                             std::string& err) {
    std::error_code ec;
    std::vector<std::filesystem::path> wavs;
    for (const auto& entry : std::filesystem::directory_iterator(source_dir, ec)) {
        if (!entry.is_regular_file(ec)) {
            continue;
        }
        std::string ext = path_to_utf8(entry.path().extension());
        for (char& c : ext) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (ext == ".wav") {
            wavs.push_back(entry.path());
        }
    }
    if (wavs.empty()) {
        err = "no config.json or .wav files found in source directory";
        return false;
    }
    std::sort(wavs.begin(), wavs.end());

    std::map<std::string, std::vector<std::string>> slot_files;
    size_t written = 0;

    for (const auto& src_file : wavs) {
        const std::string fname = path_to_utf8(src_file.filename());
        std::string lower = fname;
        for (char& c : lower) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        // Validate WAV decodability before copying
        SampleBuffer check;
        std::string wav_err;
        if (!load_wav_file(src_file, kCanonicalSampleRate, check, wav_err)) {
            continue;
        }
        std::filesystem::copy_file(
            src_file, dest_dir / fname, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) {
            err = "failed copying wav file: " + fname;
            return false;
        }
        ++written;

        if (lower.ends_with("-0.wav")) {
            if (slot_files["key_up"].size() < 8) {
                slot_files["key_up"].push_back(fname);
            }
        } else if (lower.starts_with("39-")) {
            slot_files["space"].push_back(fname);
        } else if (lower.starts_with("1c-")) {
            slot_files["return"].push_back(fname);
        } else if (lower.starts_with("0e-")) {
            slot_files["backspace"].push_back(fname);
        } else if (lower.starts_with("0f-")) {
            slot_files["tab"].push_back(fname);
        } else if (lower.starts_with("01-")) {
            slot_files["escape"].push_back(fname);
        } else if (lower.starts_with("2a-") || lower.starts_with("36-")) {
            slot_files["modifier_shift"].push_back(fname);
        } else if (slot_files["normal"].size() < 12) {
            slot_files["normal"].push_back(fname);
        }
    }

    if (written == 0) {
        err = "no readable WAV files found in directory";
        return false;
    }
    if (!write_pack_manifest(dest_dir, final_name, slot_files, err)) {
        return false;
    }
    summary.pack_name = final_name;
    summary.format = "bucklespring";
    summary.samples_written = written;
    return true;
}

}  // namespace

bool import_external_pack(const std::filesystem::path& source_dir,
                          const std::filesystem::path& dest_packs_dir,
                          const std::string& target_pack_name,
                          const FallbackDecoderFn& fallback_decoder,
                          ImportedPackSummary& summary,
                          std::string& err) {
    summary = ImportedPackSummary{};
    std::error_code ec;
    if (!std::filesystem::exists(source_dir, ec) || !std::filesystem::is_directory(source_dir, ec)) {
        err = "source pack directory does not exist: " + path_to_utf8(source_dir);
        return false;
    }

    const std::string raw_name =
        target_pack_name.empty() ? path_to_utf8(source_dir.filename()) : target_pack_name;
    const std::string final_name = sanitize_pack_name(raw_name);
    const std::filesystem::path dest_dir = dest_packs_dir / final_name;
    std::filesystem::create_directories(dest_dir, ec);
    if (ec) {
        err = "failed creating destination pack directory: " + ec.message();
        return false;
    }

    if (std::filesystem::exists(source_dir / "config.json", ec)) {
        return import_mechvibes_pack(
            source_dir, dest_dir, final_name, fallback_decoder, summary, err);
    }
    return import_bucklespring_dir(source_dir, dest_dir, final_name, summary, err);
}

}  // namespace typewriter
