#pragma once
#include <cstdint>
#include <string>

enum class ConversationMode { WakeOnly = 0, Natural = 1 };

namespace ConversationPolicy {
inline bool HasSpeechText(const std::string& text) {
    for (unsigned char c : text) {
        if (c >= 128 || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))
            return true;
    }
    return false;
}
inline bool CanInterrupt(ConversationMode mode, bool speaking, bool final,
                         const std::string& text) {
    return mode == ConversationMode::Natural && speaking && final && HasSpeechText(text);
}
inline bool NeedsAec(bool fixed_on, bool capture_requested) {
    // HoloMate keeps AEC enabled regardless of playback or conversation mode.
    return fixed_on || capture_requested;
}
}  // namespace ConversationPolicy
