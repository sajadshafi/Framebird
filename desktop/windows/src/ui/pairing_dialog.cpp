#include "ui/pairing_dialog.h"

#include "platform/strings.h"

#include <windows.h>

#include <commctrl.h>

#include <atomic>
#include <format>
#include <thread>

namespace framebird::ui {

namespace {

constexpr int kPair = 100;

class DialogPrompt final : public PairingPrompt {
public:
    DialogPrompt(const std::string& phone_name, const std::string& code)
        : heading_(std::format(L"Pair with “{}”?", win::to_wide(phone_name))),
          content_(std::format(L"{}  {}\n\nPair only if the phone shows this same code. A paired phone can connect "
                               L"to this computer and send it video without asking again.",
                               win::to_wide(code.substr(0, 3)), win::to_wide(code.substr(3)))),
          thread_([this] { run(); }) {}

    ~DialogPrompt() override {
        closing_ = true; // the dialog's timer notices within 200 ms
    }

    std::optional<bool> answer() override {
        const int answer = answer_;
        return answer == kUnanswered ? std::nullopt : std::optional(answer == kYes);
    }

private:
    static constexpr int kUnanswered = 0;
    static constexpr int kYes = 1;
    static constexpr int kNo = 2;

    static HRESULT CALLBACK callback(HWND dialog, UINT notification, WPARAM, LPARAM, LONG_PTR data) {
        const auto* self = reinterpret_cast<const DialogPrompt*>(data);
        if (notification == TDN_CREATED) {
            // It belongs to no window, so bring it to the front by hand.
            SetWindowPos(dialog, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
            SetForegroundWindow(dialog);
        } else if (notification == TDN_TIMER && self->closing_) {
            SendMessageW(dialog, TDM_CLICK_BUTTON, IDCANCEL, 0);
        }
        return S_OK;
    }

    void run() {
        const TASKDIALOG_BUTTON buttons[] = {{kPair, L"The codes match"}, {IDCANCEL, L"Don't pair"}};
        TASKDIALOGCONFIG config{sizeof(config)};
        config.dwFlags = TDF_CALLBACK_TIMER | TDF_ALLOW_DIALOG_CANCELLATION | TDF_SIZE_TO_CONTENT;
        config.pszWindowTitle = L"Framebird";
        config.pszMainIcon = TD_SHIELD_ICON;
        config.pszMainInstruction = heading_.c_str();
        config.pszContent = content_.c_str();
        config.pButtons = buttons;
        config.cButtons = static_cast<UINT>(std::size(buttons));
        config.nDefaultButton = IDCANCEL; // a stray Enter must not pair
        config.pfCallback = callback;
        config.lpCallbackData = reinterpret_cast<LONG_PTR>(this);

        int pressed = IDCANCEL;
        const HRESULT hr = TaskDialogIndirect(&config, &pressed, nullptr, nullptr);
        answer_ = SUCCEEDED(hr) && pressed == kPair ? kYes : kNo;
    }

    std::wstring heading_;
    std::wstring content_;
    std::atomic<bool> closing_{false};
    std::atomic<int> answer_{kUnanswered};
    std::jthread thread_; // last: starts after, and is joined before, everything it uses
};

} // namespace

std::unique_ptr<PairingPrompt> show_pairing_dialog(const std::string& phone_name, const std::string& code) {
    return std::make_unique<DialogPrompt>(phone_name, code);
}

} // namespace framebird::ui
