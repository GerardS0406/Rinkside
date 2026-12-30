// HUT: the running game takes a lineup changed outside it (the F1 menu's HUT page, the website).
#pragma once

namespace nhl::hut_squad {

// The server's lineup is newer than the game's: the game asks for it again, as soon as no match is on. Any thread.
void Reload();

}  // namespace nhl::hut_squad
