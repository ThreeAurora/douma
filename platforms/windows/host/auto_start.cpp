#define UNICODE
#define _UNICODE
#define NOMINMAX
#include "auto_start.h"

#include <windows.h>
#include <taskschd.h>
#include <wrl/client.h>

#include <filesystem>
#include <string>

namespace douma::windows::host {
namespace {
using Microsoft::WRL::ComPtr;

struct TaskString {
    BSTR value = nullptr;
    TaskString() = default;
    explicit TaskString(const wchar_t* text) : value(SysAllocString(text)) {}
    ~TaskString() { SysFreeString(value); }
    TaskString(const TaskString&) = delete;
    TaskString& operator=(const TaskString&) = delete;
};

bool IsCurrentUser(ITaskService* service, ITaskDefinition* definition) {
    ComPtr<IPrincipal> principal;
    TASK_LOGON_TYPE type{};
    TaskString owner, user, domain;
    if (FAILED(definition->get_Principal(&principal)) ||
        FAILED(principal->get_LogonType(&type)) || type != TASK_LOGON_INTERACTIVE_TOKEN ||
        FAILED(principal->get_UserId(&owner.value)) || !owner.value ||
        FAILED(service->get_ConnectedUser(&user.value)) || !user.value) return false;
    if (_wcsicmp(owner.value, user.value) == 0) return true;
    if (FAILED(service->get_ConnectedDomain(&domain.value)) || !domain.value) return false;
    const auto qualified = std::wstring(domain.value) + L"\\" + user.value;
    return _wcsicmp(owner.value, qualified.c_str()) == 0;
}

bool MissingExecutable(const std::filesystem::path& path) {
    // An offline drive, inaccessible file or unresolved variable is not a deletion.
    if (!path.is_absolute() || _wcsicmp(path.extension().c_str(), L".exe") != 0 ||
        path.native().find(L'%') != std::wstring::npos) return false;
    const auto root = path.root_path();
    if (root.native().size() != 3 || GetDriveTypeW(root.c_str()) != DRIVE_FIXED) return false;
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return false;
    const DWORD error = GetLastError();
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

AutoStartState InspectTask(const wchar_t* task_name, bool repair_missing) {
    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> folder;
    ComPtr<IRegisteredTask> task;
    TaskString root(L"\\"), name(task_name);
    const VARIANT empty{};
    if (!root.value || !name.value ||
        FAILED(CoCreateInstance(__uuidof(TaskScheduler), nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(service.GetAddressOf()))) ||
        FAILED(service->Connect(empty, empty, empty, empty)) ||
        FAILED(service->GetFolder(root.value, &folder))) return AutoStartState::Unavailable;
    const HRESULT found = folder->GetTask(name.value, &task);
    if (found == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) return AutoStartState::Off;
    if (FAILED(found)) return AutoStartState::Unavailable;

    VARIANT_BOOL enabled = VARIANT_FALSE;
    if (FAILED(task->get_Enabled(&enabled))) return AutoStartState::Unavailable;
    if (!enabled) return AutoStartState::Off;

    // Only follow the single logon trigger and single executable created by Douma.
    ComPtr<ITaskDefinition> definition;
    ComPtr<ITriggerCollection> triggers;
    ComPtr<ITrigger> trigger;
    TASK_TRIGGER_TYPE2 type{};
    LONG count = 0;
    if (FAILED(task->get_Definition(&definition)) || !IsCurrentUser(service.Get(), definition.Get()) ||
        FAILED(definition->get_Triggers(&triggers)) || FAILED(triggers->get_Count(&count)) ||
        count != 1 || FAILED(triggers->get_Item(1, &trigger)) ||
        FAILED(trigger->get_Type(&type)) || type != TASK_TRIGGER_LOGON ||
        FAILED(trigger->get_Enabled(&enabled))) return AutoStartState::Unavailable;
    if (!enabled) return AutoStartState::Off;

    ComPtr<IActionCollection> actions;
    ComPtr<IAction> action;
    ComPtr<IExecAction> exec;
    TaskString command, arguments;
    if (FAILED(definition->get_Actions(&actions)) || FAILED(actions->get_Count(&count)) ||
        count != 1 || FAILED(actions->get_Item(1, &action)) || FAILED(action.As(&exec)) ||
        FAILED(exec->get_Path(&command.value)) || !command.value ||
        FAILED(exec->get_Arguments(&arguments.value)) || SysStringLen(arguments.value)) {
        return AutoStartState::Unavailable;
    }

    std::wstring current(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, current.data(), static_cast<DWORD>(current.size()));
    if (!length || length >= current.size()) return AutoStartState::Unavailable;
    current.resize(length);
    std::wstring target(command.value);
    if (target.size() >= 2 && target.front() == L'"' && target.back() == L'"') {
        target = target.substr(1, target.size() - 2);
    }
    std::filesystem::path previous(target);
    previous.make_preferred();
    if (_wcsicmp(previous.c_str(), current.c_str()) == 0) return AutoStartState::Current;
    if (!repair_missing || !MissingExecutable(previous)) return AutoStartState::Other;

    // Update the existing definition in place. TASK_UPDATE cannot recreate a deleted task.
    TaskString replacement(current.c_str());
    ComPtr<IRegisteredTask> updated;
    if (!replacement.value || FAILED(exec->put_Path(replacement.value)) ||
        FAILED(task->get_Enabled(&enabled)) || !enabled ||
        FAILED(folder->RegisterTaskDefinition(name.value, definition.Get(),
                TASK_UPDATE | TASK_IGNORE_REGISTRATION_TRIGGERS, empty, empty,
                TASK_LOGON_INTERACTIVE_TOKEN, empty, &updated))) return AutoStartState::Other;
    return AutoStartState::Current;
}
}  // namespace

AutoStartState CheckAutoStart(const wchar_t* task_name, bool repair_missing) {
    const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(init) && init != RPC_E_CHANGED_MODE) return AutoStartState::Unavailable;
    const auto state = InspectTask(task_name, repair_missing);
    if (SUCCEEDED(init)) CoUninitialize();
    return state;
}

}  // namespace douma::windows::host
