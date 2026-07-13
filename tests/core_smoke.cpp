#include "AkiCore.h"

#include <filesystem>
#include <iostream>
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
        target = &rom.sounds.front();
    }

    const auto decoded = aki::DecodeSelectedSound(rom, *target, error);
    if (!error.empty()) return Fail(error);
    if (decoded.empty()) return Fail("decoder returned no samples");
    if (decoded.size() != target->decodedSampleCount()) return Fail("decoded size mismatch");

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
    return 0;
}
