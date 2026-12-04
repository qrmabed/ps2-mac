// korys kool konsoles: the PS2 app's own pieces.
#include "PS2Korys.h"

#include <QFileInfo>

#include "pcsx2/Config.h"
#include "pcsx2/GameList.h"
#include "pcsx2/GS/GS.h"

namespace Korys
{
Konsole::GameInfo ReadPS2(const QString& path)
{
  Konsole::GameInfo info;
  const QString file = QFileInfo(path).fileName();
  GameList::Entry entry;
  if (!GameList::PopulateEntryFromPath(path.toStdString(), &entry))
  {
    info.error = QStringLiteral("“%1” isn't a PS2 game, or it's damaged.").arg(file);
    return info;
  }
  if (entry.type == GameList::EntryType::PS1Disc)
  {
    info.error = QStringLiteral("“%1” is a PlayStation 1 game: the PS2 app plays PS2 games.").arg(file);
    return info;
  }
  if (entry.type != GameList::EntryType::PS2Disc && entry.type != GameList::EntryType::ELF)
  {
    info.error = QStringLiteral("“%1” isn't a PS2 game.").arg(file);
    return info;
  }
  info.ok = true;
  info.name = QString::fromStdString(entry.GetTitle(true));
  if (info.name.isEmpty())
    info.name = QFileInfo(path).completeBaseName();
  info.id = QString::fromStdString(entry.serial);
  return info;
}

QString Summary()
{
  return QStringLiteral("scale=%1x renderer=%2 vsync=%3 mtvu=%4 iopthread=%5")
      .arg(EmuConfig.GS.UpscaleMultiplier)
      .arg(QString::fromUtf8(Pcsx2Config::GSOptions::GetRendererName(EmuConfig.GS.Renderer)))
      .arg(EmuConfig.GS.VsyncEnable ? 1 : 0)
      .arg(EmuConfig.Speedhacks.vuThread ? 1 : 0)
      .arg(EmuConfig.Speedhacks.iopThread ? 1 : 0);
}
}  // namespace Korys
