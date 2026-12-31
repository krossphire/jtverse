#ifndef OMNIJT_SAFETY_OVERRIDES_HPP_
#define OMNIJT_SAFETY_OVERRIDES_HPP_

#include <QString>
#include <QStringList>

//
// Omni-JT RX-only test-build station safety overrides.
//
// Rewrites selected keys in an Omni-JT .ini (never in the upstream
// WSJT-X / WSJT-Z file) so a freshly imported configuration cannot
// touch the radio, the CAT server, QLog's UDP port or PSK Reporter.
// Works directly on the INI text so the QSettings @Variant(...) blobs
// and every other key are preserved byte-for-byte.
//
namespace omnijt
{
  struct SafetyOverrideResult
  {
    bool ok {false};
    QString error;
    QStringList changes;   // one line per key: "[Section] Key: before -> after"
  };

  // Apply the overrides in place to iniPath.
  SafetyOverrideResult applyTestBuildSafetyOverrides (QString const& iniPath);

  // Human-readable list of the overrides, for dialogs and the README.
  QString safetyOverrideDescription ();
}

#endif
