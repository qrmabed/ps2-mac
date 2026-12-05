// korys kool konsoles: the PS2 app's own pieces.
#include "PS2Korys.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "pcsx2/Config.h"
#include "pcsx2/GameList.h"
#include "pcsx2/GS/GS.h"
#include "pcsx2/Host.h"
#include "pcsx2/INISettingsInterface.h"
#include "pcsx2/Input/InputManager.h"
#include "pcsx2/SIO/Pad/Pad.h"
#include "pcsx2/VMManager.h"

#include "QtHost.h"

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

// ---- controllers ----------------------------------------------------------------------------------------------------

namespace
{
constexpr u32 kPads = 2;                 // the PS2's two controller ports (a multitap is left to the player)
std::map<QString, QString> s_connected;  // "SDL-0" → "DualSense Wireless Controller", while connected
const char* const kMotors[] = {"LargeMotorScale", "SmallMotorScale"};

// "SDL-0", "XInput-1", "DInput-2": a controller (the keyboard and the mouse/pointer are not)
bool IsController(const std::string& dev)
{
  return !dev.empty() && dev.find('-') != std::string::npos && dev.rfind("Keyboard", 0) != 0 &&
         dev.rfind("Pointer", 0) != 0;
}

// The controllers a pad's bindings point at (also chords: "SDL-0/L1 & SDL-0/R1").
std::set<std::string> PadDevices(const SettingsInterface& si, u32 pad)
{
  std::set<std::string> out;
  const std::string section = Pad::GetConfigSection(pad);
  for (const auto& kv : si.GetKeyValueList(section.c_str()))
  {
    const std::string& value = kv.second;
    size_t start = 0;
    while (start <= value.size())
    {
      size_t end = value.find('&', start);
      if (end == std::string::npos)
        end = value.size();
      std::string part = value.substr(start, end - start);
      part.erase(0, part.find_first_not_of(' '));
      const size_t slash = part.find('/');
      if (slash != std::string::npos && IsController(part.substr(0, slash)))
        out.insert(part.substr(0, slash));
      start = end + 1;
    }
  }
  return out;
}

bool RumbleOn(const SettingsInterface& si) { return si.GetBoolValue("Korys", "Rumble", true); }

// Rumble off = the pad's motor strength at 0; the strength it had waits in [Korys] for Rumble on.
void SetPadRumble(SettingsInterface& si, u32 pad, bool on)
{
  const std::string section = Pad::GetConfigSection(pad);
  for (const char* motor : kMotors)
  {
    const std::string saved = section + motor;  // "Pad1LargeMotorScale"
    if (on)
    {
      float v = si.GetFloatValue("Korys", saved.c_str(), Pad::DEFAULT_MOTOR_SCALE);
      if (v <= 0.0f)
        v = Pad::DEFAULT_MOTOR_SCALE;
      si.SetFloatValue(section.c_str(), motor, v);
      si.DeleteValue("Korys", saved.c_str());
    }
    else
    {
      const float v = si.GetFloatValue(section.c_str(), motor, Pad::DEFAULT_MOTOR_SCALE);
      if (v > 0.0f)
        si.SetFloatValue("Korys", saved.c_str(), v);
      si.SetFloatValue(section.c_str(), motor, 0.0f);
    }
  }
}

// PCSX2's own automatic mapping of a controller onto a pad (a DualShock 2 if the port was empty). The keyboard keys
// the pad had stay next to the controller's buttons, so the keyboard still plays when the controller is gone.
bool MapPad(SettingsInterface& si, u32 pad, const InputManager::GenericInputBindingMapping& mapping)
{
  const std::string section = Pad::GetConfigSection(pad);
  const Pad::ControllerInfo* info = Pad::GetConfigControllerType(si, section.c_str(), pad);
  if (!info || info->type == Pad::ControllerType::NotConnected)
  {
    si.SetStringValue(section.c_str(), "Type", Pad::GetControllerInfo(Pad::ControllerType::DualShock2)->name);
    info = Pad::GetConfigControllerType(si, section.c_str(), pad);
    if (!info)
      return false;
  }
  std::vector<std::pair<std::string, std::vector<std::string>>> keys;
  for (const InputBindingInfo& bi : info->bindings)
  {
    std::vector<std::string> kb;
    for (const std::string& b : si.GetStringList(section.c_str(), bi.name))
      if (b.rfind("Keyboard", 0) == 0)
        kb.push_back(b);
    if (!kb.empty())
      keys.emplace_back(bi.name, std::move(kb));
  }
  if (!Pad::MapController(si, pad, mapping))
    return false;
  for (const auto& [name, kb] : keys)
  {
    std::vector<std::string> list = si.GetStringList(section.c_str(), name.c_str());
    for (const std::string& k : kb)
      if (std::find(list.begin(), list.end(), k) == list.end())
        list.push_back(k);
    si.SetStringList(section.c_str(), name.c_str(), list);
  }
  if (!RumbleOn(si))
    SetPadRumble(si, pad, false);
  return true;
}

// A pad set up for a controller that isn't here: its mapping (maybe the player's own) moves to the new one.
void Retarget(SettingsInterface& si, u32 pad, const std::set<std::string>& old_devices, const std::string& dev)
{
  const std::string section = Pad::GetConfigSection(pad);
  std::vector<std::pair<std::string, std::string>> items = si.GetKeyValueList(section.c_str());
  for (auto& kv : items)
  {
    for (const std::string& old : old_devices)
    {
      const std::string from = old + "/", to = dev + "/";
      for (size_t pos = kv.second.find(from); pos != std::string::npos; pos = kv.second.find(from, pos + to.size()))
        kv.second.replace(pos, from.size(), to);
    }
  }
  si.SetKeyValueList(section.c_str(), items);
}

void ApplyPads()
{
  Host::CommitBaseSettingChanges();
  g_emu_thread->applySettings();
  g_emu_thread->reloadInputBindings();
}
}  // namespace

