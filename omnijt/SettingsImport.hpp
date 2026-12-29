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

  QString currentIniPath ();
  QVector<UpstreamIniCandidate> findUpstreamInis ();

  // Called on startup before MultiSettings opens the ini file.
  // If Omni-JT has no ini yet, offers a read-only copy from WSJT-X / WSJT-Z.
  void maybeImportOnFirstLaunch ();

  // Interactive re-import from the File menu. Backs up Omni-JT's current ini first.
  // Returns true if a new ini was copied (caller should skip writeSettings on close).
  bool reimportSettingsInteractive (QWidget * parent);
}

#endif // OMNIJT_SETTINGS_IMPORT_HPP_
