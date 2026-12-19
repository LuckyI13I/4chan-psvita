// Thin wrapper around the PS Vita system IME dialog (sceImeDialog).
// The dialog is rendered by the system via vita2d_common_dialog_update(),
// which must be called every frame between end_drawing and swap_buffers.
#pragma once

#include <string>

#include <psp2/ime_dialog.h>

enum class ImeResult { None, Running, Done, Canceled };

class ImeDialog {
public:
    // Opens the system keyboard. Returns false when sceImeDialogInit fails
    // (for example when another common dialog is already open).
    bool open(const std::string &title, const std::string &initial, int max_length,
              bool multiline, bool password = false);

    // Poll the dialog once per frame. Returns Running while the user is
    // typing, then Done or Canceled exactly once when it closes.
    ImeResult poll();

    bool active() const { return active_; }
    const std::string &text() const { return text_; }

    // Aborts and closes an open dialog (only used during shutdown).
    void close();

private:
    bool active_ = false;
    SceWChar16 title_[SCE_IME_DIALOG_MAX_TITLE_LENGTH + 1]{};
    SceWChar16 initial_[SCE_IME_DIALOG_MAX_TEXT_LENGTH + 1]{};
    SceWChar16 buffer_[SCE_IME_DIALOG_MAX_TEXT_LENGTH + 1]{};
    std::string text_;
};
