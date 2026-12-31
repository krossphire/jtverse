// CLI check: apply Omni-JT test-build safety overrides to a COPY of an ini
// and print the watched keys before and after.
// Usage: safety_override_check <source.ini> <work-copy.ini>
#include "jtverse/src/SafetyOverrides.hpp"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>

namespace
{
  QStringList const watched {"Rig", "PTTMethod", "SoundInName", "SoundOutName",
                             "UDPServer", "UDPServerPort", "AutoLog", "PSKReporter",
                             "CATNetworkPort", "SplitMode"};

  QString decode (QString const& key, QString v)
  {
    if (key == "PTTMethod" || key == "SplitMode")
      {
        for (auto const* k : {"PTT_method_VOX", "PTT_method_CAT", "PTT_method_DTR", "PTT_method_RTS",
                              "split_mode_none", "split_mode_rig", "split_mode_emulate"})
          {
            if (v.contains (QLatin1String (k))) return QLatin1String (k);
          }
      }
    return v.isEmpty () ? QStringLiteral ("(empty)") : v;
  }

  QMap<QString, QString> readKeys (QString const& path)
  {
    QMap<QString, QString> out;
    QFile f {path};
    if (!f.open (QIODevice::ReadOnly)) return out;
    QString section;
    for (auto const& raw : QString::fromUtf8 (f.readAll ()).split ('\n'))
      {
        QString const line = raw.trimmed ();
        if (line.startsWith ('[')) { section = line; continue; }
        int eq = line.indexOf ('=');
        if (eq <= 0) continue;
        QString const key = line.left (eq).trimmed ();
        if (watched.contains (key))
          {
            out.insert (section + " " + key, decode (key, line.mid (eq + 1).trimmed ()));
          }
      }
    return out;
  }
}

int main (int argc, char * argv[])
{
  QCoreApplication app {argc, argv};
  QTextStream out {stdout};
  if (argc != 3)
    {
      out << "usage: safety_override_check <source.ini> <work-copy.ini>\n";
      return 2;
    }
  QString const src = QString::fromLocal8Bit (argv[1]);
  QString const dst = QString::fromLocal8Bit (argv[2]);
  if (QFileInfo {src}.canonicalFilePath () == QFileInfo {dst}.absoluteFilePath ())
    {
      out << "refusing to modify the source file\n";
      return 2;
    }
  QFile::remove (dst);
  if (!QFile::copy (src, dst))
    {
      out << "could not copy " << src << " to " << dst << "\n";
      return 2;
    }
  QFile::setPermissions (dst, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadUser | QFile::WriteUser);

  auto const before = readKeys (dst);
  auto const r = omnijt::applyTestBuildSafetyOverrides (dst);
  auto const after = readKeys (dst);

  out << "Source (read only): " << src << "\nWork copy:          " << dst << "\n\n";
  out << QStringLiteral ("%1 %2 %3\n").arg ("Key", -32).arg ("Before", -28).arg ("After");
  QStringList keys = before.keys ();
  for (auto const& k : after.keys ()) if (!keys.contains (k)) keys << k;
  keys.sort ();
  for (auto const& k : keys)
    {
      out << QStringLiteral ("%1 %2 %3\n").arg (k, -32)
             .arg (before.value (k, "(absent)"), -28).arg (after.value (k, "(absent)"));
    }
  out << "\n";
  if (!r.ok)
    {
      out << "FAILED: " << r.error << "\n";
      return 1;
    }
  out << "Test-build safety overrides applied\n";
  for (auto const& c : r.changes) out << "  " << c << "\n";

  // Idempotence: a second pass must change nothing.
  auto const r2 = omnijt::applyTestBuildSafetyOverrides (dst);
  out << "Second pass changes: " << r2.changes.size () << (r2.changes.isEmpty () ? " (idempotent)" : " (NOT idempotent)") << "\n";
  return r2.changes.isEmpty () ? 0 : 1;
}
