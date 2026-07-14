#include "AkiCore.h"

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <cmath>
#include <cstdint>
#include <string>

namespace {

int Fail(const std::string& message) {
    std::cerr << "FAIL: " << message << '\n';
    return 1;
}

} // namespace

int main(int argc, char** argv) {
    if (aki::Hex4(0x5f) != "005F") return Fail("Hex4 formatting");
    if (aki::Hex8(0x12b34e0) != "012B34E0") return Fail("Hex8 formatting");
    if (aki::RateConfidenceText(aki::RateConfidence::RomDerived) != "ROM-derived") {
        return Fail("confidence text");
    }

    if (argc == 1) {
        std::cout << "Core utility smoke tests passed.\n";
        std::cout << "Pass a NWXE or NA2J ROM path to run the full parser/decoder smoke test.\n";
        return 0;
    }

    const std::filesystem::path romPath = argv[1];
    aki::LoadedRom rom;
    std::string error;
    if (!aki::LoadRom(romPath, rom, error)) return Fail(error);

    aki::LabelDatabase labels;
    std::filesystem::path dataDirectory = argc >= 3 ? argv[2] : std::filesystem::path("data");
    const std::filesystem::path labelFile = rom.profile->id == aki::GameId::WrestleMania2000
        ? dataDirectory / "wm2k_sounds.csv"
        : dataDirectory / "vpw2_sounds.csv";
    if (!labels.loadCsv(labelFile, &error)) return Fail(error);
    if (!aki::ParseAkiBanks(rom, &labels, error)) return Fail(error);
    if (rom.sounds.empty()) return Fail("no sounds parsed");

    const aki::SoundRecord* target = nullptr;
    if (rom.profile->id == aki::GameId::WrestleMania2000) {
        for (const auto& sound : rom.sounds) {
            if (sound.bankId == 1 && sound.soundId == 0x005F) {
                target = &sound;
                break;
            }
        }
        if (!target) return Fail("WM2000 Bank 01 / 005F not found");
        if (!target->label.rate.primaryHz || *target->label.rate.primaryHz != 33038) {
            return Fail("WM2000 Bank 01 / 005F rate trace did not resolve to 33038 Hz");
        }
    } else {
        if (rom.sounds.size() != 516) {
            return Fail("VPW2 did not parse all 516 waveform records");
        }

        const aki::SoundRecord* thunder = nullptr;
        const aki::SoundRecord* theme = nullptr;
        const aki::SoundRecord* announcer = nullptr;
        const aki::SoundRecord* wrestlerVoice = nullptr;
        for (const auto& sound : rom.sounds) {
            if (sound.bankId == 1 && sound.soundId == 0x0037) thunder = &sound;
            if (sound.bankId == 2 && sound.soundId == 0x0000) theme = &sound;
            if (sound.bankId == 3 && sound.soundId == 0x0000) announcer = &sound;
            if (sound.bankId == 6 && sound.soundId == 0x0004) wrestlerVoice = &sound;
        }
        if (!thunder || !theme || !announcer || !wrestlerVoice) {
            return Fail("VPW2 validation targets were not found");
        }
        if (!thunder->label.rate.primaryHz ||
            *thunder->label.rate.primaryHz != 11429 ||
            thunder->coarseTuneSemitones != 1 ||
            thunder->pitchKeys.empty() ||
            thunder->pitchKeys.front() != 0x1F) {
            return Fail("VPW2 Bank 01 / 0037 ROM rate trace failed");
        }
        if (!theme->label.rate.primaryHz ||
            *theme->label.rate.primaryHz != 22050 ||
            std::find(theme->label.rate.alternateHz.begin(),
                      theme->label.rate.alternateHz.end(),
                      21576) == theme->label.rate.alternateHz.end()) {
            return Fail("VPW2 Bank 02 reference/ROM rate evidence failed");
        }
        if (!announcer->label.rate.primaryHz ||
            *announcer->label.rate.primaryHz != 6796 ||
            announcer->label.rate.confidence != aki::RateConfidence::RomDerived) {
            return Fail("VPW2 announcer-bank ROM rate trace failed");
        }
        if (!wrestlerVoice->label.rate.primaryHz ||
            *wrestlerVoice->label.rate.primaryHz != 11025 ||
            std::find(wrestlerVoice->label.rate.alternateHz.begin(),
                      wrestlerVoice->label.rate.alternateHz.end(),
                      11429) == wrestlerVoice->label.rate.alternateHz.end()) {
            return Fail("VPW2 wrestler-voice reference/ROM rate evidence failed");
        }
        target = thunder;
    }

    const auto decoded = aki::DecodeSelectedSound(rom, *target, error);
    if (!error.empty()) return Fail(error);
    if (decoded.empty()) return Fail("decoder returned no samples");
    if (decoded.size() != target->decodedSampleCount()) return Fail("decoded size mismatch");

    std::vector<uint8_t> reencoded;
    uint32_t paddedSamples = 0;
    if (!aki::EncodePcmWithOriginalBook(*target, decoded, reencoded,
                                        paddedSamples, error)) {
        return Fail("VADPCM re-encode failed: " + error);
    }
    if (paddedSamples != decoded.size()) {
        return Fail("VADPCM re-encode changed an aligned decoded length");
    }
    if (reencoded.size() > target->slotCapacityBytes()) {
        return Fail("round-trip VADPCM did not fit the original slot");
    }

    aki::LoadedRom patched = rom;
    aki::SoundRecord* patchedTarget = nullptr;
    for (auto& sound : patched.sounds) {
        if (sound.bankId == target->bankId &&
            sound.soundId == target->soundId) {
            patchedTarget = &sound;
            break;
        }
    }
    if (!patchedTarget) return Fail("patched target lookup failed");

    aki::WavPcm16 replacementWav;
    replacementWav.sampleRate =
        target->label.rate.primaryHz.value_or(22050);
    replacementWav.sourceChannels = 1;
    replacementWav.monoSamples = decoded;
    aki::ReplacementResult replacementResult;
    if (!aki::ReplaceSoundPcm(patched, *patchedTarget, replacementWav,
                              replacementResult, error)) {
        return Fail("in-place replacement failed: " + error);
    }
    const auto roundTrip =
        aki::DecodeSelectedSound(patched, *patchedTarget, error);
    if (!error.empty() || roundTrip.size() != decoded.size()) {
        return Fail("round-trip decode failed");
    }

    long double signal = 0.0L;
    long double noise = 0.0L;
    for (size_t i = 0; i < decoded.size(); ++i) {
        const long double original = decoded[i];
        const long double difference =
            static_cast<long double>(decoded[i]) - roundTrip[i];
        signal += original * original;
        noise += difference * difference;
    }
    const double snr = noise == 0.0L
        ? 999.0
        : 10.0 * std::log10(static_cast<double>(signal / noise));
    if (snr < 12.0) {
        return Fail("VADPCM round-trip quality below 12 dB SNR");
    }

    uint32_t crc1 = 0;
    uint32_t crc2 = 0;
    if (!aki::RepairN64Crc6102(patched.z64, crc1, crc2, error)) {
        return Fail("N64 CRC repair failed: " + error);
    }
    if (crc1 == 0 || crc2 == 0) return Fail("N64 CRC repair returned zero");

    aki::LoadedRom oversized = rom;
    aki::SoundRecord* oversizedTarget = nullptr;
    for (auto& sound : oversized.sounds) {
        if (sound.bankId == target->bankId &&
            sound.soundId == target->soundId) {
            oversizedTarget = &sound;
            break;
        }
    }
    if (!oversizedTarget) return Fail("oversized target lookup failed");
    aki::WavPcm16 oversizedWav;
    oversizedWav.sampleRate = target->label.rate.primaryHz.value_or(22050);
    oversizedWav.sourceChannels = 1;
    oversizedWav.monoSamples = decoded;
    oversizedWav.monoSamples.insert(oversizedWav.monoSamples.end(), 160, 0);
    aki::ReplacementResult oversizedResult;
    const bool oversizedOk = aki::ReplaceSoundPcm(
        oversized, *oversizedTarget, oversizedWav, oversizedResult, error);
    if (oversizedOk) {
        if (!oversizedResult.bankRepacked ||
            oversizedResult.encodedBytes <= target->slotCapacityBytes()) {
            return Fail("oversized replacement did not exercise bank-local TBL repack");
        }
    } else if (error.find("TBL is too large") == std::string::npos) {
        return Fail("oversized replacement failed with an unexpected error: " + error);
    }

    // Regression guard for v0.4.1: a bank repack must not zero or alter the
    // following sequence/control data that lives between one bank's exact TBL
    // end and the next CTL. The normal round-trip replacement above should
    // only touch the selected bank's actual waveform extent and CTL records.
    if (rom.profile->id == aki::GameId::WrestleMania2000) {
        const size_t protectedOffset = 0x0143FD70; // WM2000 Bank 02 sequence object
        if (!std::equal(rom.z64.begin() + protectedOffset,
                        rom.z64.begin() + protectedOffset + 0x100,
                        patched.z64.begin() + protectedOffset)) {
            return Fail("WM2000 protected entrance sequence data was modified by bank repack");
        }
    } else if (rom.profile->id == aki::GameId::VirtualProWrestling2) {
        const size_t protectedOffset = 0x0156E7D0; // VPW2 Bank 02 sequence object
        if (!std::equal(rom.z64.begin() + protectedOffset,
                        rom.z64.begin() + protectedOffset + 0x100,
                        patched.z64.begin() + protectedOffset)) {
            return Fail("VPW2 protected entrance sequence data was modified by bank repack");
        }
    }

    if (argc >= 4) {
        const uint32_t rate = target->label.rate.primaryHz.value_or(22050);
        if (!aki::WriteMonoPcm16Wav(argv[3], decoded, rate, error)) return Fail(error);
        std::cout << "Exported decoder verification WAV: " << argv[3] << '\n';
    }

    std::cout << "PASS: " << rom.profile->displayName << '\n';
    std::cout << "Sounds parsed: " << rom.sounds.size() << '\n';
    std::cout << "Decoded target: bank " << aki::Hex4(target->bankId)
              << " / " << aki::Hex4(target->soundId)
              << " -> " << decoded.size() << " PCM samples\n";
    std::cout << "Round-trip encoder SNR: " << snr << " dB\n";
    std::cout << "Repaired CRC: " << aki::Hex8(crc1)
              << " / " << aki::Hex8(crc2) << "\n";
    return 0;
}
