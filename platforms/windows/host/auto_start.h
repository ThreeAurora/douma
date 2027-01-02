#pragma once

namespace douma::windows::host {

enum class AutoStartState { Off, Current, Other, Unavailable };

AutoStartState CheckAutoStart(const wchar_t* task_name, bool repair_missing);

}  // namespace douma::windows::host