int ControllerConnected(const QString& device, const QString& name)
{
  const std::string dev = device.toStdString();
  if (!IsController(dev) || s_connected.count(device))
    return -1;  // the keyboard / mouse, or a controller already seen (connected + listed at start)
  s_connected[device] = name;
  // asked before taking the settings lock: it looks at the controller itself
  const InputManager::GenericInputBindingMapping mapping = InputManager::GetGenericBindingMapping(dev);
  int player = 0;
  bool changed = false;
  {
    auto lock = Host::GetSettingsLock();
    SettingsInterface& si = *Host::Internal::GetBaseSettingsLayer();
    // a pad already bound to this controller: it's that player's (unplugged and back, or set up by the player)
    for (u32 p = 0; p < kPads && !player; p++)
      if (PadDevices(si, p).count(dev))
        player = int(p) + 1;
    // else the first pad whose own controller isn't here (only the keyboard, or one that's unplugged)
    for (u32 p = 0; p < kPads && !player; p++)
    {
      const std::set<std::string> devs = PadDevices(si, p);
      if (std::any_of(devs.begin(), devs.end(),
                      [](const std::string& d) { return s_connected.count(QString::fromStdString(d)) != 0; }))
        continue;
      if (devs.empty())
      {
        if (mapping.empty() || !MapPad(si, p, mapping))
          break;  // PCSX2 can't map it by itself: the player can in Controller Settings
      }
      else
      {
        Retarget(si, p, devs, dev);
      }
      player = int(p) + 1;
      changed = true;
    }
  }
  if (changed)
    ApplyPads();
  return player;
}

int ControllerDisconnected(const QString& device, QString* name)
{
  const auto it = s_connected.find(device);
  if (it == s_connected.end())
    return 0;
  if (name)
    *name = it->second;
  s_connected.erase(it);
  const std::string dev = device.toStdString();
  auto lock = Host::GetSettingsLock();
  const SettingsInterface& si = *Host::Internal::GetBaseSettingsLayer();
  for (u32 p = 0; p < kPads; p++)
    if (PadDevices(si, p).count(dev))
      return int(p) + 1;
  return 0;
}

