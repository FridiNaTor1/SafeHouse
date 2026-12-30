#pragma once

struct SW;

namespace slyforge::voyage
{
// The story port owns these calls. Episode numbers are native EP_Venice .. EP_Isle.
bool startEpisode(SW* world, int episode);

// Called after queued movies and before the pending world is loaded. True only
// when an episode's authored ending has been redirected to its own port.
bool redirectEnding(SW* world, int dockRecord);
}
