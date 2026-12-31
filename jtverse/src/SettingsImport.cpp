#include "jtverse/src/SettingsImport.hpp"
#include "jtverse/src/SettingsMigration.hpp"
#include "jtverse/src/SafetyOverrides.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHash>
#include <QMessageBox>
#include <QPushButton>
#include <QSet>
#include <QStandardPaths>
#include <QStringList>
#include <QUuid>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
#include <algorithm>
#include <cstdio>

#include "wsjtx_config.h"

#ifndef OMNIJT_RX_ONLY
#  error "OMNIJT_RX_ONLY must be defined as 0 or 1 in wsjtx_config.h"
#endif

namespace omnijt
{
  namespace
  {
    QString g_startupImportStatus;

    QStringList candidateConfigRoots ()
    {
      QStringList roots;
      auto const genericCfg = QStandardPaths::writableLocation (QStandardPaths::GenericConfigLocation);
      if (!genericCfg.isEmpty ()) roots << genericCfg;

      auto const genericData = QStandardPaths::writableLocation (QStandardPaths::GenericDataLocation);
      if (!genericData.isEmpty () && !roots.contains (genericData)) roots << genericData;

      QDir appCfg {QStandardPaths::writableLocation (QStandardPaths::ConfigLocation)};
      if (appCfg.cdUp ())
        {
          auto const parentPath = appCfg.absolutePath ();
          if (!roots.contains (parentPath)) roots << parentPath;
        }
      return roots;
    }