QStringList Players()
{
  QStringList out;
  auto lock = Host::GetSettingsLock();
  const SettingsInterface& si = *Host::Internal::GetBaseSettingsLayer();
  for (u32 p = 0; p < kPads; p++)
  {
    for (const std::string& d : PadDevices(si, p))
    {
      const auto it = s_connected.find(QString::fromStdString(d));
      if (it != s_connected.end())
      {
        out << QStringLiteral("Player %1: %2").arg(p + 1).arg(it->second);
        break;
      }
    }
  }
  return out;
}

bool Rumble()
{
  auto lock = Host::GetSettingsLock();
  return RumbleOn(*Host::Internal::GetBaseSettingsLayer());
}

void SetRumble(bool on)
{
  {
    auto lock = Host::GetSettingsLock();
    SettingsInterface& si = *Host::Internal::GetBaseSettingsLayer();
    if (RumbleOn(si) == on)
      return;
    si.SetBoolValue("Korys", "Rumble", on);
    for (u32 p = 0; p < kPads; p++)
      SetPadRumble(si, p, on);
  }
  Konsole::Log(QStringLiteral("rumble %1").arg(on ? QStringLiteral("on") : QStringLiteral("off")));
  ApplyPads();
}

// ---- mods -----------------------------------------------------------------------------------------------------------

