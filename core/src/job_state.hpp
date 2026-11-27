#pragma once

#include <string>
#include <utility>
#include <vector>

namespace audioswitch::job_state {

inline const char *kQueued = "queued";
inline const char *kAnalyzing = "analyzing";
inline const char *kRendering = "rendering";
inline const char *kPublishing = "publishing";
inline const char *kCancelling = "cancelling";
inline const char *kPaused = "paused";
inline const char *kCompleted = "completed";
inline const char *kFailed = "failed";
inline const char *kCancelled = "cancelled";
inline const char *kSkipped = "skipped";
inline const char *kInterrupted = "interrupted";

inline bool is_terminal(const std::string &status) {
    return status == kCompleted || status == kFailed || status == kCancelled || status == kSkipped;
}

inline bool is_active(const std::string &status) {
    return status == kQueued || status == kAnalyzing || status == kRendering || status == kPublishing ||
           status == kCancelling;
}

inline bool can_resume(const std::string &status) {
    return status == kPaused || status == kInterrupted || status == kFailed || status == kCancelled;
}

inline bool can_transition(const std::string &from, const std::string &to) {
    if (from == to) return true;
    if (from.empty()) return to == kQueued;
    if (from == kQueued) {
        return to == kAnalyzing || to == kPaused || to == kCancelled || to == kSkipped || to == kFailed;
    }
    if (from == kAnalyzing) {
        return to == kRendering || to == kPublishing || to == kPaused || to == kCancelling || to == kCancelled ||
               to == kFailed || to == kSkipped;
    }
    if (from == kRendering) {
        return to == kPublishing || to == kPaused || to == kCancelling || to == kCancelled || to == kFailed;
    }
    if (from == kPublishing) {
        return to == kCompleted || to == kCancelling || to == kCancelled || to == kFailed;
    }
    if (from == kCancelling) return to == kCancelled || to == kFailed;
    if (from == kPaused || from == kInterrupted || from == kFailed || from == kCancelled) return to == kQueued;
    return false;
}

inline std::vector<std::pair<std::string, std::string>> transitions() {
    return {
        {kQueued, kAnalyzing}, {kQueued, kPaused},     {kQueued, kCancelled}, {kQueued, kSkipped},
        {kQueued, kFailed},    {kAnalyzing, kRendering}, {kAnalyzing, kPaused}, {kAnalyzing, kCancelling},
        {kAnalyzing, kFailed}, {kRendering, kPublishing}, {kRendering, kCancelling}, {kRendering, kFailed},
        {kPublishing, kCompleted}, {kPublishing, kCancelling}, {kPublishing, kFailed}, {kCancelling, kCancelled},
        {kPaused, kQueued},    {kInterrupted, kQueued}, {kFailed, kQueued},    {kCancelled, kQueued},
    };
}

}  // namespace audioswitch::job_state
