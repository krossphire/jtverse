// JTverse, GPL-3, derived from WSJT-X/WSJT-Z
// Unit tests for one-time settings migration from Common/MultiQSO/* and
// Common/Diagnostics/* into [JTverse].

#include "jtverse/src/SettingsMigration.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

using namespace omnijt;
namespace fs = std::filesystem;

namespace {
int gPass = 0, gFail = 0;
void check (bool cond, std::string const& msg)
{
  if (cond) ++gPass;
  else { ++gFail; std::cerr << "FAIL: " << msg << "\n"; }
}
} // namespace

int main ()
{
  std::string const legacyIni =
    "[Common]\r\n"
    "MyCall=K5PO\r\n"
    "MultiQSO\\MaxQSOs=2\r\n"
    "MultiQSO\\DupeWindowDays=30\r\n"
    "MultiQSO\\AbandonCooldownMin=15\r\n"
    "MultiQSO\\Slot3WhenNeeded=true\r\n"
    "MultiQSO\\ReportCompensation=false\r\n"
    "MultiQSO\\ShowRecent=true\r\n"
    "MultiQSO\\ClearSpot=false\r\n"
    "MultiQSO\\RecentCount=5\r\n"
    "MultiQSO\\PriorityRules=NeededDxcc:1,Distance:1\r\n"
    "MultiQSO\\AlwaysPrioritizeNeededDXCC=true\r\n"
    "MultiQSO\\PrioritizeCallers=true\r\n"
    "MultiQSO\\Favorites=W1AW,K1JT\r\n"
    "MultiQSO\\Blocklist=N0CALL\r\n"
    "MultiQSO\\TargetPeakDbfs=-1.5\r\n"
    "MultiQSO\\Simulate=true\r\n"
    "MultiQSO\\TabsCollapsed=false\r\n"
    "Diagnostics\\Enabled=true\r\n"
    "Diagnostics\\SaveTxWav=false\r\n"
    "Diagnostics\\MaxAgeDays=7\r\n"
    "Diagnostics\\MaxSizeMB=512\r\n"
    "MultiQSO\\UnknownCustomKey=keepme\r\n"
    "\r\n"
    "[JTverse]\r\n"
    "ImportedForVersion=0.1.0-alpha14\r\n";

  // 1. In-memory migration test
  {
    SettingsMigrationResult r;
    std::string out = SettingsMigration::migrateBytes (legacyIni, r);
    check (r.migrated && !r.alreadyMigrated, "legacy INI migrated");
    check (r.migratedKeys == 18, "all 18 present legacy keys migrated (got " + std::to_string (r.migratedKeys) + ")");
    check (out.find ("SchemaVersion=1\r\n") != std::string::npos, "SchemaVersion=1 written with CRLF preserved");
    check (out.find ("ImportedForVersion=0.1.0-alpha14\r\n") != std::string::npos, "ImportedForVersion preserved");
    check (out.find ("MaxQSOs=2\r\n") != std::string::npos, "MaxQSOs=2 under [JTverse]");
    check (out.find ("DupeWindowDays=30\r\n") != std::string::npos, "DupeWindowDays=30 under [JTverse]");
    check (out.find ("AbandonCooldownMin=15\r\n") != std::string::npos, "AbandonCooldownMin=15 under [JTverse]");
    check (out.find ("Slot3WhenNeeded=true\r\n") != std::string::npos, "Slot3WhenNeeded=true under [JTverse]");
    check (out.find ("ReportCompensation=false\r\n") != std::string::npos, "ReportCompensation=false under [JTverse]");
    check (out.find ("DiagnosticsSaveTxWav=false\r\n") != std::string::npos, "DiagnosticsSaveTxWav=false under [JTverse]");
    check (out.find ("DiagnosticsMaxSizeMB=512\r\n") != std::string::npos, "DiagnosticsMaxSizeMB=512 under [JTverse]");
    check (out.find ("MyCall=K5PO\r\n") != std::string::npos, "stock Common keys untouched");
    check (out.find ("MultiQSO\\MaxQSOs") == std::string::npos, "migrated legacy key removed from [Common]");
    check (out.find ("Simulate") == std::string::npos, "retired Simulate key dropped");
    check (out.find ("TabsCollapsed") == std::string::npos, "retired TabsCollapsed key dropped");
    check (out.find ("UnknownCustomKey=keepme") != std::string::npos, "unknown legacy key kept");

    SettingsMigrationResult r2;
    std::string out2 = SettingsMigration::migrateBytes (out, r2);
    check (r2.alreadyMigrated && !r2.migrated && out2 == out, "idempotent on second run");
  }

  // 2. File-level atomic migration + backup test
  {
    fs::path dir = "/tmp/jtverse-mig-test";
    fs::remove_all (dir);
    fs::create_directories (dir);
    fs::path ini = dir / "JTverse.ini";
    { std::ofstream f (ini, std::ios::binary); f << legacyIni; }

    SettingsMigrationResult r;
    check (SettingsMigration::migrateFile (ini.string (), r), "migrateFile succeeded");
    check (r.migrated && !r.backupPath.empty () && fs::exists (r.backupPath), "pre-migration backup created");

    std::ifstream bf (r.backupPath, std::ios::binary);
    std::ostringstream bss; bss << bf.rdbuf ();
    check (bss.str () == legacyIni, "backup is byte-for-byte identical to original");

    SettingsMigrationResult r2;
    check (SettingsMigration::migrateFile (ini.string (), r2) && r2.alreadyMigrated, "second migrateFile is no-op");
    fs::remove_all (dir);
  }

  // 3. Newer SchemaVersion left untouched
  {
    std::string newer = "[JTverse]\nSchemaVersion=99\nMaxQSOs=3\n";
    SettingsMigrationResult r;
    std::string out = SettingsMigration::migrateBytes (newer, r);
    check (r.alreadyMigrated && r.newerSchema && out == newer, "newer SchemaVersion left untouched");
  }

  std::cout << "test_settings_migration: " << gPass << " passed, " << gFail << " failed\n";
  return gFail == 0 ? 0 : 1;
}
