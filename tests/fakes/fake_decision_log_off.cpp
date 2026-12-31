#include "pch.h"

#include "game/decision_log.h"

// The log of the computer's decisions is off (advisor decision_log = 0).
namespace decision_log {

    void Turn_Starts() {}
    std::vector<std::string> Turn_Is_Decided() { return {}; }
    void Treasury_Before() {}
    void Treasury_After() {}
    bool Listens() { return false; }
    void Why(int16_t, e_topic, int32_t, const std::string&) {}
    std::string Print(const char*, ...) { return {}; }

} // namespace decision_log
