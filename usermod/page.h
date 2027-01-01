// The page at http://<light>/charmy.
#pragma once
#include "agent.h"

namespace charmy {
// Call once, from setup. The page sets reset to ask the loop for a factory reset.
void ServePage(Agent& agent, std::atomic<bool>& reset);
}
