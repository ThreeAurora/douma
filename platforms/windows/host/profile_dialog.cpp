#include "host_runtime.h"
#include "app_icon.h"
#include "core/profile_library.h"
#include <commdlg.h>
#include <sstream>

namespace {
using namespace douma::core;
namespace fs = std::filesystem;
using douma::windows::host::HostRuntime;

std::wstring Wide(std::string_view bytes) {
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), bytes.size(), nullptr, 0);
    std::wstring value(n, 0);
    if (n) MultiByteToWideChar(CP_UTF8, 0, bytes.data(), bytes.size(), value.data(), n);
    return value;
}

std::string Text(HWND window, int id) {
    HWND edit = GetDlgItem(window, id);
    std::wstring value(GetWindowTextLengthW(edit) + 1, 0);
    value.resize(GetWindowTextW(edit, value.data(), value.size()));
    int n = WideCharToMultiByte(CP_UTF8, 0, value.data(), value.size(), nullptr, 0, nullptr, nullptr);
    std::string bytes(n, 0);
    if (n) WideCharToMultiByte(CP_UTF8, 0, value.data(), value.size(), bytes.data(), n, nullptr, nullptr);
    return bytes;
}

struct Dialog {
    ProfileLibrary library;
    HostRuntime& runtime;
    std::vector<std::string> names;
    std::string active;
    std::optional<std::string> original;
    HWND window = nullptr;

    void Warn(const wchar_t* msg) {
        MessageBoxW(window, msg, L"豆码", MB_ICONWARNING);
    }

    bool Discard() {
        return !SendDlgItemMessageW(window, 309, EM_GETMODIFY, 0, 0) ||
            MessageBoxW(window, L"放弃未保存的词条修改？", L"豆码", MB_YESNO | MB_ICONQUESTION) == IDYES;
    }

