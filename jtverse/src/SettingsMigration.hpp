// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
//
// One-time settings migration from legacy Common/MultiQSO/* and
// Common/Diagnostics/* keys into one flat, versioned [JTverse] section.
// Pure C++17 (no Qt dependency) so it runs at startup before QSettings opens
// JTverse.ini and is directly unit-testable.

#ifndef JTVERSE_SETTINGS_MIGRATION_HPP_
#define JTVERSE_SETTINGS_MIGRATION_HPP_

#include <algorithm>
#include <cctype>
#include <cstdio>
#ifdef _WIN32
# include <windows.h>
#else
# include <sys/stat.h>
#endif
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace omnijt {

struct SettingsMigrationResult
{
  bool migrated = false;
  bool alreadyMigrated = false;
  bool newerSchema = false;
  int migratedKeys = 0;
  std::string backupPath;
  std::string error;
};

class SettingsMigration
{
public:
  static constexpr int kCurrentSchemaVersion = 1;

  struct KeyMap
  {
    char const* legacyPrefix; // "multiqso" or "diagnostics"
    char const* legacyKey;    // case-insensitive match
    char const* targetKey;    // flat PascalCase key under [JTverse]
  };

  static std::vector<KeyMap> const& keyTable ()
  {
    static std::vector<KeyMap> const kTable = {
      {"multiqso", "maxqsos", "MaxQSOs"},
      {"multiqso", "dupewindowdays", "DupeWindowDays"},
      {"multiqso", "abandoncooldownmin", "AbandonCooldownMin"},
      {"multiqso", "slot3whenneeded", "Slot3WhenNeeded"},
      {"multiqso", "reportcompensation", "ReportCompensation"},
      {"multiqso", "showrecent", "ShowRecent"},
      {"multiqso", "clearspot", "ClearSpot"},
      {"multiqso", "recentcount", "RecentCount"},
      {"multiqso", "priorityrules", "PriorityRules"},
      {"multiqso", "alwaysprioritizeneededdxcc", "AlwaysPrioritizeNeededDXCC"},
      {"multiqso", "prioritizecallers", "PrioritizeCallers"},
      {"multiqso", "favorites", "Favorites"},
      {"multiqso", "blocklist", "Blocklist"},
      {"multiqso", "targetpeakdbfs", "TargetPeakDbfs"},
      {"diagnostics", "enabled", "DiagnosticsEnabled"},
      {"diagnostics", "savetxwav", "DiagnosticsSaveTxWav"},
      {"diagnostics", "saverxwav", "DiagnosticsSaveRxWav"},
      {"diagnostics", "eventlog", "DiagnosticsEventLog"},
      {"diagnostics", "ratestats", "DiagnosticsRateStats"},
      {"diagnostics", "healthlog", "DiagnosticsHealthLog"},
      {"diagnostics", "maxagedays", "DiagnosticsMaxAgeDays"},
      {"diagnostics", "maxsizemb", "DiagnosticsMaxSizeMB"},
    };
    return kTable;
  }

  static std::string toLower (std::string s)
  {
    for (char& c : s) c = static_cast<char> (std::tolower (static_cast<unsigned char> (c)));
    return s;
  }

  static std::string trim (std::string const& s)
  {
    std::size_t a = 0;
    while (a < s.size () && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) ++a;
    std::size_t b = s.size ();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) --b;
    return s.substr (a, b - a);
  }

  static std::string normSep (std::string s)
  {
    for (char& c : s) if (c == '\\') c = '/';
    return toLower (s);
  }

  static bool isRetiredKey (std::string const& secLow, std::string const& keyNorm)
  {
    std::string full = secLow.empty () ? keyNorm : (secLow + "/" + keyNorm);
    auto endsWith = [] (std::string const& str, std::string const& suf) {
      return str.size () >= suf.size () && str.compare (str.size () - suf.size (), suf.size (), suf) == 0;
    };
    if (endsWith (full, "/multiqso/simulate") || full == "multiqso/simulate"
        || endsWith (full, "/multiqso/simsendudplog") || full == "multiqso/simsendudplog"
        || endsWith (full, "/multiqso/tabscollapsed") || full == "multiqso/tabscollapsed")
      return true;
    std::size_t slash = keyNorm.rfind ('/');
    std::string tail = (slash == std::string::npos) ? keyNorm : keyNorm.substr (slash + 1);
    if (tail == "txunlock" || tail == "dummyloadtestmode") return true;
    return false;
  }

  static std::string matchLegacyTarget (std::string const& secLow, std::string const& keyNorm, int& priority)
  {
    // Priority: 1 = Common/MultiQSO or Common/Diagnostics,
    //           2 = top-level [MultiQSO] or [Diagnostics],
    //           3 = MainWindow/MultiQSO
    for (auto const& km : keyTable ())
      {
        std::string const prefSlash = std::string (km.legacyPrefix) + "/" + km.legacyKey;
        if (secLow == "common" && keyNorm == prefSlash)
          {
            priority = 1;
            return km.targetKey;
          }
        if (secLow == km.legacyPrefix && keyNorm == km.legacyKey)
          {
            priority = 2;
            return km.targetKey;
          }
        if (secLow == "mainwindow" && keyNorm == prefSlash)
          {
            priority = 3;
            return km.targetKey;
          }
      }
    priority = 99;
    return {};
  }

  // Migrate INI bytes in memory. Returns migrated bytes (or original bytes if no-op).
  static std::string migrateBytes (std::string const& raw, SettingsMigrationResult& out)
  {
    out = SettingsMigrationResult {};
    if (raw.empty ()) return raw;

    bool const crlf = raw.find ("\r\n") != std::string::npos;
    std::string const eol = crlf ? "\r\n" : "\n";

    std::vector<std::string> lines;
    {
      std::size_t pos = 0;
      while (pos <= raw.size ())
        {
          std::size_t nl = raw.find ('\n', pos);
          if (nl == std::string::npos)
            {
              if (pos < raw.size ()) lines.push_back (raw.substr (pos));
              break;
            }
          std::string l = raw.substr (pos, nl - pos);
          if (!l.empty () && l.back () == '\r') l.pop_back ();
          lines.push_back (std::move (l));
          pos = nl + 1;
        }
    }

    // First pass: check existing [JTverse] SchemaVersion and existing keys
    std::map<std::string, std::string> existingJtverse; // lower(key) -> raw value
    int existingSchema = 0;
    {
      std::string curSec;
      for (auto const& l : lines)
        {
          std::string t = trim (l);
          if (t.size () >= 2 && t.front () == '[' && t.back () == ']')
            {
              curSec = toLower (trim (t.substr (1, t.size () - 2)));
              continue;
            }
          if (curSec != "jtverse") continue;
          std::size_t eq = l.find ('=');
          if (eq == std::string::npos) continue;
          std::string k = trim (l.substr (0, eq));
          std::string v = l.substr (eq + 1);
          std::string kl = toLower (k);
          existingJtverse[kl] = v;
          if (kl == "schemaversion")
            {
              try { existingSchema = std::stoi (trim (v)); } catch (...) { existingSchema = 0; }
            }
        }
    }

    if (existingSchema >= kCurrentSchemaVersion)
      {
        out.alreadyMigrated = true;
        if (existingSchema > kCurrentSchemaVersion) out.newerSchema = true;
        return raw;
      }

    // Second pass: collect legacy keys by precedence, mark lines to remove
    struct Pick { int prio = 99; std::string rawVal; };
    std::map<std::string, Pick> picked; // targetKey -> Pick
    std::vector<bool> dropLine (lines.size (), false);
    bool hasJtverseSection = false;
    std::size_t jtverseSectionEnd = lines.size ();

    {
      std::string curSec;
      bool inJtverse = false;
      for (std::size_t i = 0; i < lines.size (); ++i)
        {
          std::string t = trim (lines[i]);
          if (t.size () >= 2 && t.front () == '[' && t.back () == ']')
            {
              if (inJtverse) { jtverseSectionEnd = i; inJtverse = false; }
              curSec = toLower (trim (t.substr (1, t.size () - 2)));
              if (curSec == "jtverse") { hasJtverseSection = true; inJtverse = true; }
              continue;
            }
          std::size_t eq = lines[i].find ('=');
          if (eq == std::string::npos) continue;
          std::string k = trim (lines[i].substr (0, eq));
          std::string v = lines[i].substr (eq + 1);
          std::string kn = normSep (k);

          if (isRetiredKey (curSec, kn))
            {
              dropLine[i] = true;
              continue;
            }
          if (curSec == "jtverse") continue;

          int prio = 99;
          std::string target = matchLegacyTarget (curSec, kn, prio);
          if (!target.empty ())
            {
              dropLine[i] = true;
              // Only take if [JTverse] does not already define this key
              if (existingJtverse.find (toLower (target)) == existingJtverse.end ())
                {
                  auto it = picked.find (target);
                  if (it == picked.end () || prio < it->second.prio)
                    { Pick p; p.prio = prio; p.rawVal = v; picked[target] = p; }
                }
            }
        }
      if (inJtverse) jtverseSectionEnd = lines.size ();
    }

    // Build [JTverse] additions (SchemaVersion=1 + migrated keys in table order)
    std::vector<std::string> addLines;
    if (existingJtverse.find ("schemaversion") == existingJtverse.end ())
      addLines.push_back ("SchemaVersion=" + std::to_string (kCurrentSchemaVersion));
    for (auto const& km : keyTable ())
      {
        auto it = picked.find (km.targetKey);
        if (it != picked.end ())
          {
            addLines.push_back (std::string (km.targetKey) + "=" + it->second.rawVal);
            ++out.migratedKeys;
          }
      }

    std::vector<std::string> outLines;
    outLines.reserve (lines.size () + addLines.size () + 4);
    for (std::size_t i = 0; i < lines.size (); ++i)
      {
        if (hasJtverseSection && i == jtverseSectionEnd)
          {
            for (auto const& al : addLines) outLines.push_back (al);
          }
        if (!dropLine[i]) outLines.push_back (lines[i]);
      }
    if (hasJtverseSection && jtverseSectionEnd == lines.size ())
      {
        for (auto const& al : addLines) outLines.push_back (al);
      }
    else if (!hasJtverseSection)
      {
        if (!outLines.empty () && !trim (outLines.back ()).empty ())
          outLines.push_back ("");
        outLines.push_back ("[JTverse]");
        for (auto const& al : addLines) outLines.push_back (al);
      }

    std::ostringstream oss;
    for (std::size_t i = 0; i < outLines.size (); ++i)
      oss << outLines[i] << eol;

    out.migrated = true;
    return oss.str ();
  }

#ifdef _WIN32
#define NATIVEPATH(p) widePath (p).c_str ()
  // M6: paths arrive as UTF-8 (QString::toStdString); the ANSI APIs expect the
  // system code page, so non-ASCII user folders failed and skipped migration.
  static std::wstring widePath (std::string const& utf8)
  {
    if (utf8.empty ()) return std::wstring ();
    int const n = MultiByteToWideChar (CP_UTF8, 0, utf8.c_str (), static_cast<int> (utf8.size ()), nullptr, 0);
    std::wstring w;
    w.resize (static_cast<std::size_t> (std::max (n, 0)));
    if (n > 0) MultiByteToWideChar (CP_UTF8, 0, utf8.c_str (), static_cast<int> (utf8.size ()), &w[0], n);
    return w;
  }
#endif

  static bool fileExists (std::string const& path)
  {
#ifdef _WIN32
    DWORD attr = GetFileAttributesW (widePath (path).c_str ());
    return attr != INVALID_FILE_ATTRIBUTES;
#else
#define NATIVEPATH(p) (p).c_str ()
    struct stat st;
    return lstat (path.c_str (), &st) == 0;
#endif
  }

  static bool isSymlinkPath (std::string const& path)
  {
#ifdef _WIN32
    DWORD attr = GetFileAttributesW (widePath (path).c_str ());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
    struct stat st;
    return lstat (path.c_str (), &st) == 0 && S_ISLNK (st.st_mode);
#endif
  }

  // Atomic, backed-up, symlink-refusing file migration (C++11 portable).
  static bool migrateFile (std::string const& iniPath, SettingsMigrationResult& out)
  {
    out = SettingsMigrationResult {};
    if (!fileExists (iniPath)) return true;
    if (isSymlinkPath (iniPath))
      {
        out.error = "Refusing to migrate symlink: " + iniPath;
        return false;
      }

    std::string raw;
    {
      std::ifstream ifs (NATIVEPATH (iniPath), std::ios::binary);
      if (!ifs) { out.error = "Cannot open for read: " + iniPath; return false; }
      std::ostringstream ss;
      ss << ifs.rdbuf ();
      raw = ss.str ();
    }

    std::string migrated = migrateBytes (raw, out);
    if (out.alreadyMigrated || !out.migrated) return true;

    std::string bak = iniPath + ".pre-settings-v1";
    for (int n = 1; fileExists (bak) && n < 1000; ++n)
      bak = iniPath + ".pre-settings-v1." + std::to_string (n);
    if (isSymlinkPath (bak))
      {
        out.error = "Refusing to write backup symlink: " + bak;
        return false;
      }
    {
      std::ofstream bfs (NATIVEPATH (bak), std::ios::binary | std::ios::trunc);
      if (!bfs) { out.error = "Cannot create backup: " + bak; return false; }
      bfs.write (raw.data (), static_cast<std::streamsize> (raw.size ()));
      if (!bfs) { out.error = "Backup write failed: " + bak; return false; }
    }
    out.backupPath = bak;

    std::string tmp = iniPath + ".migrate.tmp";
    if (isSymlinkPath (tmp))
      {
        out.error = "Refusing to write temp symlink: " + tmp;
        return false;
      }
    {
      std::ofstream tfs (NATIVEPATH (tmp), std::ios::binary | std::ios::trunc);
      if (!tfs) { out.error = "Cannot open temp file: " + tmp; return false; }
      tfs.write (migrated.data (), static_cast<std::streamsize> (migrated.size ()));
      if (!tfs) { out.error = "Temp write failed: " + tmp; return false; }
    }
#ifdef _WIN32
    if (!MoveFileExW (widePath (tmp).c_str (), widePath (iniPath).c_str (), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
      {
        DeleteFileW (widePath (tmp).c_str ());
        out.error = "Atomic replace failed";
        return false;
      }
#else
    if (std::rename (tmp.c_str (), iniPath.c_str ()) != 0)
      {
        std::remove (tmp.c_str ());
        out.error = "Atomic rename failed";
        return false;
      }
#endif
    return true;
  }
};

} // namespace omnijt

#endif