namespace
{
const QString kOffSuffix = QStringLiteral(".off");

// "SLUS-20946", "slus_209.46", "SLUS20946" → "SLUS-20946"; empty when the text holds no PS2 game code.
QString SerialIn(const QString& text)
{
  static const QRegularExpression re(QStringLiteral("(?<![A-Za-z])([A-Za-z]{4})[-_ ]?(\\d{3})\\.?(\\d{2})(?!\\d)"));
  const QRegularExpressionMatch m = re.match(text);
  return m.hasMatch() ? m.captured(1).toUpper() + QLatin1Char('-') + m.captured(2) + m.captured(3) : QString();
}

bool IsSerialName(const QString& name)
{
  const QString s = SerialIn(name);
  return !s.isEmpty() && QString(name).remove(QRegularExpression(QStringLiteral("[^A-Za-z0-9]"))).size() <= 9;
}

QString CrcHex(u32 crc) { return QStringLiteral("%1").arg(crc, 8, 16, QLatin1Char('0')).toUpper(); }

u32 KnownCrc(const QString& serial)
{
  const std::string s = Host::GetBaseStringSettingValue("KorysCrc", serial.toStdString().c_str());
  bool ok = false;
  const u32 crc = QString::fromStdString(s).toUInt(&ok, 16);
  return ok ? crc : 0;
}

// The serial of a game known by its CRC (patch files named "ABCD1234.pnach").
QString SerialForCrc(const QString& crc)
{
  auto lock = Host::GetSettingsLock();
  for (const auto& kv : Host::Internal::GetBaseSettingsLayer()->GetKeyValueList("KorysCrc"))
    if (QString::fromStdString(kv.second).compare(crc, Qt::CaseInsensitive) == 0)
      return QString::fromStdString(kv.first);
  return {};
}

// The CRC PCSX2 names the game's patch file and settings with: from the disc, else as last seen running.
u32 CrcFor(const Konsole::Recent& game)
{
  GameList::Entry entry;
  if (QFileInfo::exists(game.path) && GameList::PopulateEntryFromPath(game.path.toStdString(), &entry) && entry.crc != 0)
    return entry.crc;
  return KnownCrc(game.id);
}

QString PatchesDir() { return QString::fromStdString(EmuFolders::Patches); }
QString GameTextures(const QString& serial) { return QDir(QString::fromStdString(EmuFolders::Textures)).filePath(serial); }
QString TexturesOn(const QString& serial) { return GameTextures(serial) + QStringLiteral("/replacements"); }
QString TexturesOff(const QString& serial) { return GameTextures(serial) + QStringLiteral("/replacements-off"); }

// The game's own settings file (gamesettings/<serial>_<CRC>.ini), changed and saved.
template <typename F>
void EditGameSettings(const QString& serial, u32 crc, const F& fn)
{
  INISettingsInterface ini(VMManager::GetGameSettingsPath(serial.toStdString(), crc));
  ini.Load();
  fn(ini);
  ini.Save();
}

// The labelled patch groups in a .pnach ("[Widescreen 16:9]"): PCSX2 runs one only when the game's settings
// enable it. Lines outside a group always run.
std::vector<std::string> PatchGroups(const QString& file)
{
  std::vector<std::string> out;
  QFile f(file);
  if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
    return out;
  while (!f.atEnd())
  {
    QString line = QString::fromUtf8(f.readLine());
    const qsizetype comment = line.indexOf(QStringLiteral("//"));
    if (comment >= 0)
      line.truncate(comment);
    line = line.trimmed();
    if (line.size() > 2 && line.front() == QLatin1Char('[') && line.back() == QLatin1Char(']'))
    {
      const std::string name = line.mid(1, line.size() - 2).toStdString();
      if (std::find(out.begin(), out.end(), name) == out.end())
        out.push_back(name);
    }
  }
  return out;
}

QString SafeName(QString name)
{
  name.replace(QRegularExpression(QStringLiteral("[/\\\\:*?\"<>|]")), QStringLiteral("-"));
  return name.trimmed();
}

// "SLUS-20946_ABCD1234 Widescreen" → "Widescreen"; "ABCD1234" → "".
QString StripGameCode(QString name)
{
  static const QRegularExpression code(
      QStringLiteral("^(?:[A-Za-z]{4}[-_ ]?\\d{3}\\.?\\d{2}(?:[_ -]+[0-9A-Fa-f]{8}(?![0-9A-Fa-f]))?|[0-9A-Fa-f]{8}(?![0-9A-Za-z]))"));
  name.remove(code);
  while (!name.isEmpty() && QStringLiteral(" _-.").contains(name.front()))
    name.remove(0, 1);
  return name.trimmed();
}

struct ModFile
{
  QString name;
  QString path;
  bool texture = false;
  bool off = false;  // texture pack in replacements-off, or a patch file renamed .pnach.off
};

std::vector<ModFile> ListMods(const Konsole::Recent& game)
{
  std::vector<ModFile> out;
  const QString serial = game.id.toUpper();
  if (serial.isEmpty())
    return out;
  for (const bool off : {false, true})
  {
    const QDir dir(off ? TexturesOff(serial) : TexturesOn(serial));
    for (const QFileInfo& d : dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase))
      out.push_back({d.fileName(), d.filePath(), true, off});
  }
  QStringList filters = {serial + QStringLiteral("_*.pnach"), serial + QStringLiteral("_*.pnach.off")};
  if (const u32 crc = KnownCrc(serial))
    filters << CrcHex(crc) + QStringLiteral("*.pnach") << CrcHex(crc) + QStringLiteral("*.pnach.off");
  for (const QFileInfo& f : QDir(PatchesDir()).entryInfoList(filters, QDir::Files, QDir::Name | QDir::IgnoreCase))
  {
    QString base = f.fileName();
    const bool off = base.endsWith(kOffSuffix, Qt::CaseInsensitive);
    if (off)
      base.chop(kOffSuffix.size());
    base.chop(6);  // ".pnach"
    const QString name = StripGameCode(base);
    out.push_back({name.isEmpty() ? base : name, f.filePath(), false, off});
  }
  return out;
}

// The CRC in a patch file's name ("SLUS-20946_ABCD1234 x.pnach", "ABCD1234.pnach"), else the one last seen.
u32 CrcOfPatchFile(const QString& file, const QString& serial)
{
  static const QRegularExpression re(QStringLiteral("(?:^|_)([0-9A-Fa-f]{8})(?![0-9A-Fa-f])"));
  const QRegularExpressionMatch m = re.match(QFileInfo(file).fileName());
  bool ok = false;
  const u32 crc = m.hasMatch() ? m.captured(1).toUInt(&ok, 16) : 0;
  return ok ? crc : KnownCrc(serial);
}