    bool atomicWriteFile (QString const& dstPath, QByteArray const& data, QString * errOut)
    {
      QFileInfo dstInfo {dstPath};
      if (dstInfo.isSymLink ())
        {
          if (errOut) *errOut = QStringLiteral ("Refusing to overwrite symlink destination: %1").arg (dstPath);
          return false;
        }

      QDir dstDir = dstInfo.dir ();
      if (!dstDir.exists () && !dstDir.mkpath ("."))
        {
          if (errOut) *errOut = QStringLiteral ("Could not create directory: %1").arg (dstDir.absolutePath ());
          return false;
        }

      QString const tmpName = dstInfo.fileName () + QStringLiteral (".tmp-")
        + QUuid::createUuid ().toString (QUuid::WithoutBraces);
      QString const tmpPath = dstDir.absoluteFilePath (tmpName);

      QFile tmp {tmpPath};
      if (!tmp.open (QIODevice::WriteOnly | QIODevice::Truncate))
        {
          if (errOut) *errOut = QStringLiteral ("Could not create temp file: %1 (%2)").arg (tmpPath, tmp.errorString ());
          return false;
        }
      if (tmp.write (data) != data.size () || !tmp.flush ())
        {
          if (errOut) *errOut = QStringLiteral ("Short write or flush error: %1").arg (tmpPath);
          tmp.close ();
          QFile::remove (tmpPath);
          return false;
        }
      tmp.close ();

      // Replace destination atomically (breaks hard links instead of mutating upstream inode).
      // M6: on Windows, rename over an existing file fails, and remove-then-rename
      // left a window with no destination; a failed rename then deleted the temp
      // file too. MoveFileExW replaces in one step. On failure the previous
      // destination is intact and the temp file is kept only if it is not.
      bool moved = false;
#ifdef Q_OS_WIN
      moved = MoveFileExW (reinterpret_cast<LPCWSTR> (tmpPath.utf16 ()),
                           reinterpret_cast<LPCWSTR> (dstPath.utf16 ()),
                           MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
      // POSIX rename replaces an existing destination atomically.
      moved = ::rename (QFile::encodeName (tmpPath).constData (), QFile::encodeName (dstPath).constData ()) == 0;
#endif
      if (!moved)
        {
          if (errOut) *errOut = QStringLiteral ("Could not move temp file into place: %1").arg (dstPath);
          if (QFileInfo::exists (dstPath)) QFile::remove (tmpPath);
          return false;
        }
      return true;
    }

    bool copyFileReadOnlySource (QString const& srcPath, QString const& dstPath, QString * errOut)
    {
      QFile src {srcPath};
      if (!src.open (QIODevice::ReadOnly))
        {
          if (errOut) *errOut = QStringLiteral ("Could not open source file for reading: %1 (%2)")
                                  .arg (srcPath, src.errorString ());
          return false;
        }
      QByteArray const data = src.readAll ();
      src.close ();
      return atomicWriteFile (dstPath, data, errOut);
    }

    QByteArray stripUtf8Bom (QByteArray const& line)
    {
      if (line.size () >= 3
          && static_cast<unsigned char> (line[0]) == 0xEF
          && static_cast<unsigned char> (line[1]) == 0xBB
          && static_cast<unsigned char> (line[2]) == 0xBF)
        {
          return line.mid (3);
        }
      return line;
    }

    bool isJtverseOwnedSection (QByteArray const& section)
    {
      QByteArray const low = section.trimmed ().toLower ();
      return low == "multiqso" || low == "diagnostics" || low == "jtverse";
    }

    bool isJtverseOwnedKey (QByteArray const& key)
    {
      QByteArray const low = key.trimmed ().toLower ();
      return low.startsWith ("multiqso\\")
          || low.startsWith ("multiqso/")
          || low.startsWith ("diagnostics\\")
          || low.startsWith ("diagnostics/")
          || low.startsWith ("jtverse\\")
          || low.startsWith ("jtverse/");
    }

    bool isNeverPersistedTxKey (QByteArray const& key)
    {
      QByteArray const k = key.trimmed ().toLower ();
      int const sep = std::max (k.lastIndexOf ('\\'), k.lastIndexOf ('/'));
      QByteArray const leaf = (sep >= 0) ? k.mid (sep + 1) : k;
      return leaf == "txunlock" || leaf == "dummyloadtestmode";
    }

    QString readImportedForVersion (QByteArray const& iniBytes)
    {
      QList<QByteArray> const lines = iniBytes.split ('\n');
      QByteArray section;
      for (int i = 0; i < lines.size (); ++i)
        {
          QByteArray line = lines[i];
          if (i == 0) line = stripUtf8Bom (line);
          if (line.endsWith ('\r')) line.chop (1);
          QByteArray const trimmed = line.trimmed ();
          if (trimmed.startsWith ('[') && trimmed.endsWith (']'))
            {
              section = trimmed.mid (1, trimmed.size () - 2).trimmed ().toLower ();
              continue;
            }
          int const eq = trimmed.indexOf ('=');
          if (eq <= 0) continue;
          QByteArray const key = trimmed.left (eq).trimmed ().toLower ();
          QByteArray val = trimmed.mid (eq + 1).trimmed ();
          if (val.size () >= 2 && val.startsWith ('"') && val.endsWith ('"'))
            {
              val = val.mid (1, val.size () - 2);
            }
          if ((section == "jtverse" && key == "importedforversion")
              || key == "jtverse\\importedforversion"
              || key == "jtverse/importedforversion")
            {
              return QString::fromUtf8 (val);
            }
        }
      return {};
    }

    QByteArray mergeUpstreamWithJtverseGroups (
      QByteArray const& srcBytes,
      QByteArray const& existingDestBytes,
      QString const& targetVersion)
    {
      bool const useCrlf = srcBytes.contains ("\r\n");
      QByteArray const eol = useCrlf ? QByteArray ("\r\n") : QByteArray ("\n");

      // 1. Extract JTverse-owned sections and JTverse-prefixed keys from existing dest ini (raw bytes).
      QHash<QByteArray, QList<QByteArray>> preservedSections;
      QHash<QByteArray, QByteArray> sectionDisplayNames;
      QList<QByteArray> preservedSectionOrder;
      QHash<QByteArray, QList<QByteArray>> preservedPrefixedKeys;
      QHash<QByteArray, QByteArray> prefixedSectionNames;

      if (!existingDestBytes.isEmpty ())
        {
          QList<QByteArray> const dstLines = existingDestBytes.split ('\n');
          QByteArray curSec;
          for (int i = 0; i < dstLines.size (); ++i)
            {
              QByteArray line = dstLines[i];
              if (i == 0) line = stripUtf8Bom (line);
              if (line.endsWith ('\r')) line.chop (1);
              QByteArray const trimmed = line.trimmed ();
              if (trimmed.isEmpty ()) continue;
              if (trimmed.startsWith ('[') && trimmed.endsWith (']'))
                {
                  curSec = trimmed.mid (1, trimmed.size () - 2).trimmed ();
                  continue;
                }
              int const eq = trimmed.indexOf ('=');
              if (eq <= 0) continue;
              QByteArray const key = trimmed.left (eq).trimmed ();
              if (isNeverPersistedTxKey (key)) continue;
              {
                QByteArray full = key.toLower ();
                full.replace ('\\', '/');
                QByteArray const prefix = curSec.toLower () + "/" + full;
                if ((curSec.toLower () == "multiqso" && (full == "simulate" || full == "simsendudplog"))
                    || full == "multiqso/simulate" || full == "multiqso/simsendudplog"
                    || prefix.endsWith ("/multiqso/simulate") || prefix.endsWith ("/multiqso/simsendudplog"))
                  continue;
              }

              if (isJtverseOwnedSection (curSec))
                {
                  if (curSec.toLower () == "jtverse" && key.toLower () == "importedforversion") continue;
                  QByteArray const low = curSec.toLower ();
                  if (!sectionDisplayNames.contains (low))
                    {
                      sectionDisplayNames.insert (low, curSec);
                      preservedSectionOrder.push_back (low);
                    }
                  preservedSections[low].push_back (line);
                }
              else if (isJtverseOwnedKey (key))
                {
                  QByteArray const keyLow = key.toLower ();
                  if (keyLow == "jtverse\\importedforversion" || keyLow == "jtverse/importedforversion") continue;
                  QByteArray const secForKey = curSec.isEmpty () ? QByteArray ("General") : curSec;
                  QByteArray const low = secForKey.toLower ();
                  if (!prefixedSectionNames.contains (low))
                    {
                      prefixedSectionNames.insert (low, secForKey);
                    }
                  preservedPrefixedKeys[low].push_back (line);
                }
            }
        }

      // 2. Copy upstream ini bytes verbatim, stripping any JTverse-owned sections/keys,
      //    and re-inserting preserved prefixed keys at the end of matching sections.
      QList<QByteArray> const srcLines = srcBytes.split ('\n');
      QList<QByteArray> outLines;
      outLines.reserve (srcLines.size () + 64);

      QSet<QByteArray> emittedPrefixedSections;
      QByteArray curSec;
      bool skippingSection = false;

      auto flushPrefixedForCurrentSection = [&] () {
        if (curSec.isEmpty () || skippingSection) return;
        QByteArray const low = curSec.toLower ();
        if (preservedPrefixedKeys.contains (low) && !emittedPrefixedSections.contains (low))
          {
            int insertPos = outLines.size ();
            while (insertPos > 0 && outLines[insertPos - 1].trimmed ().isEmpty ()) --insertPos;
            auto const& keys = preservedPrefixedKeys[low];
            for (int i = 0; i < keys.size (); ++i)
              {
                outLines.insert (insertPos + i, keys[i]);
              }
            emittedPrefixedSections.insert (low);
          }
      };

      for (int idx = 0; idx < srcLines.size (); ++idx)
        {
          QByteArray line = srcLines[idx];
          if (idx == 0) line = stripUtf8Bom (line);
          if (line.endsWith ('\r')) line.chop (1);
          if (idx == srcLines.size () - 1 && line.isEmpty ()) break;

          QByteArray const trimmed = line.trimmed ();
          if (trimmed.startsWith ('[') && trimmed.endsWith (']'))
            {
              flushPrefixedForCurrentSection ();
              curSec = trimmed.mid (1, trimmed.size () - 2).trimmed ();
              skippingSection = isJtverseOwnedSection (curSec);
              if (!skippingSection) outLines.push_back (line);
              continue;
            }
          if (skippingSection) continue;

          int const eq = trimmed.indexOf ('=');
          if (eq > 0)
            {
              QByteArray const key = trimmed.left (eq).trimmed ();
              if (isJtverseOwnedKey (key) || isNeverPersistedTxKey (key)) continue;
            }
          outLines.push_back (line);
        }
      flushPrefixedForCurrentSection ();

      // Emit any preserved prefixed-key sections that didn't exist in upstream
      for (auto it = preservedPrefixedKeys.constBegin (); it != preservedPrefixedKeys.constEnd (); ++it)
        {
          if (emittedPrefixedSections.contains (it.key ())) continue;
          QByteArray const secName = prefixedSectionNames.value (it.key ());
          if (!outLines.isEmpty () && !outLines.last ().trimmed ().isEmpty ()) outLines.push_back (QByteArray ());
          outLines.push_back (QByteArray ("[") + secName + QByteArray ("]"));
          for (auto const& l : it.value ()) outLines.push_back (l);
        }

      // Emit preserved top-level JTverse sections ([MultiQSO], [Diagnostics], etc.)
      for (auto const& low : preservedSectionOrder)
        {
          if (low == "jtverse") continue;
          auto const& lines = preservedSections[low];
          if (lines.isEmpty ()) continue;
          if (!outLines.isEmpty () && !outLines.last ().trimmed ().isEmpty ()) outLines.push_back (QByteArray ());
          outLines.push_back (QByteArray ("[") + sectionDisplayNames.value (low) + QByteArray ("]"));
          for (auto const& l : lines) outLines.push_back (l);
        }

      // Emit [JTverse] section with preserved keys + ImportedForVersion stamp
      auto const jtLines = preservedSections.value ("jtverse");
      if (!jtLines.isEmpty () || !targetVersion.isEmpty ())
        {
          if (!outLines.isEmpty () && !outLines.last ().trimmed ().isEmpty ()) outLines.push_back (QByteArray ());
          outLines.push_back (QByteArray ("[JTverse]"));
          for (auto const& l : jtLines) outLines.push_back (l);
          if (!targetVersion.isEmpty ())
            {
              outLines.push_back (QByteArray ("ImportedForVersion=") + targetVersion.toUtf8 ());
            }
        }

      QByteArray out;
      for (int i = 0; i < outLines.size (); ++i)
        {
          out.append (outLines[i]);
          out.append (eol);
        }
      return out;
    }

    void maybeCopyWorkedBeforeLogReadOnly (QString const& srcDataDir)
    {
      if (srcDataDir.isEmpty ()) return;
      QFileInfo srcLog {QDir {srcDataDir}.absoluteFilePath (QStringLiteral ("wsjtx_log.adi"))};
      if (!srcLog.exists () || !srcLog.isFile ()) return;

      QString const dstDataDir = QStandardPaths::writableLocation (QStandardPaths::AppLocalDataLocation);
      if (dstDataDir.isEmpty ()) return;
      QFileInfo dstLog {QDir {dstDataDir}.absoluteFilePath (QStringLiteral ("wsjtx_log.adi"))};
      if (dstLog.exists ()) return;

      QString err;
      copyFileReadOnlySource (srcLog.absoluteFilePath (), dstLog.absoluteFilePath (), &err);
    }

    bool pathsResolveToSameFile (QString const& a, QString const& b)
    {
      QFileInfo ia {a};
      QFileInfo ib {b};
      QString ca = ia.canonicalFilePath ();
      QString cb = ib.canonicalFilePath ();
      if (ca.isEmpty ()) ca = QDir::cleanPath (ia.absoluteFilePath ());
      if (cb.isEmpty ()) cb = QDir::cleanPath (ib.absoluteFilePath ());
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
      return ca.compare (cb, Qt::CaseInsensitive) == 0;
#else
      return ca == cb;
#endif
    }

    QString makeBackupPath (QString const& destIni)
    {
      QString const stamp = QDateTime::currentDateTime ().toString (QStringLiteral ("yyyyMMdd-HHmmss"));
      QString base = destIni + QStringLiteral (".bak-") + stamp;
      if (!QFileInfo::exists (base) && !QFileInfo {base}.isSymLink ()) return base;
      for (int i = 1; i < 1000; ++i)
        {
          QString candidate = base + QStringLiteral ("-%1").arg (i);
          if (!QFileInfo::exists (candidate) && !QFileInfo {candidate}.isSymLink ()) return candidate;
        }
      return base + QStringLiteral ("-") + QUuid::createUuid ().toString (QUuid::WithoutBraces);
    }
  } // namespace

