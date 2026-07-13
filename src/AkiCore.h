#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace aki {

enum class GameId {
    Unknown,
    WrestleMania2000,
    VirtualProWrestling2,
};

enum class RomByteOrder {
    Unknown,
    Z64BigEndian,
    V64ByteSwapped,
    N64LittleEndian,
};

enum class RateConfidence {
    Unknown,
    ReferenceEstimate,
    RomDerived,
    ConfirmedReference,
    ManualOverride,
};

struct BankDefinition {
    uint16_t bankId = 0;
    uint32_t controlOffset = 0;
    uint32_t waveOffset = 0;
    std::string description;
};

struct GameProfile {
    GameId id = GameId::Unknown;
    std::string gameCode;
    std::string displayName;
    std::string knownSha1;
    std::vector<BankDefinition> banks;
};

struct RateInfo {
    std::optional<uint32_t> primaryHz;
    std::vector<uint32_t> alternateHz;
    RateConfidence confidence = RateConfidence::Unknown;
    std::string method;
    std::string note;
};

struct SoundLabel {
    std::string name;
    RateInfo rate;
};

struct SoundRecord {
    uint16_t bankId = 0;
    uint16_t soundId = 0;
    uint32_t controlRecordOffset = 0;
    uint32_t waveDataOffset = 0;
    uint32_t encodedBytes = 0;
    uint32_t loopStart = 0;
    uint32_t loopEnd = 0;
    uint32_t predictorOrder = 0;
    uint32_t predictorCount = 0;
    std::vector<int16_t> predictorBook;
    SoundLabel label;

    [[nodiscard]] uint32_t decodedSampleCount() const;
};

struct LoadedRom {
    std::filesystem::path sourcePath;
    RomByteOrder originalByteOrder = RomByteOrder::Unknown;
    std::vector<uint8_t> z64;
    std::string title;
    std::string gameCode;
    std::string sha1;
    const GameProfile* profile = nullptr;
    std::vector<SoundRecord> sounds;
};

class LabelDatabase {
public:
    bool loadCsv(const std::filesystem::path& path, std::string* error = nullptr);
    [[nodiscard]] std::optional<SoundLabel> find(uint16_t bankId, uint16_t soundId) const;

private:
    std::map<uint32_t, SoundLabel> labels_;
};

const GameProfile& WrestleMania2000Profile();
const GameProfile& VirtualProWrestling2Profile();
const GameProfile* DetectProfile(const std::string& gameCode);

bool LoadRom(const std::filesystem::path& path, LoadedRom& out, std::string& error);
bool ParseAkiBanks(LoadedRom& rom, const LabelDatabase* labels, std::string& error);
void ApplyProfileRateRules(LoadedRom& rom);

std::vector<int16_t> DecodeSelectedSound(const LoadedRom& rom, const SoundRecord& sound, std::string& error);
bool WriteMonoPcm16Wav(const std::filesystem::path& path,
                       const std::vector<int16_t>& samples,
                       uint32_t sampleRate,
                       std::string& error);
bool ExportSoundToWav(const LoadedRom& rom,
                      const SoundRecord& sound,
                      uint32_t sampleRate,
                      const std::filesystem::path& path,
                      std::string& error);
bool ExportMetadataCsv(const LoadedRom& rom,
                       const std::filesystem::path& path,
                       std::string& error);

std::string RateConfidenceText(RateConfidence confidence);
std::string Hex4(uint32_t value);
std::string Hex8(uint32_t value);

} // namespace aki
