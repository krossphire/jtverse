#include "jtverse/src/SafetyOverrides.hpp"

#include <QByteArray>
#include <QFile>
#include <QVector>

namespace omnijt
{
  namespace
  {
    // QSettings IniFormat encoding of
    // QVariant::fromValue (TransceiverFactory::PTT_method_VOX)
    // (user type "TransceiverFactory::PTTMethod", enum key as QDataStream char*).
    char const * const ptt_vox_variant =
      "@Variant(\\0\\0\\0\\x7f\\0\\0\\0\\x1eTransceiverFactory::PTTMethod\\0\\0\\0\\0\\xfPTT_method_VOX\\0)";

    struct Line
    {
      QByteArray text;   // without line ending
      QByteArray eol;    // "\r\n", "\n" or ""
    };

    QVector<Line> splitLines (QByteArray const& data)
    {
      QVector<Line> lines;
      int start = 0;
      while (start < data.size ())
        {
          int nl = data.indexOf ('\n', start);
          Line l;
          if (nl < 0)
            {
              l.text = data.mid (start);
              start = data.size ();
            }
          else
            {
              l.text = data.mid (start, nl - start);
              l.eol = "\n";
              if (l.text.endsWith ('\r'))
                {
                  l.text.chop (1);
                  l.eol = "\r\n";
                }
              start = nl + 1;
            }
          lines.push_back (l);
        }
      return lines;
    }

    QByteArray joinLines (QVector<Line> const& lines)
    {
      QByteArray out;
      for (auto const& l : lines)
        {
          out += l.text;
          out += l.eol;
        }
      return out;
    }

    QString sectionName (QByteArray const& text)
    {
      QByteArray t = text.trimmed ();
      if (t.startsWith ('[') && t.endsWith (']'))
        {
          return QString::fromUtf8 (t.mid (1, t.size () - 2));
        }
      return QString ();
    }

    bool isSectionHeader (QByteArray const& text)
    {
      QByteArray t = text.trimmed ();
      return t.startsWith ('[') && t.endsWith (']');
    }

    // Key of a "key=value" line, or empty.
    QByteArray keyOf (QByteArray const& text)
    {
      int eq = text.indexOf ('=');
      if (eq <= 0) return {};
      return text.left (eq).trimmed ();
    }

    QByteArray valueOf (QByteArray const& text)
    {
      int eq = text.indexOf ('=');
      if (eq < 0) return {};
      return text.mid (eq + 1).trimmed ();
    }

    QString printable (QByteArray const& v)
    {
      QString s = QString::fromUtf8 (v);
      if (s.contains (QStringLiteral ("PTT_method_VOX"))) return QStringLiteral ("VOX");
      if (s.contains (QStringLiteral ("PTT_method_CAT"))) return QStringLiteral ("CAT");
      if (s.contains (QStringLiteral ("PTT_method_DTR"))) return QStringLiteral ("DTR");
      if (s.contains (QStringLiteral ("PTT_method_RTS"))) return QStringLiteral ("RTS");
      if (s.isEmpty ()) return QStringLiteral ("(empty)");
      return s;
    }

    bool isSavedConfigurationSection (QString const& section)
    {
      // Saved MultiSettings configurations live under [MultiSettings/<name>].
      return section.startsWith (QStringLiteral ("MultiSettings/"), Qt::CaseInsensitive);
    }
  }

  QString safetyOverrideDescription ()
  {
    return QStringLiteral (
      "Test-build safety overrides applied to the JTverse copy only:\n"
      "  - Rig = None (no CAT connection, no retuning, no Fake It split)\n"
      "  - PTT Method = VOX (never CAT / RTS / DTR)\n"
      "  - Audio output cleared if it was a DAX TX device (audio input unchanged)\n"
      "  - UDP Server = 127.0.0.1, UDP Server Port = 2238\n"
      "  - Auto Log = off\n"
      "  - PSK Reporter spotting = off\n"
      "  - Log kept as a read-only copy of wsjtx_log.adi");
  }