  QString currentIniPath ()
  {
    auto const configDir = QStandardPaths::writableLocation (QStandardPaths::ConfigLocation);
    QDir dir {configDir};
    return dir.absoluteFilePath (QCoreApplication::applicationName () + QStringLiteral (".ini"));
  }

  QVector<UpstreamIniCandidate> findUpstreamInis ()
  {
    QVector<UpstreamIniCandidate> found;
    QSet<QString> seen;

    struct Probe { char const * label; char const * subDir; char const * fileName; };
    static Probe const probes[] = {
      {"WSJT-X / WSJT-Z", "WSJT-X",  "WSJT-X.ini"},
      {"WSJT-Z",          "WSJT-Z",  "WSJT-Z.ini"},
      {"WSJT-X Improved", "WSJT-X",  "WSJT-X.ini"},
      {"Omni-JT",         "Omni-JT", "Omni-JT.ini"},
    };

    QString const selfPath = currentIniPath ();

    for (auto const& root : candidateConfigRoots ())
      {
        QDir rootDir {root};
        for (auto const& p : probes)
          {
            QString const dirPath = rootDir.absoluteFilePath (QString::fromLatin1 (p.subDir));
            QString const iniPath = QDir {dirPath}.absoluteFilePath (QString::fromLatin1 (p.fileName));
            QFileInfo fi {iniPath};
            if (!fi.exists () || !fi.isFile ()) continue;

            if (pathsResolveToSameFile (iniPath, selfPath)) continue;
            QString const canon = fi.canonicalFilePath ();
            if (canon.isEmpty () || seen.contains (canon)) continue;
            seen.insert (canon);

            UpstreamIniCandidate c;
            c.label = QString::fromLatin1 (p.label);
            c.iniPath = QDir::toNativeSeparators (fi.absoluteFilePath ());
            c.dataDir = dirPath;
            c.lastModified = fi.lastModified ();
            found.push_back (c);
          }
      }

    std::sort (found.begin (), found.end (), [] (UpstreamIniCandidate const& a, UpstreamIniCandidate const& b) {
      return a.lastModified > b.lastModified;
    });
    return found;
  }

