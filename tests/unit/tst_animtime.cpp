// Time conversion: frame rates, frames <-> seconds, rational time and SMPTE
// timecode. AE facts come from tests/fixtures/ae-measurements/results5.json.

#include "Animation/Time.h"

#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtTest/QTest>

#include <cmath>
#include <limits>

using namespace spatialae::anim;

Q_DECLARE_METATYPE(spatialae::anim::FrameRate)

class TestAnimTime : public QObject
{
    Q_OBJECT

private slots:
    void frameRateFromFps_data()
    {
        QTest::addColumn<double>("fps");
        QTest::addColumn<qint64>("numerator");
        QTest::addColumn<qint64>("denominator");
        // AE reports these rates as floats and uses the decimal value (measured).
        QTest::newRow("AE 29.97") << 29.9700012207031 << qint64(2997) << qint64(100);
        QTest::newRow("AE 23.976") << 23.9759979248047 << qint64(2997) << qint64(125);
        QTest::newRow("59.94") << 59.94 << qint64(2997) << qint64(50);
        QTest::newRow("24") << 24.0 << qint64(24) << qint64(1);
        QTest::newRow("25") << 25.0 << qint64(25) << qint64(1);
        QTest::newRow("30") << 30.0 << qint64(30) << qint64(1);
        QTest::newRow("12.5") << 12.5 << qint64(25) << qint64(2);
        QTest::newRow("0") << 0.0 << qint64(0) << qint64(1);
        QTest::newRow("negative") << -24.0 << qint64(0) << qint64(1);
        QTest::newRow("nan") << std::numeric_limits<double>::quiet_NaN() << qint64(0) << qint64(1);
    }

    void frameRateFromFps()
    {
        QFETCH(double, fps);
        QFETCH(qint64, numerator);
        QFETCH(qint64, denominator);
        const FrameRate r = FrameRate::fromFramesPerSecond(fps);
        QCOMPARE(r.numerator, numerator);
        QCOMPARE(r.denominator, denominator);
        QCOMPARE(r.isValid(), numerator > 0);
    }

