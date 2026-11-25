#include "../../main/audio/conversation_policy.h"
#include <cassert>
#include <iostream>

int main() {
    using namespace ConversationPolicy;
    assert(!CanInterrupt(ConversationMode::WakeOnly, true, true, "你好"));
    assert(CanInterrupt(ConversationMode::Natural, true, true, "等一下"));
    assert(!CanInterrupt(ConversationMode::Natural, true, false, "等一下"));
    assert(!CanInterrupt(ConversationMode::Natural, false, true, "等一下"));
    assert(!CanInterrupt(ConversationMode::Natural, true, true, " ...\n"));
    assert(NeedsAec(true, false));
    assert(NeedsAec(true, true));
    assert(!NeedsAec(false, false));
    assert(NeedsAec(false, true));
    std::cout << "9 conversation policy assertions passed\n";
}