  SettingsImportResult importSettingsFromFile (
    QString const& srcIni,
    QString const& destIni,
    QString const& targetVersion,
    bool applySafetyOverrides,
    bool forceReimport)
  {
    SettingsImportResult res;
    res.sourcePath = srcIni;
    res.destPath = destIni;

    if (QFileInfo {destIni}.isSymLink ())
      {
        res.error = QStringLiteral ("Refusing to write to symlink destination INI.");
        return res;
      }

    if (pathsResolveToSameFile (srcIni, destIni))
      {
        res.error = QStringLiteral ("Source and destination INI paths are identical.");
        return res;
      }

    // Read existing destination INI (if any) to check version stamp and preserve JTverse groups.
    QByteArray existingDestBytes;
    bool const destExists = QFileInfo::exists (destIni);
    if (destExists)
      {
        QFile dstIn {destIni};
        if (!dstIn.open (QIODevice::ReadOnly))
          {
            res.error = QStringLiteral ("Could not read existing destination INI: %1 (%2)")
                          .arg (destIni, dstIn.errorString ());
            return res;
          }
        existingDestBytes = dstIn.readAll ();
        dstIn.close ();

        if (!forceReimport && !targetVersion.isEmpty ())
          {
            QString const stamped = readImportedForVersion (existingDestBytes);
            if (stamped == targetVersion)
              {
                res.skippedAlreadyCurrent = true;
                return res;
              }
          }
      }

    // Open source strictly READ-ONLY.
    QFile src {srcIni};
    if (!src.open (QIODevice::ReadOnly))
      {
        res.error = QStringLiteral ("Could not open source file for reading: %1 (%2)")
                      .arg (srcIni, src.errorString ());
        return res;
      }
    QByteArray const srcBytes = src.readAll ();
    src.close ();

    // Back up existing destination before modifying it.
    if (destExists)
      {
        QString const bakPath = makeBackupPath (destIni);
        QString bakErr;
        if (!atomicWriteFile (bakPath, existingDestBytes, &bakErr))
          {
            res.error = QStringLiteral ("Could not back up existing settings: %1").arg (bakErr);
            return res;
          }
        res.backedUp = true;
        res.backupPath = bakPath;
      }

    QByteArray const merged = mergeUpstreamWithJtverseGroups (srcBytes, existingDestBytes, targetVersion);

    QString writeErr;
    if (!atomicWriteFile (destIni, merged, &writeErr))
      {
        res.error = writeErr;
        return res;
      }

    if (applySafetyOverrides)
      {
        auto const sr = applyTestBuildSafetyOverrides (destIni);
        if (!sr.ok)
          {
            // Roll back on RX-only safety override failure so live radio settings are never left behind.
            if (res.backedUp)
              {
                QString rbErr;
                atomicWriteFile (destIni, existingDestBytes, &rbErr);
              }
            else
              {
                QFile::remove (destIni);
              }
            res.error = QStringLiteral ("Safety overrides failed: %1").arg (sr.error);
            return res;
          }
      }

    res.imported = true;
    res.statusLine = res.backedUp
      ? QStringLiteral ("Settings: imported from WSJT-Z (backup saved)")
      : QStringLiteral ("Settings: imported from WSJT-Z");
    return res;
  }

