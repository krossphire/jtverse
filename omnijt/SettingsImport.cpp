#include "omnijt/SettingsImport.hpp"
#include "omnijt/SafetyOverrides.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QPushButton>
#include <QSet>
#include <QStandardPaths>
#include <algorithm>

#include "wsjtx_config.h"

namespace omnijt
{
  namespace
  {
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

    bool copyFileReadOnlySource (QString const& srcPath, QString const& dstPath, QString * errOut)
    {
      QFileInfo dstInfo {dstPath};
      QDir dstDir = dstInfo.dir ();
      if (!dstDir.exists () && !dstDir.mkpath ("."))
        {
          if (errOut) *errOut = QStringLiteral ("Could not create directory: %1").arg (dstDir.absolutePath ());
          return false;
        }

      QFile src {srcPath};
      if (!src.open (QIODevice::ReadOnly))
        {
          if (errOut) *errOut = QStringLiteral ("Could not open source file for reading: %1 (%2)")
                                  .arg (srcPath, src.errorString ());
          return false;
        }
      QByteArray const data = src.readAll ();
      src.close ();

      QFile dst {dstPath};
      if (!dst.open (QIODevice::WriteOnly | QIODevice::Truncate))
        {
          if (errOut) *errOut = QStringLiteral ("Could not write destination file: %1 (%2)")
                                  .arg (dstPath, dst.errorString ());
          return false;
        }
      if (dst.write (data) != data.size ())
        {
          if (errOut) *errOut = QStringLiteral ("Short write to destination file: %1").arg (dstPath);
          dst.close ();
          return false;
        }
      dst.close ();
      return true;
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
  }


    // Apply the RX-only test-build station safety overrides to the Omni-JT
    // copy (never the upstream file) and log the result.
    QString applySafetyOverridesAndDescribe (QString const& destIni)
    {
      auto const r = applyTestBuildSafetyOverrides (destIni);
      if (!r.ok)
        {
          qWarning ().noquote () << OMNIJT_APP_NAME ": test-build safety overrides FAILED:" << r.error;
          return QStringLiteral ("WARNING: Test-build safety overrides FAILED:\n  %1\n\n"
                                 "Check Settings > Radio before using " OMNIJT_APP_NAME ".").arg (r.error);
        }
      qInfo ().noquote () << OMNIJT_APP_NAME ": Test-build safety overrides applied to" << QDir::toNativeSeparators (destIni);
      for (auto const& c : r.changes) qInfo ().noquote () << OMNIJT_APP_NAME ":   " << c;
      QString msg = QStringLiteral ("Test-build safety overrides applied\n\n") + safetyOverrideDescription ();
      if (!r.changes.isEmpty ())
        {
          msg += QStringLiteral ("\n\nChanges in this import:\n  ") + r.changes.join (QStringLiteral ("\n  "));
        }
      return msg;
    }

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

    QString const selfCanonical = QFileInfo {currentIniPath ()}.canonicalFilePath ();

