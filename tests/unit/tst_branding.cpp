// The app's name and look: data saved under the earlier name is taken over,
// that name is nowhere else in what ships, and no panel or dialog uses an
// unstyled Qt control (ui/qml/Controls has ours).

#include "Serialization/LegacyData.h"
#include "Sync/NativeRigs.h"
#include "Sync/NativeStore.h"

#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtTest/QTest>

using namespace Qt::StringLiterals;
using namespace spatialae;

namespace {

void write(const QString &path, const QByteArray &text)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(text);
}

QByteArray read(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

const QString kSource = QStringLiteral(SPATIALAE_SOURCE_DIR);

// Every match of `pattern` in these folders' text files, as "file:line: text".
QStringList matches(const QStringList &folders, const QRegularExpression &pattern, const QStringList &except)
{
    QStringList found;
    for (const QString &folder : folders) {
        for (QDirIterator it(kSource + u'/' + folder, QDir::Files, QDirIterator::Subdirectories); it.hasNext();) {
            const QString path = it.next();
            const QString name = QDir(kSource).relativeFilePath(path);
            if (std::any_of(except.begin(), except.end(), [&](const QString &e) { return name.startsWith(e); }))
                continue;
            const QStringList lines = QString::fromUtf8(read(path)).split(u'\n');
            for (qsizetype i = 0; i < lines.size(); ++i)
                if (pattern.match(lines[i]).hasMatch() || (i == 0 && pattern.match(name).hasMatch()))
                    found << u"%1:%2: %3"_s.arg(name).arg(i + 1).arg(lines[i].trimmed().left(120));
        }
    }
    return found;
}

} // namespace

class TestBranding : public QObject
{
    Q_OBJECT

private slots:
    void earlierDataIsTakenOver()
    {
        QTemporaryDir dir;
        const QString to = dir.filePath(u"SpatialAe"_s);
        const QString from = legacyFolderFor(to);
        const QString uuid = sync::NativeStore::newUuid();
        write(from + u"/settings.ini"_s, "[viewport]\nshowGrid=false\n");
        write(from + u"/native/"_s + uuid + u".json"_s,
              "{\"format\":\"raf3d-native\",\"version\":1,\"uuid\":\"" + uuid.toLatin1() +
                  "\",\"comp\":{},\"layers\":[],\"aeTags\":{\"17\":[\"raf:rig=a\",\"raf:part=camera\",\"raf:bakedOutput\"]}}");
        write(from + u"/shortcuts/preset-My.json"_s, "{\"format\": \"raf3d-shortcuts\", \"name\": \"raf: mine\"}");
        write(from + u"/logs/old.log"_s, "x");
        QDir().mkpath(to + u"/logs"_s); // the new version has started: that alone is no data

        QString error;
        QCOMPARE(importLegacyData(from, to, &error), 3);
        QCOMPARE(error, QString());
        QCOMPARE(read(to + u"/settings.ini"_s), read(from + u"/settings.ini"_s));
        QVERIFY(!QFile::exists(to + u"/logs/old.log"_s));
        QVERIFY(!QFile::exists(to + u"/importing"_s));
        // The rig file reads, and its baked layers are still known as such.
        const auto data = sync::nativeCompDataFromJson(
            QJsonDocument::fromJson(read(to + u"/native/"_s + uuid + u".json"_s)).object(), &error);
        QVERIFY2(data, qPrintable(error));
        QVERIFY(data->aeTags.value(17).contains(QLatin1String(sync::kBakedOutputTag)));
        QCOMPARE(QJsonDocument::fromJson(read(to + u"/shortcuts/preset-My.json"_s))[u"format"_s].toString(),
                 u"spatialae-shortcuts"_s);
        // The old files are as they were.
        QVERIFY(read(from + u"/native/"_s + uuid + u".json"_s).contains("raf3d-native"));

        // Once only: what the new version saved is never replaced.
        write(to + u"/settings.ini"_s, "new");
        QCOMPARE(importLegacyData(from, to, &error), 0);
        QCOMPARE(read(to + u"/settings.ini"_s), QByteArray("new"));
        QCOMPARE(importLegacyData(dir.filePath(u"none"_s), dir.filePath(u"b"_s), &error), 0);
    }

    void theEarlierNameIsGone()
    {
        const QStringList found = matches({u"app"_s, u"cmake"_s, u"core"_s, u"docs"_s, u"installer"_s, u"integration"_s, u"plugins"_s,
                                           u"prototypes"_s, u"scripts"_s, u"ui"_s, u"viewport"_s},
                                          QRegularExpression(u"raf[ _-]?3d|\\bRAF\\b|[a-z]Raf[A-Z(]|\"raf:"_s),
                                          {u"core/Serialization/LegacyData"_s, u"scripts/install-"_s});
        QVERIFY2(found.isEmpty(), qPrintable(found.join(u'\n')));
        const QStringList capitals = matches({u"app"_s, u"cmake"_s, u"core"_s, u"docs"_s, u"installer"_s, u"integration"_s,
                                              u"plugins"_s, u"prototypes"_s, u"scripts"_s, u"ui"_s, u"viewport"_s},
                                             QRegularExpression(u"RAF[ _-]?3D"_s),
                                             {u"core/Serialization/LegacyData"_s, u"scripts/install-"_s});
        QVERIFY2(capitals.isEmpty(), qPrintable(capitals.join(u'\n')));
    }

    void everyControlIsStyled()
    {
        const QStringList found = matches(
            {u"ui/qml"_s},
            QRegularExpression(u"(^\\s*|: )(Button|RoundButton|ToolButton|ComboBox|CheckBox|RadioButton|Switch|TextField|TextArea|SpinBox|ScrollView|ScrollBar|Slider|Menu|MenuItem|MenuSeparator|MenuBar|TabButton|Dialog|DialogButtonBox|BusyIndicator|GroupBox|Frame) \\{"_s),
            // NumberField draws itself.
            {u"ui/qml/Controls/"_s, u"ui/qml/Components/NumberField.qml"_s});
        QVERIFY2(found.isEmpty(), qPrintable(found.join(u'\n')));
    }
};

QTEST_GUILESS_MAIN(TestBranding)
#include "tst_branding.moc"