  void maybeImportOnFirstLaunch ()
  {
    g_startupImportStatus.clear ();
    QString const destIni = currentIniPath ();
    QString const targetVer = QStringLiteral (OMNIJT_VERSION);

    auto runMigration = [&] () {
      SettingsMigrationResult mr;
      if (!SettingsMigration::migrateFile (destIni.toStdString (), mr))
        {
          qWarning ().noquote () << OMNIJT_APP_NAME ": settings migration failed:" << QString::fromStdString (mr.error);
        }
      else if (mr.migrated)
        {
          qInfo ().noquote () << OMNIJT_APP_NAME ": migrated" << mr.migratedKeys
                              << "legacy settings to [JTverse] (backup:" << QString::fromStdString (mr.backupPath) << ")";
        }
    };

    if (QFileInfo::exists (destIni))
      {
        QFile f {destIni};
        if (f.open (QIODevice::ReadOnly))
          {
            QByteArray const bytes = f.readAll ();
            f.close ();
            if (readImportedForVersion (bytes) == targetVer)
              {
                runMigration ();
                return;
              }
          }
      }

    auto const candidates = findUpstreamInis ();
    if (candidates.isEmpty ())
      {
        runMigration ();
        return;
      }

    auto const& best = candidates.first ();
#if OMNIJT_RX_ONLY
    bool const applySafety = true;
#else
    bool const applySafety = false;
#endif

    auto const r = importSettingsFromFile (best.iniPath, destIni, targetVer, applySafety, false);
    if (!r.imported)
      {
        if (!r.error.isEmpty ())
          {
            qWarning ().noquote () << OMNIJT_APP_NAME ": startup settings import failed:" << r.error;
          }
        return;
      }

    runMigration ();
    maybeCopyWorkedBeforeLogReadOnly (best.dataDir);
    g_startupImportStatus = r.statusLine;
    qInfo ().noquote () << OMNIJT_APP_NAME ":" << r.statusLine << "from" << best.iniPath;
  }