    for (auto const& root : candidateConfigRoots ())
      {
        QDir rootDir {root};
        for (auto const& p : probes)
          {
            QString const dirPath = rootDir.absoluteFilePath (QString::fromLatin1 (p.subDir));
            QString const iniPath = QDir {dirPath}.absoluteFilePath (QString::fromLatin1 (p.fileName));
            QFileInfo fi {iniPath};
            if (!fi.exists () || !fi.isFile ()) continue;

            QString const canon = fi.canonicalFilePath ();
            if (canon.isEmpty () || canon == selfCanonical || seen.contains (canon)) continue;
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

  void maybeImportOnFirstLaunch ()
  {
    QString const destIni = currentIniPath ();
    if (QFileInfo::exists (destIni)) return;

    auto const candidates = findUpstreamInis ();
    if (candidates.isEmpty ()) return;

    auto const& best = candidates.first ();
    QString const mtimeStr = best.lastModified.toLocalTime ().toString (QStringLiteral ("yyyy-MM-dd HH:mm:ss"));
    QString const appName = QCoreApplication::applicationName ();

    QString const text = QStringLiteral (
      "No %1 settings file exists yet.\n\n"
      "Found existing %2 settings:\n"
      "  %3\n"
      "  Last modified: %4\n\n"
      "Import a read-only copy into:\n"
      "  %5\n\n"
      "Your original WSJT-X / WSJT-Z files will NOT be modified.")
      .arg (appName, best.label, best.iniPath, mtimeStr, QDir::toNativeSeparators (destIni));

    auto const reply = QMessageBox::question (
      nullptr,
      appName + QStringLiteral (" - Import Existing Settings"),
      text,
      QMessageBox::Yes | QMessageBox::No,
      QMessageBox::Yes);

    if (reply != QMessageBox::Yes) return;

    QString err;
    if (!copyFileReadOnlySource (best.iniPath, destIni, &err))
      {
        QMessageBox::warning (nullptr, appName + QStringLiteral (" - Import Failed"), err);
        return;
      }

    maybeCopyWorkedBeforeLogReadOnly (best.dataDir);

    QString const safety = applySafetyOverridesAndDescribe (destIni);
    QMessageBox::information (nullptr, appName + QStringLiteral (" - Settings Imported"),
                              QStringLiteral ("Imported a read-only copy of:\n  %1\n\n")
                                .arg (best.iniPath) + safety);
  }

  bool reimportSettingsInteractive (QWidget * parent)
  {
    QString const appName = QCoreApplication::applicationName ();
    QString const destIni = currentIniPath ();
    auto const candidates = findUpstreamInis ();

    QString chosenPath;
    QString chosenDataDir;
    QDateTime chosenMtime;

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
          "Your current %4 settings will be backed up before importing.\n"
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
            chosenMtime = best.lastModified;
          }
        else if (box.clickedButton () == browseBtn)
          {
            chosenPath = QFileDialog::getOpenFileName (
              parent,
              QStringLiteral ("Select WSJT-X / WSJT-Z settings (.ini) to import"),
              QFileInfo {best.iniPath}.absolutePath (),
              QStringLiteral ("INI files (*.ini);;All files (*.*)"));
            if (!chosenPath.isEmpty ())
              {
                QFileInfo fi {chosenPath};
                chosenDataDir = fi.absolutePath ();
                chosenMtime = fi.lastModified ();
              }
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
        QFileInfo fi {chosenPath};
        chosenDataDir = fi.absolutePath ();
        chosenMtime = fi.lastModified ();
      }

    if (chosenPath.isEmpty ()) return false;

    QString backupPath;
    if (QFileInfo::exists (destIni))
      {
        QString const stamp = QDateTime::currentDateTime ().toString (QStringLiteral ("yyyyMMdd-HHmmss"));
        backupPath = destIni + QStringLiteral (".bak.") + stamp;
        QString backupErr;
        if (!copyFileReadOnlySource (destIni, backupPath, &backupErr))
          {
            QMessageBox::warning (parent, appName + QStringLiteral (" - Backup Failed"),
                                  QStringLiteral ("Could not back up current settings:\n%1").arg (backupErr));
            return false;
          }
      }

    QString err;
    if (!copyFileReadOnlySource (chosenPath, destIni, &err))
      {
        QMessageBox::warning (parent, appName + QStringLiteral (" - Import Failed"), err);
        return false;
      }

    maybeCopyWorkedBeforeLogReadOnly (chosenDataDir);

    QString const safety = applySafetyOverridesAndDescribe (destIni);

    QString msg = QStringLiteral (
      "Imported settings from:\n  %1\n  Last modified: %2\n\n"
      "Please close and restart %3 now for the imported settings to take effect.\n\n%4")
      .arg (QDir::toNativeSeparators (chosenPath),
            chosenMtime.toLocalTime ().toString (QStringLiteral ("yyyy-MM-dd HH:mm:ss")),
            appName,
            safety);
    if (!backupPath.isEmpty ())
      {
        msg += QStringLiteral ("\n\nPrevious settings backed up to:\n  %1")
                 .arg (QDir::toNativeSeparators (backupPath));
      }
    QMessageBox::information (parent, appName + QStringLiteral (" - Settings Re-imported"), msg);
    return true;
  }
}