  SafetyOverrideResult applyTestBuildSafetyOverrides (QString const& iniPath)
  {
    SafetyOverrideResult res;

    QFile f {iniPath};
    if (!f.open (QIODevice::ReadOnly))
      {
        res.error = QStringLiteral ("Could not open %1 for reading: %2").arg (iniPath, f.errorString ());
        return res;
      }
    QByteArray const original = f.readAll ();
    f.close ();

    QVector<Line> lines = splitLines (original);
    QByteArray defaultEol = original.contains ("\r\n") ? "\r\n" : "\n";

    // Pass 1: rewrite existing keys.
    QString section;
    bool sawConfigSection = false;
    bool haveRig = false, havePtt = false, haveUdp = false, haveUdpPort = false;
    bool haveAutoLog = false, havePsk = false;
    int configLastLine = -1;   // last line index belonging to [Configuration]

    auto note = [&] (QString const& key, QByteArray const& before, QByteArray const& after) {
      if (before == after) return;
      res.changes << QStringLiteral ("[%1] %2: %3 -> %4")
        .arg (section, key, printable (before), printable (after));
    };

    for (int i = 0; i < lines.size (); ++i)
      {
        if (isSectionHeader (lines[i].text))
          {
            section = sectionName (lines[i].text);
            if (section == QStringLiteral ("Configuration")) sawConfigSection = true;
            continue;
          }
        bool const inConfig = (section == QStringLiteral ("Configuration"));
        bool const inSaved = isSavedConfigurationSection (section);
        if (!inConfig && !inSaved) continue;
        if (inConfig) configLastLine = i;

        QByteArray const key = keyOf (lines[i].text);
        if (key.isEmpty ()) continue;
        QByteArray const before = valueOf (lines[i].text);
        QByteArray after = before;
        QByteArray outValue;
        bool change = false;

        if (key == "Rig")
          {
            if (inConfig) haveRig = true;
            outValue = "None";
            change = true;
          }
        else if (key == "PTTMethod")
          {
            if (inConfig) havePtt = true;
            outValue = ptt_vox_variant;
            change = true;
          }
        else if (key == "SoundOutName")
          {
            QByteArray const upper = before.toUpper ();
            if (upper.contains ("DAX") && upper.contains ("TX"))
              {
                outValue = "";
                change = true;
              }
          }
        else if (key == "UDPServer")
          {
            if (inConfig) haveUdp = true;
            outValue = "127.0.0.1";
            change = true;
          }
        else if (key == "UDPServerPort")
          {
            if (inConfig) haveUdpPort = true;
            outValue = "2238";
            change = true;
          }
        else if (key == "AutoLog")
          {
            if (inConfig) haveAutoLog = true;
            outValue = "false";
            change = true;
          }
        else if (key == "PSKReporter")
          {
            if (inConfig) havePsk = true;
            outValue = "false";
            change = true;
          }

        if (change)
          {
            after = outValue;
            if (before != after)
              {
                lines[i].text = key + "=" + outValue;
                note (QString::fromLatin1 (key), before, after);
              }
          }
      }

    // Pass 2: add any missing keys to [Configuration] so the safe value
    // is explicit (defaults are safe anyway, except UDPServerPort=2237).
    struct Missing { bool have; char const * key; char const * value; };
    Missing const missing[] = {
      {haveRig, "Rig", "None"},
      {havePtt, "PTTMethod", ptt_vox_variant},
      {haveUdp, "UDPServer", "127.0.0.1"},
      {haveUdpPort, "UDPServerPort", "2238"},
      {haveAutoLog, "AutoLog", "false"},
      {havePsk, "PSKReporter", "false"},
    };

    QVector<Line> additions;
    section = QStringLiteral ("Configuration");
    for (auto const& m : missing)
      {
        if (m.have) continue;
        Line l;
        l.text = QByteArray (m.key) + "=" + m.value;
        l.eol = defaultEol;
        additions.push_back (l);
        res.changes << QStringLiteral ("[Configuration] %1: (absent) -> %2")
          .arg (QString::fromLatin1 (m.key), printable (m.value));
      }

    if (!additions.isEmpty ())
      {
        if (!sawConfigSection)
          {
            if (!lines.isEmpty () && lines.last ().eol.isEmpty ()) lines.last ().eol = defaultEol;
            Line h;
            h.text = "[Configuration]";
            h.eol = defaultEol;
            lines.push_back (h);
            for (auto const& a : additions) lines.push_back (a);
          }
        else
          {
            int insertAt = configLastLine >= 0 ? configLastLine + 1 : lines.size ();
            if (configLastLine < 0)
              {
                // [Configuration] exists but is empty: find the header.
                for (int i = 0; i < lines.size (); ++i)
                  {
                    if (isSectionHeader (lines[i].text)
                        && sectionName (lines[i].text) == QStringLiteral ("Configuration"))
                      {
                        insertAt = i + 1;
                        break;
                      }
                  }
              }
            if (insertAt > 0 && lines[insertAt - 1].eol.isEmpty ())
              {
                lines[insertAt - 1].eol = defaultEol;
              }
            for (int k = additions.size () - 1; k >= 0; --k)
              {
                lines.insert (insertAt, additions[k]);
              }
          }
      }

    QByteArray const updated = joinLines (lines);
    if (updated != original)
      {
        QFile out {iniPath};
        if (!out.open (QIODevice::WriteOnly | QIODevice::Truncate))
          {
            res.error = QStringLiteral ("Could not open %1 for writing: %2").arg (iniPath, out.errorString ());
            return res;
          }
        if (out.write (updated) != updated.size ())
          {
            res.error = QStringLiteral ("Short write to %1").arg (iniPath);
            out.close ();
            return res;
          }
        out.close ();
      }

    res.ok = true;
    return res;
  }
}