  QString startupImportStatusMessage ()
  {
    return g_startupImportStatus;
  }

  bool reimportSettingsInteractive (QWidget * parent)
  {
    QString const appName = QCoreApplication::applicationName ();
    QString const destIni = currentIniPath ();
    auto const candidates = findUpstreamInis ();

    QString chosenPath;
    QString chosenDataDir;

    if (!candidates.isEmpty ())
      {
        auto const& best = candidates.first ();
        QString const mtimeStr = best.lastModified.toLocalTime ().toString (QStringLiteral ("yyyy-MM-dd HH:mm:ss"));

        QMessageBox box {parent};
        box.setIcon (QMessageBox::Question);
        box.setWindowTitle (appName + QStringLiteral (" - Re-import Settings"));
        box.setText (QStringLiteral (
          "Found existing %1 settings:\n"
          "  %2\n"
          "  Last modified: %3\n\n"
          "Your current %4 settings will be backed up before importing, and your JTverse-specific settings will be kept.\n"
          "The source WSJT-X / WSJT-Z file will only be read and never modified.")
          .arg (best.label, best.iniPath, mtimeStr, appName));
        auto * importBtn = box.addButton (QStringLiteral ("Import This File"), QMessageBox::AcceptRole);
        auto * browseBtn = box.addButton (QStringLiteral ("Browse..."), QMessageBox::ActionRole);
        box.addButton (QMessageBox::Cancel);
        box.setDefaultButton (importBtn);
        box.exec ();

        if (box.clickedButton () == importBtn)
          {
            chosenPath = best.iniPath;
            chosenDataDir = best.dataDir;
          }
        else if (box.clickedButton () == browseBtn)
          {
            chosenPath = QFileDialog::getOpenFileName (
              parent,
              QStringLiteral ("Select WSJT-X / WSJT-Z settings (.ini) to import"),
              QFileInfo {best.iniPath}.absolutePath (),
              QStringLiteral ("INI files (*.ini);;All files (*.*)"));
            if (!chosenPath.isEmpty ()) chosenDataDir = QFileInfo {chosenPath}.absolutePath ();
          }
        else
          {
            return false;
          }
      }
    else
      {
        chosenPath = QFileDialog::getOpenFileName (
          parent,
          QStringLiteral ("Select WSJT-X / WSJT-Z settings (.ini) to import"),
          QStandardPaths::writableLocation (QStandardPaths::GenericConfigLocation),
          QStringLiteral ("INI files (*.ini);;All files (*.*)"));
        if (chosenPath.isEmpty ()) return false;
        chosenDataDir = QFileInfo {chosenPath}.absolutePath ();
      }

    if (chosenPath.isEmpty ()) return false;

#if OMNIJT_RX_ONLY
    bool const applySafety = true;
#else
    bool const applySafety = false;
#endif

    auto const r = importSettingsFromFile (
      chosenPath, destIni, QStringLiteral (OMNIJT_VERSION), applySafety, true);
    if (!r.imported)
      {
        QMessageBox::warning (parent, appName + QStringLiteral (" - Import Failed"), r.error);
        return false;
      }

    {
      SettingsMigrationResult mr;
      SettingsMigration::migrateFile (destIni.toStdString (), mr);
    }
    maybeCopyWorkedBeforeLogReadOnly (chosenDataDir);
    return true;
  }
}
