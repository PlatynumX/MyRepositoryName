#define UNICODE
#define _UNICODE

#include "AkiCore.h"

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <mmsystem.h>
#include <shellapi.h>

#include <algorithm>
#include <cctype>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <optional>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "shell32.lib")

namespace {

constexpr wchar_t kWindowClass[] = L"AKISoundStudioWindow";
constexpr wchar_t kAppTitle[] = L"AKI Sound Studio 0.1";

constexpr int IDC_OPEN_ROM = 1001;
constexpr int IDC_EXPORT_CSV = 1002;
constexpr int IDC_BANK_FILTER = 1003;
constexpr int IDC_SEARCH = 1004;
constexpr int IDC_SOUND_LIST = 1005;
constexpr int IDC_DETAILS = 1006;
constexpr int IDC_RATE = 1007;
constexpr int IDC_PLAY = 1008;
constexpr int IDC_STOP = 1009;
constexpr int IDC_EXPORT_WAV = 1010;
constexpr int IDC_OPEN_FOLDER = 1011;
constexpr int IDC_ROM_SUMMARY = 1012;
constexpr int IDC_STATUS = 1013;

constexpr int ID_FILE_OPEN = 40001;
constexpr int ID_FILE_EXPORT_WAV = 40002;
constexpr int ID_FILE_EXPORT_CSV = 40003;
constexpr int ID_FILE_EXIT = 40004;
constexpr int ID_PLAY_SELECTED = 40005;
constexpr int ID_STOP_PLAYBACK = 40006;
constexpr int ID_HELP_ABOUT = 40007;

struct AppState {
    HWND mainWindow = nullptr;
    HWND openButton = nullptr;
    HWND exportCsvButton = nullptr;
    HWND bankCombo = nullptr;
    HWND searchEdit = nullptr;
    HWND soundList = nullptr;
    HWND detailsEdit = nullptr;
    HWND rateEdit = nullptr;
    HWND playButton = nullptr;
    HWND stopButton = nullptr;
    HWND exportWavButton = nullptr;
    HWND openFolderButton = nullptr;
    HWND romSummary = nullptr;
    HWND status = nullptr;

    std::filesystem::path executableDirectory;
    std::filesystem::path dataDirectory;
    std::filesystem::path lastExportDirectory;
    std::filesystem::path temporaryPreview;

    aki::LoadedRom rom;
    aki::LabelDatabase labels;
    std::vector<size_t> visibleIndices;
    bool romLoaded = false;
};

AppState gApp;

std::wstring Utf8ToWide(const std::string& text) {
    if (text.empty()) return {};
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                           static_cast<int>(text.size()), nullptr, 0);
    if (count <= 0) {
        return std::wstring(text.begin(), text.end());
    }
    std::wstring output(static_cast<size_t>(count), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                        static_cast<int>(text.size()), output.data(), count);
    return output;
}

std::string WideToUtf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int count = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                          nullptr, 0, nullptr, nullptr);
    if (count <= 0) return {};
    std::string output(static_cast<size_t>(count), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                        output.data(), count, nullptr, nullptr);
    return output;
}

std::wstring GetWindowTextString(HWND window) {
    const int length = GetWindowTextLengthW(window);
    if (length <= 0) return {};
    std::wstring value(static_cast<size_t>(length) + 1, L'\0');
    GetWindowTextW(window, value.data(), length + 1);
    value.resize(static_cast<size_t>(length));
    return value;
}

std::wstring ToLower(std::wstring value) {
    std::transform(value.begin(), value.end(), value.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(towlower(ch));
    });
    return value;
}

void ShowError(const std::wstring& message) {
    MessageBoxW(gApp.mainWindow, message.c_str(), kAppTitle, MB_OK | MB_ICONERROR);
}

void ShowInfo(const std::wstring& message) {
    MessageBoxW(gApp.mainWindow, message.c_str(), kAppTitle, MB_OK | MB_ICONINFORMATION);
}

void SetStatus(const std::wstring& text) {
    SetWindowTextW(gApp.status, text.c_str());
}

