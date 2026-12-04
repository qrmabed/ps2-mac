// korys kool konsoles: the PS2 app's own pieces (see common/DESIGN.md).
#pragma once
#include "KonsoleHome.h"

namespace Korys
{
// Reads a PS2 disc image: its name and game code (SLUS-…), from the disc and ARMSX2's game database.
// PS1 discs and other files are turned away with a plain message. PS2 discs carry no picture: the glyph stands in.
Konsole::GameInfo ReadPS2(const QString& path);

// "scale=2x renderer=Metal vsync=1 mtvu=1": the settings that matter for speed, for the play log.
QString Summary();
}  // namespace Korys
