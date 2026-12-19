#include "ime.h"

#include <cstring>

namespace {

void utf8_to_utf16(const std::string &text, SceWChar16 *out, std::size_t capacity)
{
    std::size_t count = 0;
    std::size_t i = 0;
    while (i < text.size() && count < capacity) {
        const unsigned char lead = static_cast<unsigned char>(text[i]);
        unsigned int cp = 0;
        std::size_t extra = 0;
        if (lead < 0x80) {
            cp = lead;
        } else if ((lead & 0xE0) == 0xC0) {
            cp = lead & 0x1F;
            extra = 1;
        } else if ((lead & 0xF0) == 0xE0) {
            cp = lead & 0x0F;
            extra = 2;
        } else if ((lead & 0xF8) == 0xF0) {
            cp = lead & 0x07;
            extra = 3;
        } else {
            ++i;
            continue;
        }
        if (i + extra >= text.size()) {
            break;
        }
        bool valid = true;
        for (std::size_t k = 1; k <= extra; ++k) {
            const unsigned char next = static_cast<unsigned char>(text[i + k]);
            if ((next & 0xC0) != 0x80) {
                valid = false;
                break;
            }
            cp = (cp << 6) | (next & 0x3F);
        }
        if (!valid) {
            ++i;
            continue;
        }
        i += extra + 1;
        if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
            continue;
        }
        if (cp <= 0xFFFF) {
            out[count++] = static_cast<SceWChar16>(cp);
        } else {
            if (count + 2 > capacity) {
                break;
            }
            cp -= 0x10000;
            out[count++] = static_cast<SceWChar16>(0xD800 | (cp >> 10));
            out[count++] = static_cast<SceWChar16>(0xDC00 | (cp & 0x3FF));
        }
    }
    out[count] = 0;
}

std::string utf16_to_utf8(const SceWChar16 *text, std::size_t max_units)
{
    std::string out;
    for (std::size_t i = 0; i < max_units && text[i] != 0; ++i) {
        unsigned int cp = text[i];
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < max_units) {
            const unsigned int low = text[i + 1];
            if (low >= 0xDC00 && low <= 0xDFFF) {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                ++i;
            }
        }
        if (cp >= 0xD800 && cp <= 0xDFFF) {
            continue; // unpaired surrogate
        }
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }
    return out;
}

} // namespace

bool ImeDialog::open(const std::string &title, const std::string &initial, int max_length,
                     bool multiline, bool password)
{
    if (active_) {
        close();
    }
    if (max_length < 1) {
        max_length = 1;
    }
    if (max_length > SCE_IME_DIALOG_MAX_TEXT_LENGTH) {
        max_length = SCE_IME_DIALOG_MAX_TEXT_LENGTH;
    }
    text_.clear();

    std::memset(title_, 0, sizeof(title_));
    std::memset(initial_, 0, sizeof(initial_));
    std::memset(buffer_, 0, sizeof(buffer_));
    utf8_to_utf16(title, title_, SCE_IME_DIALOG_MAX_TITLE_LENGTH);
    utf8_to_utf16(initial, initial_, static_cast<std::size_t>(max_length));

    SceImeDialogParam param;
    sceImeDialogParamInit(&param);
    param.supportedLanguages = SCE_IME_LANGUAGE_ENGLISH | SCE_IME_LANGUAGE_RUSSIAN;
    param.languagesForced = SCE_TRUE;
    param.type = SCE_IME_TYPE_DEFAULT;
    param.option = multiline ? SCE_IME_OPTION_MULTILINE : 0;
    param.dialogMode = SCE_IME_DIALOG_DIALOG_MODE_WITH_CANCEL;
    param.textBoxMode = password ? SCE_IME_DIALOG_TEXTBOX_MODE_PASSWORD
                                 : SCE_IME_DIALOG_TEXTBOX_MODE_DEFAULT;
    param.title = title_;
    param.maxTextLength = static_cast<SceUInt32>(max_length);
    param.initialText = initial_;
    param.inputTextBuffer = buffer_;
    param.enterLabel = SCE_IME_ENTER_LABEL_DEFAULT;

    if (sceImeDialogInit(&param) < 0) {
        return false;
    }
    active_ = true;
    return true;
}

ImeResult ImeDialog::poll()
{
    if (!active_) {
        return ImeResult::None;
    }
    const SceCommonDialogStatus status = sceImeDialogGetStatus();
    if (status == SCE_COMMON_DIALOG_STATUS_RUNNING) {
        return ImeResult::Running;
    }
    if (status != SCE_COMMON_DIALOG_STATUS_FINISHED) {
        // The dialog disappeared without reporting a result.
        active_ = false;
        text_.clear();
        return ImeResult::Canceled;
    }

    SceImeDialogResult result;
    std::memset(&result, 0, sizeof(result));
    const int rc = sceImeDialogGetResult(&result);
    sceImeDialogTerm();
    active_ = false;
    if (rc < 0) {
        text_.clear();
        return ImeResult::Canceled;
    }
    const bool accepted = result.result == SCE_COMMON_DIALOG_RESULT_OK &&
                          result.button != SCE_IME_DIALOG_BUTTON_CLOSE;
    if (!accepted) {
        text_.clear();
        return ImeResult::Canceled;
    }
    buffer_[SCE_IME_DIALOG_MAX_TEXT_LENGTH] = 0;
    text_ = utf16_to_utf8(buffer_, SCE_IME_DIALOG_MAX_TEXT_LENGTH);
    return ImeResult::Done;
}

void ImeDialog::close()
{
    if (!active_) {
        return;
    }
    if (sceImeDialogGetStatus() == SCE_COMMON_DIALOG_STATUS_RUNNING) {
        sceImeDialogAbort();
    }
    sceImeDialogTerm();
    active_ = false;
    text_.clear();
}