    void matchesAeMeasurements()
    {
        QFile file(QString::fromUtf8(SPATIALAE_AE_FIXTURES_DIR) + QStringLiteral("/results5.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject ae = QJsonDocument::fromJson(file.readAll()).object();
        const QJsonObject ntsc = ae[QStringLiteral("ntsc")].toObject();
        const FrameRate r = FrameRate::fromFramesPerSecond(ntsc[QStringLiteral("frameRate")].toDouble());
        QVERIFY(std::abs(r.frameDuration() - ntsc[QStringLiteral("frameDuration")].toDouble()) < 1e-13);
        // Keys AE placed on frames 1 and 300 map back to those frames.
        QCOMPARE(frameAtTime(ntsc[QStringLiteral("key1")].toDouble(), r), qint64(1));
        QCOMPARE(frameAtTime(ntsc[QStringLiteral("key2")].toDouble(), r), qint64(300));
        QVERIFY(std::abs(framesToSeconds(300, r) - ntsc[QStringLiteral("key2")].toDouble()) < 1e-12);
        const QJsonObject r2398 = ae[QStringLiteral("r2398")].toObject();
        const FrameRate film = FrameRate::fromFramesPerSecond(r2398[QStringLiteral("frameRate")].toDouble());
        QVERIFY(std::abs(film.frameDuration() - r2398[QStringLiteral("frameDuration")].toDouble()) < 1e-13);
    }

    void framesRoundTrip_data()
    {
        QTest::addColumn<FrameRate>("rate");
        QTest::newRow("23.976 (AE)") << FrameRate{2997, 125};
        QTest::newRow("24") << FrameRate{24, 1};
        QTest::newRow("25") << FrameRate{25, 1};
        QTest::newRow("29.97 (AE)") << FrameRate{2997, 100};
        QTest::newRow("29.97 (1000/1001)") << FrameRate{30000, 1001};
        QTest::newRow("59.94 (AE)") << FrameRate{2997, 50};
        QTest::newRow("12.5") << FrameRate{25, 2};
    }

    // The time of every frame maps back to that frame (no drift over
    // 24 hours of NTSC frames).
    void framesRoundTrip()
    {
        QFETCH(FrameRate, rate);
        const qint64 day = static_cast<qint64>(std::ceil(86400 * rate.framesPerSecond()));
        for (qint64 f = -1000; f < day; f += (f < 100000 ? 1 : 997)) {
            const double t = framesToSeconds(static_cast<double>(f), rate);
            QCOMPARE(frameAtTime(t, rate), f);
            QCOMPARE(snapToFrame(t + 0.3 * rate.frameDuration(), rate), t);
            QCOMPARE(RationalTime::forFrame(f, rate).seconds(), t);
        }
        // Inside a frame the floor is taken.
        QCOMPARE(frameAtTime(framesToSeconds(10.6, rate), rate), qint64(10));
    }

    void rationalTime()
    {
        const RationalTime t = RationalTime::forFrame(300, {2997, 100});
        QCOMPARE(t.value, qint64(30000));
        QCOMPARE(t.scale, qint64(2997));
        QCOMPARE(RationalTime::fromSeconds(t.seconds(), t.scale), t);
        // A different scale gives the nearest representable time.
        QCOMPARE(RationalTime::fromSeconds(1.0 / 3.0, 1000), (RationalTime{333, 1000}));
        QVERIFY(!RationalTime::fromSeconds(1.0, 0).isValid());
        QVERIFY(std::isnan(RationalTime{1, 0}.seconds()));
    }

    void timecode_data()
    {
        QTest::addColumn<FrameRate>("rate");
        QTest::addColumn<bool>("drop");
        QTest::addColumn<qint64>("frame");
        QTest::addColumn<QString>("text");
        const FrameRate ntsc{2997, 100}; // as After Effects defines 29.97
        QTest::newRow("30 zero") << FrameRate{30, 1} << false << qint64(0) << QStringLiteral("00:00:00:00");
        QTest::newRow("30 1 min") << FrameRate{30, 1} << false << qint64(1800) << QStringLiteral("00:01:00:00");
        QTest::newRow("25 1 h") << FrameRate{25, 1} << false << qint64(90000) << QStringLiteral("01:00:00:00");
        QTest::newRow("23.976 nd") << FrameRate{2997, 125} << false << qint64(1441) << QStringLiteral("00:01:00:01");
        QTest::newRow("29.97 nd") << ntsc << false << qint64(1800) << QStringLiteral("00:01:00:00");
        // SMPTE drop-frame: labels ;00 and ;01 skipped each minute but every tenth.
        QTest::newRow("29.97 df 1799") << ntsc << true << qint64(1799) << QStringLiteral("00:00:59;29");
        QTest::newRow("29.97 df 1800") << ntsc << true << qint64(1800) << QStringLiteral("00:01:00;02");
        QTest::newRow("29.97 df 10 min") << ntsc << true << qint64(17982) << QStringLiteral("00:10:00;00");
        QTest::newRow("29.97 df 1 h") << ntsc << true << qint64(107892) << QStringLiteral("01:00:00;00");
        QTest::newRow("59.94 df 1 min") << FrameRate{2997, 50} << true << qint64(3600)
                                        << QStringLiteral("00:01:00;04");
        QTest::newRow("negative") << FrameRate{25, 1} << false << qint64(-26) << QStringLiteral("-00:00:01:01");
    }

    void timecode()
    {
        QFETCH(FrameRate, rate);
        QFETCH(bool, drop);
        QFETCH(qint64, frame);
        QFETCH(QString, text);
        QCOMPARE(formatTimecode(frame, rate, drop), text);
        QCOMPARE(parseTimecode(text, rate, drop), std::optional<qint64>(frame));
    }

    void dropFrameRoundTrip()
    {
        for (const FrameRate rate : {FrameRate{2997, 100}, FrameRate{2997, 50}, FrameRate{30000, 1001}}) {
            for (qint64 f = 0; f < 120000; ++f) { // over an hour
                const QString tc = formatTimecode(f, rate, true);
                const std::optional<qint64> back = parseTimecode(tc, rate, true);
                QVERIFY2(back && *back == f, qPrintable(tc));
            }
        }
    }

    void invalidTimecode()
    {
        const FrameRate ntsc{2997, 100};
        QVERIFY(!parseTimecode(u"00:01:00;00", ntsc, true)); // skipped label
        QVERIFY(!parseTimecode(u"00:01:00;01", ntsc, true));
        QVERIFY(parseTimecode(u"00:10:00;00", ntsc, true)); // tenth minute keeps it
        QVERIFY(!parseTimecode(u"00:00:60:00", FrameRate{25, 1}, false));
        QVERIFY(!parseTimecode(u"00:00:00:25", FrameRate{25, 1}, false));
        QVERIFY(!parseTimecode(u"garbage", FrameRate{25, 1}, false));
        QVERIFY(!parseTimecode(u"00:00:+1:00", FrameRate{25, 1}, false));
        QVERIFY(!parseTimecode(u"00:00:00", FrameRate{25, 1}, false));
        QVERIFY(formatTimecode(0, FrameRate{25, 1}, true).isEmpty()); // no drop-frame at 25
        QVERIFY(formatTimecode(0, FrameRate{0, 1}, false).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestAnimTime)
#include "tst_animtime.moc"