std::filesystem::path ModuleDirectory() {
    std::vector<wchar_t> buffer(32768);
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size()) return std::filesystem::current_path();
    return std::filesystem::path(std::wstring(buffer.data(), length)).parent_path();
}

std::filesystem::path FindDataDirectory(const std::filesystem::path& executableDirectory) {
    const std::vector<std::filesystem::path> candidates{
        executableDirectory / L"data",
        executableDirectory.parent_path() / L"data",
        std::filesystem::current_path() / L"data",
    };
    for (const auto& candidate : candidates) {
        if (std::filesystem::exists(candidate / L"vpw2_sounds.csv") &&
            std::filesystem::exists(candidate / L"wm2k_sounds.csv")) {
            return candidate;
        }
    }
    return executableDirectory / L"data";
}

std::wstring OpenRomDialog() {
    wchar_t filename[32768]{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = gApp.mainWindow;
    dialog.lpstrFilter = L"Nintendo 64 ROMs (*.z64;*.v64;*.n64;*.rom;*.bak)\0*.z64;*.v64;*.n64;*.rom;*.bak\0All files (*.*)\0*.*\0";
    dialog.lpstrFile = filename;
    dialog.nMaxFile = static_cast<DWORD>(std::size(filename));
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;
    dialog.lpstrTitle = L"Open VPW2 or WrestleMania 2000 ROM";
    if (!GetOpenFileNameW(&dialog)) return {};
    return filename;
}

std::wstring SaveFileDialog(const wchar_t* title,
                            const wchar_t* filter,
                            const wchar_t* defaultExtension,
                            const std::wstring& suggestedName) {
    wchar_t filename[32768]{};
    const size_t copyLength = std::min(suggestedName.size(), std::size(filename) - 1);
    std::copy_n(suggestedName.data(), copyLength, filename);
    filename[copyLength] = L'\0';
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = gApp.mainWindow;
    dialog.lpstrFilter = filter;
    dialog.lpstrFile = filename;
    dialog.nMaxFile = static_cast<DWORD>(std::size(filename));
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_EXPLORER;
    dialog.lpstrTitle = title;
    dialog.lpstrDefExt = defaultExtension;
    if (!gApp.lastExportDirectory.empty()) dialog.lpstrInitialDir = gApp.lastExportDirectory.c_str();
    if (!GetSaveFileNameW(&dialog)) return {};
    return filename;
}

void EnableRomActions(bool enabled) {
    EnableWindow(gApp.exportCsvButton, enabled);
    EnableWindow(gApp.bankCombo, enabled);
    EnableWindow(gApp.searchEdit, enabled);
    EnableWindow(gApp.soundList, enabled);
    EnableWindow(gApp.detailsEdit, enabled);
    EnableWindow(gApp.rateEdit, enabled);
    EnableWindow(gApp.playButton, enabled);
    EnableWindow(gApp.stopButton, enabled);
    EnableWindow(gApp.exportWavButton, enabled);
    EnableWindow(gApp.openFolderButton, enabled);
}

std::optional<size_t> SelectedSoundIndex() {
    const int selected = ListView_GetNextItem(gApp.soundList, -1, LVNI_SELECTED);
    if (selected < 0) return std::nullopt;
    LVITEMW item{};
    item.mask = LVIF_PARAM;
    item.iItem = selected;
    if (!ListView_GetItem(gApp.soundList, &item)) return std::nullopt;
    const size_t index = static_cast<size_t>(item.lParam);
    if (index >= gApp.rom.sounds.size()) return std::nullopt;
    return index;
}

uint32_t SelectedRateOrZero() {
    const std::wstring value = GetWindowTextString(gApp.rateEdit);
    try {
        const unsigned long parsed = std::stoul(value);
        if (parsed == 0 || parsed > 384000) return 0;
        return static_cast<uint32_t>(parsed);
    } catch (...) {
        return 0;
    }
}

std::wstring RateDisplay(const aki::SoundRecord& sound) {
    if (!sound.label.rate.primaryHz) return L"Unknown";
    return std::to_wstring(*sound.label.rate.primaryHz);
}

std::wstring SoundDetails(const aki::SoundRecord& sound) {
    std::wostringstream out;
    out << L"Bank " << Utf8ToWide(aki::Hex4(sound.bankId))
        << L" / Sound " << Utf8ToWide(aki::Hex4(sound.soundId)) << L"\r\n";
    out << L"Name: " << (sound.label.name.empty() ? L"(unlabeled)" : Utf8ToWide(sound.label.name)) << L"\r\n\r\n";

    out << L"Sample rate: " << RateDisplay(sound) << L" Hz\r\n";
    out << L"Confidence: " << Utf8ToWide(aki::RateConfidenceText(sound.label.rate.confidence)) << L"\r\n";
    out << L"Method: " << (sound.label.rate.method.empty() ? L"Unknown" : Utf8ToWide(sound.label.rate.method)) << L"\r\n";
    if (!sound.label.rate.alternateHz.empty()) {
        out << L"Alternate playback-equivalent rates: ";
        for (size_t i = 0; i < sound.label.rate.alternateHz.size(); ++i) {
            if (i) out << L", ";
            out << sound.label.rate.alternateHz[i] << L" Hz";
        }
        out << L"\r\n";
    }
    if (!sound.label.rate.note.empty()) out << L"Notes: " << Utf8ToWide(sound.label.rate.note) << L"\r\n";

    out << L"\r\nEncoded VADPCM bytes: " << sound.encodedBytes << L"\r\n";
    out << L"Decoded PCM samples: " << sound.decodedSampleCount() << L"\r\n";
    out << L"Control record: 0x" << Utf8ToWide(aki::Hex8(sound.controlRecordOffset)) << L"\r\n";
    out << L"Wave data: 0x" << Utf8ToWide(aki::Hex8(sound.waveDataOffset)) << L"\r\n";
    out << L"Predictor order/count: " << sound.predictorOrder << L" / " << sound.predictorCount << L"\r\n";
    out << L"Loop start/end: " << sound.loopStart << L" / " << sound.loopEnd << L"\r\n";
    return out.str();
}

void UpdateSelectionDetails() {
    const auto selected = SelectedSoundIndex();
    if (!selected) {
        SetWindowTextW(gApp.detailsEdit, L"Select a sound to inspect its ROM metadata and rate evidence.");
        SetWindowTextW(gApp.rateEdit, L"");
        return;
    }
    const auto& sound = gApp.rom.sounds[*selected];
    const std::wstring details = SoundDetails(sound);
    SetWindowTextW(gApp.detailsEdit, details.c_str());
    SetWindowTextW(gApp.rateEdit,
                   sound.label.rate.primaryHz ? std::to_wstring(*sound.label.rate.primaryHz).c_str() : L"");
}

void AddListColumn(int index, int width, const wchar_t* text) {
    LVCOLUMNW column{};
    column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
    column.pszText = const_cast<wchar_t*>(text);
    column.cx = width;
    column.iSubItem = index;
    ListView_InsertColumn(gApp.soundList, index, &column);
}

void SetListSubItem(int row, int column, const std::wstring& value) {
    ListView_SetItemText(gApp.soundList, row, column, const_cast<wchar_t*>(value.c_str()));
}

void RefreshSoundList() {
    ListView_DeleteAllItems(gApp.soundList);
    gApp.visibleIndices.clear();
    if (!gApp.romLoaded) return;

    int selectedBank = ComboBox_GetCurSel(gApp.bankCombo);
    const int bankFilter = selectedBank <= 0 ? -1 : selectedBank - 1;
    const std::wstring search = ToLower(GetWindowTextString(gApp.searchEdit));

    int row = 0;
    for (size_t index = 0; index < gApp.rom.sounds.size(); ++index) {
        const auto& sound = gApp.rom.sounds[index];
        if (bankFilter >= 0 && sound.bankId != bankFilter) continue;

        std::wostringstream haystack;
        haystack << Utf8ToWide(aki::Hex4(sound.bankId)) << L' '
                 << Utf8ToWide(aki::Hex4(sound.soundId)) << L' '
                 << Utf8ToWide(sound.label.name) << L' '
                 << RateDisplay(sound) << L' '
                 << Utf8ToWide(aki::RateConfidenceText(sound.label.rate.confidence));
        if (!search.empty() && ToLower(haystack.str()).find(search) == std::wstring::npos) continue;

        LVITEMW item{};
        item.mask = LVIF_TEXT | LVIF_PARAM;
        item.iItem = row;
        const std::wstring bank = Utf8ToWide(aki::Hex4(sound.bankId));
        item.pszText = const_cast<wchar_t*>(bank.c_str());
        item.lParam = static_cast<LPARAM>(index);
        ListView_InsertItem(gApp.soundList, &item);
        SetListSubItem(row, 1, Utf8ToWide(aki::Hex4(sound.soundId)));
        SetListSubItem(row, 2, sound.label.name.empty() ? L"(unlabeled)" : Utf8ToWide(sound.label.name));
        SetListSubItem(row, 3, RateDisplay(sound));
        SetListSubItem(row, 4, Utf8ToWide(aki::RateConfidenceText(sound.label.rate.confidence)));
        SetListSubItem(row, 5, std::to_wstring(sound.encodedBytes));
        SetListSubItem(row, 6, std::to_wstring(sound.decodedSampleCount()));
        gApp.visibleIndices.push_back(index);
        ++row;
    }

    std::wstring status = L"Showing " + std::to_wstring(row) + L" of " +
                          std::to_wstring(gApp.rom.sounds.size()) + L" sounds.";
    SetStatus(status);
    if (row > 0) {
        ListView_SetItemState(gApp.soundList, 0, LVIS_SELECTED | LVIS_FOCUSED,
                              LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(gApp.soundList, 0, FALSE);
    } else {
        UpdateSelectionDetails();
    }
}

void PopulateBankFilter() {
    ComboBox_ResetContent(gApp.bankCombo);
    ComboBox_AddString(gApp.bankCombo, L"All banks");
    if (gApp.rom.profile) {
        for (const auto& bank : gApp.rom.profile->banks) {
            const std::wstring label = L"Bank " + Utf8ToWide(aki::Hex4(bank.bankId)) + L" — " + Utf8ToWide(bank.description);
            ComboBox_AddString(gApp.bankCombo, label.c_str());
        }
    }
    ComboBox_SetCurSel(gApp.bankCombo, 0);
}

bool LoadLabelsForCurrentRom(std::string& error) {
    if (!gApp.rom.profile) return false;
    const wchar_t* filename = gApp.rom.profile->id == aki::GameId::WrestleMania2000
        ? L"wm2k_sounds.csv"
        : L"vpw2_sounds.csv";
    return gApp.labels.loadCsv(gApp.dataDirectory / filename, &error);
}

void LoadRomFromPath(const std::filesystem::path& path) {
    PlaySoundW(nullptr, nullptr, 0);
    SetStatus(L"Reading ROM and parsing AKI banks...");
    UpdateWindow(gApp.mainWindow);

    aki::LoadedRom loaded;
    std::string error;
    if (!aki::LoadRom(path, loaded, error)) {
        ShowError(Utf8ToWide(error));
        SetStatus(L"ROM load failed.");
        return;
    }

    gApp.rom = std::move(loaded);
    std::string labelError;
    if (!LoadLabelsForCurrentRom(labelError)) {
        const std::wstring warning = L"The ROM was recognized, but its label database could not be loaded:\r\n\r\n" +
                                     Utf8ToWide(labelError) + L"\r\n\r\nThe raw banks will still be parsed.";
        MessageBoxW(gApp.mainWindow, warning.c_str(), kAppTitle, MB_OK | MB_ICONWARNING);
    }

    if (!aki::ParseAkiBanks(gApp.rom, &gApp.labels, error)) {
        ShowError(Utf8ToWide(error));
        gApp.romLoaded = false;
        EnableRomActions(false);
        SetStatus(L"AKI bank parsing failed.");
        return;
    }

    gApp.romLoaded = true;
    gApp.lastExportDirectory = path.parent_path();
    EnableRomActions(true);
    PopulateBankFilter();

    std::wostringstream summary;
    summary << Utf8ToWide(gApp.rom.profile->displayName)
            << L"  |  Code " << Utf8ToWide(gApp.rom.gameCode)
            << L"  |  " << gApp.rom.sounds.size() << L" sounds"
            << L"  |  SHA-1 " << Utf8ToWide(gApp.rom.sha1);
    SetWindowTextW(gApp.romSummary, summary.str().c_str());

    SetWindowTextW(gApp.searchEdit, L"");
    RefreshSoundList();
    SetWindowTextW(gApp.mainWindow,
                   (std::wstring(kAppTitle) + L" — " + path.filename().wstring()).c_str());
}

void OpenRom() {
    const std::wstring selected = OpenRomDialog();
    if (!selected.empty()) LoadRomFromPath(selected);
}

std::wstring SuggestedSoundFilename(const aki::SoundRecord& sound) {
    std::wstring name = L"BANK_" + Utf8ToWide(aki::Hex4(sound.bankId)) +
                        L"_SND_" + Utf8ToWide(aki::Hex4(sound.soundId));
    if (!sound.label.name.empty()) {
        name += L"_";
        for (wchar_t ch : Utf8ToWide(sound.label.name)) {
            if (iswalnum(ch) || ch == L'-' || ch == L'_') name.push_back(ch);
            else if (ch == L' ' && !name.empty() && name.back() != L'_') name.push_back(L'_');
        }
    }
    return name + L".wav";
}

void ExportSelectedWav() {
    const auto selected = SelectedSoundIndex();
    if (!selected) {
        ShowInfo(L"Select a sound first.");
        return;
    }
    const uint32_t sampleRate = SelectedRateOrZero();
    if (sampleRate == 0) {
        ShowError(L"Enter a valid sample rate between 1 and 384000 Hz. Unknown rates require a manual value.");
        return;
    }

    const auto& sound = gApp.rom.sounds[*selected];
    const std::wstring path = SaveFileDialog(L"Export decoded WAV",
                                              L"Wave audio (*.wav)\0*.wav\0All files (*.*)\0*.*\0",
                                              L"wav", SuggestedSoundFilename(sound));
    if (path.empty()) return;

    std::string error;
    if (!aki::ExportSoundToWav(gApp.rom, sound, sampleRate, path, error)) {
        ShowError(Utf8ToWide(error));
        return;
    }
    gApp.lastExportDirectory = std::filesystem::path(path).parent_path();
    SetStatus(L"Exported " + std::filesystem::path(path).filename().wstring() + L" at " +
              std::to_wstring(sampleRate) + L" Hz.");
}

void ExportMetadataCsv() {
    if (!gApp.romLoaded) return;
    const std::wstring suggested = Utf8ToWide(gApp.rom.gameCode) + L"_aki_sound_report.csv";
    const std::wstring path = SaveFileDialog(L"Export sound metadata",
                                              L"CSV files (*.csv)\0*.csv\0All files (*.*)\0*.*\0",
                                              L"csv", suggested);
    if (path.empty()) return;
    std::string error;
    if (!aki::ExportMetadataCsv(gApp.rom, path, error)) {
        ShowError(Utf8ToWide(error));
        return;
    }
    gApp.lastExportDirectory = std::filesystem::path(path).parent_path();
    SetStatus(L"Exported metadata CSV.");
}

void PlaySelected() {
    const auto selected = SelectedSoundIndex();
    if (!selected) {
        ShowInfo(L"Select a sound first.");
        return;
    }
    const uint32_t sampleRate = SelectedRateOrZero();
    if (sampleRate == 0) {
        ShowError(L"Enter a valid sample rate before playback.");
        return;
    }

    const auto& sound = gApp.rom.sounds[*selected];
    const std::filesystem::path tempDirectory = std::filesystem::temp_directory_path() / L"AKISoundStudio";
    std::error_code ec;
    std::filesystem::create_directories(tempDirectory, ec);
    gApp.temporaryPreview = tempDirectory / L"preview.wav";

    std::string error;
    if (!aki::ExportSoundToWav(gApp.rom, sound, sampleRate, gApp.temporaryPreview, error)) {
        ShowError(Utf8ToWide(error));
        return;
    }
    PlaySoundW(nullptr, nullptr, 0);
    if (!PlaySoundW(gApp.temporaryPreview.c_str(), nullptr, SND_ASYNC | SND_FILENAME | SND_NODEFAULT)) {
        ShowError(L"Windows could not play the temporary WAV file.");
        return;
    }
    SetStatus(L"Playing Bank " + Utf8ToWide(aki::Hex4(sound.bankId)) + L" / " +
              Utf8ToWide(aki::Hex4(sound.soundId)) + L" at " + std::to_wstring(sampleRate) + L" Hz.");
}

void StopPlayback() {
    PlaySoundW(nullptr, nullptr, 0);
    SetStatus(L"Playback stopped.");
}

void OpenExportFolder() {
    if (gApp.lastExportDirectory.empty()) return;
    ShellExecuteW(gApp.mainWindow, L"open", gApp.lastExportDirectory.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void ShowAbout() {
    const wchar_t* text =
        L"AKI Sound Studio 0.1\r\n\r\n"
        L"Windows-only sound-bank browser for Virtual Pro-Wrestling 2 and WWF WrestleMania 2000.\r\n\r\n"
        L"Current milestone:\r\n"
        L"• Automatic NWXE / NA2J ROM detection\r\n"
        L"• N64 PtrTablesV2 bank parsing\r\n"
        L"• AKI label and sample-rate evidence\r\n"
        L"• Nintendo VADPCM decoding\r\n"
        L"• WAV playback/export and metadata CSV export\r\n\r\n"
        L"Waveform replacement and VADPCM encoding are intentionally reserved for the next milestone.";
    MessageBoxW(gApp.mainWindow, text, kAppTitle, MB_OK | MB_ICONINFORMATION);
}

void LayoutControls(HWND window, int width, int height) {
    constexpr int margin = 10;
    constexpr int topRowHeight = 29;
    constexpr int summaryHeight = 25;
    constexpr int filterHeight = 27;
    constexpr int detailsWidth = 390;
    constexpr int bottomHeight = 28;

    int y = margin;
    MoveWindow(gApp.openButton, margin, y, 120, topRowHeight, TRUE);
    MoveWindow(gApp.exportCsvButton, margin + 128, y, 130, topRowHeight, TRUE);
    MoveWindow(gApp.openFolderButton, margin + 266, y, 125, topRowHeight, TRUE);
    MoveWindow(gApp.romSummary, margin + 405, y + 3, std::max(100, width - margin - 405), summaryHeight, TRUE);
    y += topRowHeight + 8;

    MoveWindow(gApp.bankCombo, margin, y, 285, 250, TRUE);
    MoveWindow(gApp.searchEdit, margin + 295, y, std::max(100, width - detailsWidth - margin * 3 - 295), filterHeight, TRUE);
    y += filterHeight + 8;

    const int contentHeight = std::max(100, height - y - bottomHeight - margin * 2);
    const int listWidth = std::max(250, width - detailsWidth - margin * 3);
    MoveWindow(gApp.soundList, margin, y, listWidth, contentHeight, TRUE);

    const int detailsX = margin * 2 + listWidth;
    MoveWindow(gApp.detailsEdit, detailsX, y, detailsWidth, contentHeight - 72, TRUE);
    MoveWindow(gApp.rateEdit, detailsX, y + contentHeight - 62, 105, 26, TRUE);
    MoveWindow(gApp.playButton, detailsX + 113, y + contentHeight - 62, 72, 26, TRUE);
    MoveWindow(gApp.stopButton, detailsX + 193, y + contentHeight - 62, 62, 26, TRUE);
    MoveWindow(gApp.exportWavButton, detailsX + 263, y + contentHeight - 62, 127, 26, TRUE);

    MoveWindow(gApp.status, margin, height - bottomHeight, width - margin * 2, 22, TRUE);
}

HWND CreateControl(const wchar_t* className, const wchar_t* text, DWORD style,
                   int id, HWND parent, DWORD exStyle = 0) {
    return CreateWindowExW(exStyle, className, text, style | WS_CHILD | WS_VISIBLE,
                           0, 0, 0, 0, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                           GetModuleHandleW(nullptr), nullptr);
}

void CreateMainControls(HWND window) {
    HFONT font = reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));

    gApp.openButton = CreateControl(L"BUTTON", L"Open ROM...", BS_PUSHBUTTON | WS_TABSTOP, IDC_OPEN_ROM, window);
    gApp.exportCsvButton = CreateControl(L"BUTTON", L"Export report...", BS_PUSHBUTTON | WS_TABSTOP, IDC_EXPORT_CSV, window);
    gApp.openFolderButton = CreateControl(L"BUTTON", L"Open export folder", BS_PUSHBUTTON | WS_TABSTOP, IDC_OPEN_FOLDER, window);
    gApp.romSummary = CreateControl(L"STATIC", L"No ROM loaded.", SS_LEFT | SS_NOPREFIX, IDC_ROM_SUMMARY, window);
    gApp.bankCombo = CreateControl(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, IDC_BANK_FILTER, window);
    gApp.searchEdit = CreateControl(L"EDIT", L"", ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, IDC_SEARCH, window, WS_EX_CLIENTEDGE);
    Edit_SetCueBannerText(gApp.searchEdit, L"Search ID, name, rate, or confidence...");

    gApp.soundList = CreateControl(WC_LISTVIEWW, L"", LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP,
                                   IDC_SOUND_LIST, window, WS_EX_CLIENTEDGE);
    ListView_SetExtendedListViewStyle(gApp.soundList,
                                      LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
    AddListColumn(0, 58, L"Bank");
    AddListColumn(1, 58, L"ID");
    AddListColumn(2, 270, L"Name");
    AddListColumn(3, 82, L"Rate Hz");
    AddListColumn(4, 132, L"Confidence");
    AddListColumn(5, 105, L"Encoded bytes");
    AddListColumn(6, 110, L"PCM samples");

    gApp.detailsEdit = CreateControl(L"EDIT", L"Select a sound to inspect its ROM metadata and rate evidence.",
                                     ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY | WS_VSCROLL | WS_BORDER,
                                     IDC_DETAILS, window, WS_EX_CLIENTEDGE);
    gApp.rateEdit = CreateControl(L"EDIT", L"", ES_NUMBER | ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP,
                                  IDC_RATE, window, WS_EX_CLIENTEDGE);
    gApp.playButton = CreateControl(L"BUTTON", L"Play", BS_PUSHBUTTON | WS_TABSTOP, IDC_PLAY, window);
    gApp.stopButton = CreateControl(L"BUTTON", L"Stop", BS_PUSHBUTTON | WS_TABSTOP, IDC_STOP, window);
    gApp.exportWavButton = CreateControl(L"BUTTON", L"Export WAV...", BS_PUSHBUTTON | WS_TABSTOP, IDC_EXPORT_WAV, window);
    gApp.status = CreateControl(L"STATIC", L"Open a VPW2 or WM2000 ROM to begin.", SS_LEFT | SS_NOPREFIX,
                                IDC_STATUS, window);

    const HWND controls[]{gApp.openButton, gApp.exportCsvButton, gApp.openFolderButton, gApp.romSummary,
                          gApp.bankCombo, gApp.searchEdit, gApp.soundList, gApp.detailsEdit, gApp.rateEdit,
                          gApp.playButton, gApp.stopButton, gApp.exportWavButton, gApp.status};
    for (HWND control : controls) SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);

    EnableRomActions(false);
}

HMENU CreateAppMenu() {
    HMENU menu = CreateMenu();
    HMENU file = CreatePopupMenu();
    AppendMenuW(file, MF_STRING, ID_FILE_OPEN, L"&Open ROM...\tCtrl+O");
    AppendMenuW(file, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(file, MF_STRING, ID_FILE_EXPORT_WAV, L"Export selected &WAV...");
    AppendMenuW(file, MF_STRING, ID_FILE_EXPORT_CSV, L"Export sound &report...");
    AppendMenuW(file, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(file, MF_STRING, ID_FILE_EXIT, L"E&xit");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(file), L"&File");

    HMENU playback = CreatePopupMenu();
    AppendMenuW(playback, MF_STRING, ID_PLAY_SELECTED, L"&Play selected\tSpace");
    AppendMenuW(playback, MF_STRING, ID_STOP_PLAYBACK, L"&Stop");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(playback), L"&Playback");

    HMENU help = CreatePopupMenu();
    AppendMenuW(help, MF_STRING, ID_HELP_ABOUT, L"&About");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(help), L"&Help");
    return menu;
}

LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_CREATE:
            gApp.mainWindow = window;
            CreateMainControls(window);
            return 0;

        case WM_SIZE:
            LayoutControls(window, LOWORD(lParam), HIWORD(lParam));
            return 0;

        case WM_COMMAND: {
            const int id = LOWORD(wParam);
            const int notification = HIWORD(wParam);
            if (id == IDC_OPEN_ROM || id == ID_FILE_OPEN) OpenRom();
            else if (id == IDC_EXPORT_CSV || id == ID_FILE_EXPORT_CSV) ExportMetadataCsv();
            else if (id == IDC_EXPORT_WAV || id == ID_FILE_EXPORT_WAV) ExportSelectedWav();
            else if (id == IDC_PLAY || id == ID_PLAY_SELECTED) PlaySelected();
            else if (id == IDC_STOP || id == ID_STOP_PLAYBACK) StopPlayback();
            else if (id == IDC_OPEN_FOLDER) OpenExportFolder();
            else if (id == ID_FILE_EXIT) DestroyWindow(window);
            else if (id == ID_HELP_ABOUT) ShowAbout();
            else if (id == IDC_BANK_FILTER && notification == CBN_SELCHANGE) RefreshSoundList();
            else if (id == IDC_SEARCH && notification == EN_CHANGE) RefreshSoundList();
            return 0;
        }

        case WM_NOTIFY: {
            const auto* header = reinterpret_cast<NMHDR*>(lParam);
            if (header && header->idFrom == IDC_SOUND_LIST) {
                if (header->code == LVN_ITEMCHANGED) UpdateSelectionDetails();
                else if (header->code == NM_DBLCLK) PlaySelected();
            }
            return 0;
        }

        case WM_KEYDOWN:
            if (wParam == VK_SPACE && GetFocus() == gApp.soundList) {
                PlaySelected();
                return 0;
            }
            break;

        case WM_DROPFILES: {
            wchar_t path[32768]{};
            const HDROP drop = reinterpret_cast<HDROP>(wParam);
            if (DragQueryFileW(drop, 0, path, static_cast<UINT>(std::size(path)))) LoadRomFromPath(path);
            DragFinish(drop);
            return 0;
        }

        case WM_DESTROY:
            PlaySoundW(nullptr, nullptr, 0);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR commandLine, int showCommand) {
    INITCOMMONCONTROLSEX commonControls{sizeof(commonControls), ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&commonControls);

    gApp.executableDirectory = ModuleDirectory();
    gApp.dataDirectory = FindDataDirectory(gApp.executableDirectory);

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = WindowProc;
    windowClass.hInstance = instance;
    windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    windowClass.lpszClassName = kWindowClass;
    windowClass.hIconSm = LoadIconW(nullptr, IDI_APPLICATION);
    if (!RegisterClassExW(&windowClass)) return 1;

    const HWND window = CreateWindowExW(WS_EX_ACCEPTFILES, kWindowClass, kAppTitle,
                                         WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                         CW_USEDEFAULT, CW_USEDEFAULT, 1280, 760,
                                         nullptr, CreateAppMenu(), instance, nullptr);
    if (!window) return 1;

    ShowWindow(window, showCommand);
    UpdateWindow(window);

    if (commandLine && *commandLine) {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv && argc > 1) LoadRomFromPath(argv[1]);
        if (argv) LocalFree(argv);
    }

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return static_cast<int>(message.wParam);
}
