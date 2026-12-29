#ifndef OMNIJT_SETTINGS_IMPORT_HPP_
#define OMNIJT_SETTINGS_IMPORT_HPP_

#include <QDateTime>
#include <QString>
#include <QVector>

class QWidget;

namespace omnijt
{
  struct UpstreamIniCandidate
  {
    QString label;
    QString iniPath;
    QString dataDir;
    QDateTime lastModified;
  };

  struct SettingsImportResult
  {
    bool imported {false};
    bool skippedAlreadyCurrent {false};
    bool backedUp {false};
    QString sourcePath;
    QString destPath;
    QString backupPath;
    QString error;
    QString statusLine;
  };

  QString currentIniPath ();
  QVector<UpstreamIniCandidate> findUpstreamInis ();

  // Read-only INI import with JTverse-group preservation, timestamped backup,
  // and [JTverse] ImportedForVersion stamp. Never opens srcIni for writing.
  // Applies SafetyOverrides ONLY when applySafetyOverrides is true (RX-only builds).
  SettingsImportResult importSettingsFromFile (
    QString const& srcIni,
    QString const& destIni,
    QString const& targetVersion,
    bool applySafetyOverrides,
    bool forceReimport = false);

  // Called on startup before MultiSettings opens the ini file.
  // Silent (no pop-ups). Records a short status message for the alert area / status bar.
  void maybeImportOnFirstLaunch ();

  // Status message produced by maybeImportOnFirstLaunch(), or empty if nothing was imported.
  QString startupImportStatusMessage ();

  // Interactive re-import from the File menu. Backs up JTverse's current ini first.
  // Returns true if a new ini was copied (caller should skip writeSettings on close).
  bool reimportSettingsInteractive (QWidget * parent);
}

#endif // OMNIJT_SETTINGS_IMPORT_HPP_