    void Refresh() {
        active = library.Active().value_or("");
        names = library.Names();
        names.insert(names.begin(), "");
        HWND box = GetDlgItem(window, 301);
        SendMessageW(box, CB_RESETCONTENT, 0, 0);
        for (std::size_t i = 0; i < names.size(); ++i) {
            auto label = i ? Wide(names[i]) : L"默认目录";
            SendMessageW(box, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
            if (names[i] == active) SendMessageW(box, CB_SETCURSEL, i, 0);
        }
        auto label = L"个人词条 · " + (active.empty() ? std::wstring(L"默认目录") : Wide(active));
        SetDlgItemTextW(window, 308, label.c_str());
        const auto path = library.Directory(active) / "custom_entries.txt";
        std::error_code ec;
        original = ReadFileBytes(path);
        const auto& data = original;
        bool ok = data || (!fs::exists(path, ec) && !ec);
        std::istringstream input(data.value_or(""));
        auto decoded = DecodeDictionary(input);
        ok = ok && decoded && decoded->size() <= 4 * 1024 * 1024;
        std::string content;
        if (ok) {
            for (char c : *decoded) {
                if (c == '\n' && !content.ends_with('\r')) content += '\r';
                content += c;
            }
        }
        SetDlgItemTextW(window, 309, ok ? Wide(content).c_str() : L"文件过大或无法读取，请在目录中编辑。");
        for (int id : {309, 310, 311}) EnableWindow(GetDlgItem(window, id), ok);
        SendDlgItemMessageW(window, 309, EM_SETMODIFY, FALSE, 0);
    }

    void Switch(const std::string& name) {
        if (!library.Select(name)) return Warn(L"无法切换，请检查方案文件。");
        if (!runtime.TriggerReload()) {
            library.Select(active);
            return Warn(L"加载失败，保留原方案。");
        }
        Refresh();
    }

    void Transfer(bool save) {
        wchar_t path[4096]{};
        OPENFILENAMEW file{};
        file.lStructSize = sizeof(file);
        file.hwndOwner = window;
        file.lpstrFile = path;
        file.nMaxFile = 4096;
        file.lpstrFilter = save ? L"豆码方案\0*.douma\0" : L"方案与码表\0*.douma;*.ini;*.txt;*.tsv;*.yaml\0所有文件\0*.*\0";
        file.lpstrDefExt = save ? L"douma" : nullptr;
        file.Flags = OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
        if (save) {
            if (!GetSaveFileNameW(&file)) return;
            auto dir = library.Directory(active);
            ProfileFiles files;
            for (auto [key, field] : {std::pair{"code_table.txt", &files.table}, {"aux1.tsv", &files.aux},
                                      {"scheme.ini", &files.rules}, {"custom_entries.txt", &files.custom}}) {
                std::error_code ec;
                if (!fs::exists(dir / key, ec) && !ec) continue;
                auto data = ReadFileBytes(dir / key);
                if (!data) return Warn(L"读取方案文件失败。");
                *field = std::move(*data);
            }
            auto bytes = files.Pack();
            if (bytes.empty() || !files.Build() || !SaveFileBytes(path, bytes))
                Warn(L"导出失败，请检查文件和目标目录。");
            return;
        }
        auto name = Text(window, 304);
        if (!ProfileLibrary::ValidName(name)) return Warn(L"请先填写新方案名，可使用中文、字母或数字。");
        if (!GetOpenFileNameW(&file)) return;
        auto data = ReadFileBytes(path);
        if (!data) return Warn(L"文件不可读或超过 128 MiB。");
        const bool plain_jde = !data->starts_with("DOUMA/") &&
                               IsDlgButtonChecked(window, 305) == BST_CHECKED;
        auto files = ProfileFiles::Import(std::move(*data), plain_jde);
        if (files && plain_jde)
            files->aux = ReadFileBytes(library.Directory("") / "aux1.tsv").value_or("");
        ImportReport report;
        if (!files || !files->Build(&report)) return Warn(L"方案无效，原方案未改动。");
        auto msg = L"基础词条 " + std::to_wstring(report.accepted) + L" 条，跳过 " +
                   std::to_wstring(report.skipped) + L" 行。导入并启用「" + Wide(name) + L"」？";
        if (MessageBoxW(window, msg.c_str(), L"导入预览", MB_OKCANCEL) != IDOK) return;
        if (!library.Install(name, *files)) return Warn(L"保存失败，请检查名称是否重复。");
        Switch(name);
    }

    void Command(int id) {
        auto index = SendDlgItemMessageW(window, 301, CB_GETCURSEL, 0, 0);
        if (id == IDCANCEL && Discard()) EndDialog(window, 0);
        if (id == 302 && index >= 0 && Discard()) Switch(names.at(index));
        if (id == 303 && index > 0 && Discard() &&
            MessageBoxW(window, L"将所选方案移出列表并保留文件？", L"归档", MB_YESNO) == IDYES) {
            if (!library.Archive(names.at(index))) return Warn(L"归档失败，请先切换到其他方案。");
            Refresh();
        }
        if (id == 306 && Discard()) Transfer(false);
        if (id == 307) {
            if (SendDlgItemMessageW(window, 309, EM_GETMODIFY, 0, 0)) return Warn(L"请先保存词条再导出。");
            Transfer(true);
        }
        if (id == 310) {
            SetDlgItemTextW(window, 309, L"");
            SendDlgItemMessageW(window, 309, EM_SETMODIFY, TRUE, 0);
        }
        if (id == 311) {
            auto text = Text(window, 309);
            std::istringstream input(text);
            if (!CodeTable{}.ApplyOverrides(input)) return Warn(L"词条格式有误，请检查编码和位次。");
            const auto path = library.Directory(active) / "custom_entries.txt";
            auto old = ReadFileBytes(path);
            if (old != original || library.Active() != active)
                return Warn(L"方案或词条已被修改，请重新打开后再保存。");
            if (!SaveFileBytes(path, text)) return Warn(L"无法保存词条。");
            if (!runtime.TriggerReload()) {
                SaveFileBytes(path, old.value_or(""));
                return Warn(L"重载失败，请检查方案。");
            }
            Refresh();
        }
    }
};

INT_PTR CALLBACK OnDialog(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    auto* state = reinterpret_cast<Dialog*>(GetWindowLongPtrW(window, DWLP_USER));
    if (message == WM_INITDIALOG) {
        state = reinterpret_cast<Dialog*>(lp);
        state->window = window;
        SendMessageW(window, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(DoumaIcon(false)));
        SendMessageW(window, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(DoumaIcon(true)));
        SetWindowLongPtrW(window, DWLP_USER, lp);
        SendDlgItemMessageW(window, 309, EM_SETLIMITTEXT, 8 * 1024 * 1024, 0);
        state->Refresh();
        return TRUE;
    }
    if (state && message == WM_COMMAND && HIWORD(wp) == BN_CLICKED) {
        state->Command(LOWORD(wp));
        return TRUE;
    }
    if (state && message == WM_CLOSE) { state->Command(IDCANCEL); return TRUE; }
    return FALSE;
}
}  // namespace

void ShowProfileDialog(const fs::path& dir, HostRuntime& runtime) {
    Dialog state{ProfileLibrary(dir), runtime};
    DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(201), nullptr, OnDialog,
                    reinterpret_cast<LPARAM>(&state));
}