bool PatchOn(const ModFile& m, const QString& serial)
{
  if (m.off)
    return false;
  const std::vector<std::string> groups = PatchGroups(m.path);
  if (groups.empty())
    return true;
  const u32 crc = CrcOfPatchFile(m.path, serial);
  if (!crc)
    return true;
  INISettingsInterface ini(VMManager::GetGameSettingsPath(serial.toStdString(), crc));
  ini.Load();
  const std::vector<std::string> enabled = ini.GetStringList("Patches", "Enable");
  return std::any_of(groups.begin(), groups.end(),
                     [&](const std::string& g) { return std::find(enabled.begin(), enabled.end(), g) != enabled.end(); });
}

void EnableGroups(const QString& serial, u32 crc, const std::vector<std::string>& groups, bool on)
{
  if (groups.empty() || !crc)
    return;
  EditGameSettings(serial, crc, [&](INISettingsInterface& ini) {
    for (const std::string& g : groups)
    {
      if (on)
      {
        ini.AddToStringList("Patches", "Enable", g.c_str());
        ini.RemoveFromStringList("Patches", "Disable", g.c_str());
      }
      else
      {
        ini.RemoveFromStringList("Patches", "Enable", g.c_str());
      }
    }
  });
}

bool CopyTree(const QString& from, const QString& to)
{
  if (!QDir().mkpath(to))
    return false;
  QDirIterator it(from, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
  while (it.hasNext())
  {
    const QString file = it.next();
    const QString rel = QDir(from).relativeFilePath(file);
    if (rel.startsWith(QStringLiteral("__MACOSX")) || it.fileName() == QStringLiteral(".DS_Store"))
      continue;
    const QString dest = QDir(to).filePath(rel);
    QDir().mkpath(QFileInfo(dest).path());
    if (!QFile::copy(file, dest))
      return false;
  }
  return true;
}

// A folder Home unpacked from a zip is moved (fast); anything else of the player's is copied.
bool MoveOrCopy(const QString& from, const QString& to)
{
  QDir().mkpath(QFileInfo(to).path());
  const QString unpack = QDir(QString::fromStdString(EmuFolders::DataRoot)).filePath(QStringLiteral("home/unpack/"));
  if (QDir::cleanPath(from).startsWith(QDir::cleanPath(unpack) + QLatin1Char('/')) && QDir().rename(from, to))
    return true;
  return CopyTree(from, to);
}

bool IsPicture(const QString& file)
{
  static const QStringList kinds = {QStringLiteral("png"), QStringLiteral("dds"), QStringLiteral("jpg"),
                                    QStringLiteral("jpeg"), QStringLiteral("webp"), QStringLiteral("bmp"),
                                    QStringLiteral("tga"), QStringLiteral("tif"), QStringLiteral("tiff")};
  return kinds.contains(QFileInfo(file).suffix().toLower());
}

// The pack itself inside a dropped folder: under a folder named for the game ("SLUS-20946/"), its "replacements".
QString TextureRoot(const QString& dir, const QString& serial)
{
  QString root = dir;
  if (SerialIn(QFileInfo(dir).fileName()) != serial)
  {
    QDirIterator it(dir, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext())
    {
      const QString d = it.next();
      if (QDir(dir).relativeFilePath(d).count(QLatin1Char('/')) > 2)
        continue;
      if (IsSerialName(it.fileName()) && SerialIn(it.fileName()) == serial)
      {
        root = d;
        break;
      }
    }
  }
  for (const QFileInfo& d : QDir(root).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
    if (d.fileName().compare(QStringLiteral("replacements"), Qt::CaseInsensitive) == 0)
      return d.filePath();
  return root;
}

bool HasPictures(const QString& dir)
{
  QDirIterator it(dir, QDir::Files, QDirIterator::Subdirectories);
  while (it.hasNext())
    if (IsPicture(it.next()))
      return true;
  return false;
}

QString JoinAnd(const QStringList& parts)
{
  if (parts.size() <= 1)
    return parts.value(0);
  return QStringList(parts.mid(0, parts.size() - 1)).join(QStringLiteral(", ")) + QStringLiteral(" and ") + parts.back();
}

QString Install(const QString& path, const Konsole::Recent& game)
{
  const QFileInfo fi(path);
  const QString serial = game.id.toUpper();
  const QString notMod = QStringLiteral("!“%1” isn't a PS2 mod. PS2 mods are patch files (.pnach) and texture packs "
                                        "(folders of pictures).")
                             .arg(fi.fileName());
  if (serial.isEmpty())
    return QStringLiteral("!%1 has no game code, so it can't take mods.").arg(game.name);

  QStringList pnachs;
  QString textures;
  if (fi.isDir())
  {
    QDirIterator it(path, QStringList{QStringLiteral("*.pnach")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
      pnachs << it.next();
    pnachs.sort();
    textures = TextureRoot(path, serial);
    if (!HasPictures(textures))
      textures.clear();
  }
  else if (fi.suffix().compare(QStringLiteral("pnach"), Qt::CaseInsensitive) == 0)
  {
    pnachs << path;
  }
  if (pnachs.isEmpty() && textures.isEmpty())
    return notMod;

  const u32 crc = CrcFor(game);
  if (!crc)
    return QStringLiteral("!Couldn't read %1 to fit the mod to it. Is the drive with the game plugged in?").arg(game.name);

  QStringList added;
  if (!textures.isEmpty())
  {
    QString name = SafeName(fi.fileName());
    if (IsSerialName(name) || name.compare(QStringLiteral("replacements"), Qt::CaseInsensitive) == 0 ||
        name.compare(QStringLiteral("textures"), Qt::CaseInsensitive) == 0 || name.isEmpty())
      name = QStringLiteral("Texture pack");
    const QString dest = QDir(TexturesOn(serial)).filePath(name);
    QDir(dest).removeRecursively();  // the same name again: this one mod is replaced
    QDir(QDir(TexturesOff(serial)).filePath(name)).removeRecursively();
    if (!MoveOrCopy(textures, dest))
      return QStringLiteral("!Couldn't copy the texture pack “%1”. Is the disk full?").arg(name);
    EditGameSettings(serial, crc,
                     [](INISettingsInterface& ini) { ini.SetBoolValue("EmuCore/GS", "LoadTextureReplacements", true); });
    added << QStringLiteral("the texture pack “%1”").arg(name);
  }

  QStringList patchNames;
  for (const QString& p : pnachs)
  {
    QString name = SafeName(StripGameCode(QFileInfo(p).completeBaseName()));
    if (name.isEmpty() && pnachs.size() == 1 && fi.isDir() && !IsSerialName(fi.fileName()))
      name = SafeName(StripGameCode(fi.fileName()));
    const std::vector<std::string> groups = PatchGroups(p);
    if (name.isEmpty() && !groups.empty())
      name = SafeName(QString::fromStdString(groups.front()));
    if (name.isEmpty())
      name = QStringLiteral("Patch");
    const QString dest =
        QDir(PatchesDir()).filePath(QStringLiteral("%1_%2 %3.pnach").arg(serial, CrcHex(crc), name));
    QDir().mkpath(PatchesDir());
    QFile::remove(dest);  // the same name again: this one mod is replaced
    QFile::remove(dest + kOffSuffix);
    if (!QFile::copy(p, dest))
      return QStringLiteral("!Couldn't copy the patch “%1”. Is the disk full?").arg(name);
    EnableGroups(serial, crc, groups, true);
    patchNames << name;
  }
  if (patchNames.size() > 2)
    added << QStringLiteral("%1 patches").arg(patchNames.size());
  else
    for (const QString& n : patchNames)
      added << QStringLiteral("the patch “%1”").arg(n);
  return QStringLiteral("Added %1 to %2.").arg(JoinAnd(added), game.name);
}

// The game a dropped mod names by itself: a game code in its name or folders ("SLUS-20946/replacements"), a
// "SLUS-20946_ABCD1234.pnach" / "ABCD1234.pnach" file name, or a pnach's "gametitle=… (SLUS-20946)" line.
QString GameIdOf(const QString& path)
{
  auto check = [](const QString& name) -> QString {
    const QString serial = SerialIn(name);
    if (!serial.isEmpty())
      return serial;
    static const QRegularExpression crc(QStringLiteral("^([0-9A-Fa-f]{8})(?:[ _.-]|$)"));
    const QRegularExpressionMatch m = crc.match(name);
    return m.hasMatch() ? SerialForCrc(m.captured(1)) : QString();
  };
  const QFileInfo fi(path);
  if (QString id = check(fi.fileName()); !id.isEmpty())
    return id;
  if (fi.isDir())
  {
    QDirIterator it(path, QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    for (int n = 0; it.hasNext() && n < 4000; n++)
    {
      it.next();
      if ((it.fileInfo().isDir() || it.fileName().endsWith(QStringLiteral(".pnach"), Qt::CaseInsensitive)))
        if (QString id = check(it.fileName()); !id.isEmpty())
          return id;
    }
  }
  else if (fi.suffix().compare(QStringLiteral("pnach"), Qt::CaseInsensitive) == 0)
  {
    QFile f(path);
    if (f.open(QIODevice::ReadOnly | QIODevice::Text))
    {
      for (int n = 0; !f.atEnd() && n < 200; n++)
      {
        const QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (line.startsWith(QStringLiteral("gametitle"), Qt::CaseInsensitive))
          return SerialIn(line);
      }
    }
  }
  return {};
}
}  // namespace

Konsole::Mods PS2Mods()
{
  Konsole::Mods mods;
  mods.kinds = QStringLiteral("patches and texture packs");
  mods.fileTypes = {QStringLiteral("pnach")};
  mods.gameIdOf = GameIdOf;
  mods.install = Install;
  mods.list = [](const Konsole::Recent& game) {
    std::vector<Konsole::ModInfo> out;
    const QString serial = game.id.toUpper();
    for (const ModFile& m : ListMods(game))
      out.push_back({m.name, m.texture ? !m.off : PatchOn(m, serial)});
    return out;
  };
  mods.setEnabled = [](const Konsole::Recent& game, const QString& name, bool on) {
    const QString serial = game.id.toUpper();
    for (const ModFile& m : ListMods(game))
    {
      if (m.name != name)
        continue;
      if (m.texture)
      {
        if (m.off != on)
          continue;  // already where it should be
        const QString to = QDir(on ? TexturesOn(serial) : TexturesOff(serial)).filePath(m.name);
        QDir().mkpath(QFileInfo(to).path());
        QDir(to).removeRecursively();
        QDir().rename(m.path, to);
        continue;
      }
      const std::vector<std::string> groups = PatchGroups(m.path);
      QString file = m.path;
      // labelled patches: PCSX2's own enabled-patches list in the game's settings; unlabelled ones always run, so
      // their file is set aside (.pnach.off) instead
      if (m.off && (on || !groups.empty()))
      {
        QString back = file;
        back.chop(kOffSuffix.size());
        QFile::remove(back);
        if (QFile::rename(file, back))
          file = back;
      }
      if (!groups.empty())
        EnableGroups(serial, CrcOfPatchFile(file, serial), groups, on);
      else if (!on && !m.off)
      {
        QFile::remove(file + kOffSuffix);
        QFile::rename(file, file + kOffSuffix);
      }
    }
  };
  mods.folder = [](const Konsole::Recent& game) {
    const QString textures = GameTextures(game.id.toUpper());
    return QFileInfo(textures).isDir() || game.id.isEmpty() ? textures : PatchesDir();
  };
  return mods;
}

void RememberCrc(const QString& serial, quint32 crc)
{
  if (serial.isEmpty() || crc == 0 || KnownCrc(serial) == crc)
    return;
  Host::SetBaseStringSettingValue("KorysCrc", serial.toStdString().c_str(), CrcHex(crc).toStdString().c_str());
  Host::CommitBaseSettingChanges();
}
}  // namespace Korys
