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

// Controllers (common/DESIGN.md, "Controllers"), on PCSX2's own automatic mapping (DualShock 2, buttons by position,
// both motors). A controller that connects goes to the pad already bound to it, else to the first pad with no
// controller of its own (pad 1 keeps its keyboard keys too). A player's own changed mapping is never redone.
// Returns the player (1 or 2), 0 when both pads already have a controller, -1 when it's no controller (keyboard,
// mouse) or one already seen. UI thread.
int ControllerConnected(const QString& device, const QString& name);
// Returns the player it was (0: none); `name` = the name it connected with.
int ControllerDisconnected(const QString& device, QString* name);
// "Player 1: DualSense Wireless Controller", one line per connected controller that has a pad.
QStringList Players();
// Controls > Rumble: on by default; off sets both pads' motor strength to 0 (PCSX2's own vibration scale), on brings
// back what it was.
bool Rumble();
void SetRumble(bool on);

// Mods (common/DESIGN.md, "Mods"): .pnach patches → patches/<serial>_<CRC> <name>.pnach (switched with PCSX2's own
// enabled-patches list in the game's settings), texture replacement packs → textures/<serial>/replacements/<name>
// (texture replacement loading turned on for that game).
Konsole::Mods PS2Mods();
// Patch files and game settings are named <serial>_<CRC>: remember each game's CRC when it runs (for mods dropped
// while its disc is away, and for patch files named by CRC alone).
void RememberCrc(const QString& serial, quint32 crc);
}  // namespace Korys
