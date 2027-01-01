// A factory reset that leaves nothing of the light's owner on it, so it can be
// given away: WLED's own erases only its files, and not for good.
#pragma once

namespace charmy {

// Call once from setup, before anything of Charmy's is read. It finishes a
// reset that the page asked for, that WLED did by its own page or by holding
// button 0 for 10 seconds, or that a power cut stopped, and restarts. False: the
// storage would not erase, so Charmy must not start; the next start tries again.
bool FinishReset();

// Asks for a reset at the next start, from any task. Once it is true, pulling
// the plug does not cancel it.
bool AskForReset();

// Remembers the LED setup, which a reset keeps, for when WLED's files are gone.
// Call soon after WLED saves its settings. False: WLED is busy, so try again.
bool KeepLedSetup();

}  // namespace charmy
