// DECISIONS C56 RF1 (#327): `omaseed files`: the word and its options, its JSON (each torrent's
// content path, files, sharers and what no torrent owns in its folders; --under's folder) and
// its lines in a terminal.

#include "core/AgentFiles.hpp"
#include "core/AgentText.hpp"
#include "core/AgentWords.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>
#include <QTimeZone>

namespace Answers = omaseed::core::AgentAnswers;
namespace Words = omaseed::core::AgentWords;
namespace Text = omaseed::core::AgentText;
using omaseed::core::FileOwnership;
using Kind = Words::Request::Kind;

namespace {

Answers::FilesInput base()
{
    Answers::FilesInput input;
    input.at = QDateTime(QDate(2026, 12, 2), QTime(10, 0), QTimeZone::UTC);
    input.omaseed = QStringLiteral("0.21.0");
    input.server.id = QStringLiteral("{0b9e}");
    input.server.name = QStringLiteral("home");
    input.server.engine = QStringLiteral("qbittorrent");
    input.server.reachable = true;
    input.server.connection = QStringLiteral("connected");
    return input;
}

Answers::FilesInput twoTorrents()
{
    Answers::FilesInput input = base();
    Answers::FilesTorrent film;
    film.hash = QStringLiteral("aaaa1111aaaa1111");
    film.name = QStringLiteral("Film.2020.mkv");
    film.contentPath = QStringLiteral("/mnt/big/Film (2020)/film.mkv");
    film.files = {{QStringLiteral("/mnt/big/Film (2020)/film.mkv"), 300, 300}};
    film.sharesWith = {{QStringLiteral("bbbb2222bbbb2222"), QStringLiteral("Film 2020 other")},
                       {QString(), QStringLiteral("a torrent on attic"), QStringLiteral("attic")}};
    film.notOwned.notOwned = {{QStringLiteral("/mnt/big/Film (2020)/film.en.srt"), 3, 0}};
    Answers::FilesTorrent far;
    far.hash = QStringLiteral("cccc3333cccc3333");
    far.name = QStringLiteral("Far");
    far.contentPath = QStringLiteral("/downloads/Far");
    far.files = {{QStringLiteral("/downloads/Far/a"), 10, 4}};
    far.notOwned.seen = false;
    far.unsure = QStringLiteral("attic may use these files too.");
    input.torrents = {film, far};
    return input;
}

} // namespace

class TestAgentFiles : public QObject
{
    Q_OBJECT

private slots:
    void theWord();
    void options();
    void jsonForTorrents();
    void jsonUnder();
    void linesForTorrents();
    void linesUnder();
};

void TestAgentFiles::theWord()
{
    QVERIFY(Words::isWord(QStringLiteral("files")));
    QCOMPARE(Words::method(QStringLiteral("files")), QStringLiteral("Files"));
    const Words::Request request = Words::parse(
        {QStringLiteral("files"), QStringLiteral("3F9A1C0E"), QStringLiteral("--json")}, {});
    QCOMPARE(request.kind, Kind::Call);
    QVERIFY(request.json);
    QCOMPARE(request.options.value(QStringLiteral("torrents")).toArray(),
             QJsonArray({QStringLiteral("3f9a1c0e")}));
    const Words::Request under = Words::parse({QStringLiteral("files"),
                                               QStringLiteral("--under=/mnt/big"),
                                               QStringLiteral("--server"),
                                               QStringLiteral("home")},
                                              {});
    QCOMPARE(under.kind, Kind::Call);
    QCOMPARE(under.options.value(QStringLiteral("under")).toString(), QStringLiteral("/mnt/big"));
    QCOMPARE(under.options.value(QStringLiteral("server")).toString(), QStringLiteral("home"));
    QVERIFY(!under.options.contains(QStringLiteral("torrents")));

    // Torrents or --under, one of them; nothing else.
    for (const QStringList &bad :
         {QStringList{},
          QStringList{QStringLiteral("3f9a1c0e"), QStringLiteral("--under"), QStringLiteral("/x")},
          QStringList{QStringLiteral("--under")},
          QStringList{QStringLiteral("3f9a1c0e"), QStringLiteral("--top"), QStringLiteral("3")}}) {
        const Words::Request refused = Words::parse(QStringList{QStringLiteral("files")} + bad, {});
        QVERIFY2(refused.kind == Kind::Usage, qPrintable(bad.join(u' ')));
    }
    QCOMPARE(Words::parse({QStringLiteral("files"), QStringLiteral("--help")}, {}).kind,
             Kind::Page);
    QVERIFY(Words::wordPage(QStringLiteral("files"))
                .startsWith(QLatin1String("Usage: omaseed files <hash...>")));
    QVERIFY(Words::helpPage(QStringLiteral("x\nOptions:\n")).contains(QLatin1String("  files ")));
}

void TestAgentFiles::options()
{
    const Answers::ParsedOptions given = Answers::parseOptions(
        QStringLiteral("files"), QStringLiteral(R"({"torrents":["AB12CD34"],"server":"home"})"));
    QVERIFY(given.usage.isEmpty());
    QCOMPARE(given.options.torrents, QStringList({QStringLiteral("ab12cd34")}));
    QCOMPARE(Answers::parseOptions(QStringLiteral("files"), QStringLiteral(R"({"under":"/x"})"))
                 .options.under,
             QStringLiteral("/x"));
    for (const char *bad : {R"({"torrents":[]})",
                            R"({"torrents":"ab12cd34"})",
                            R"({"torrents":[3]})",
                            R"({"under":5})",
                            R"({"under":""})",
                            R"({"lines":3})"})
        QVERIFY2(!Answers::parseOptions(QStringLiteral("files"), QString::fromLatin1(bad))
                      .usage.isEmpty(),
                 bad);
    // Space doesn't take files' keys.
    QVERIFY(!Answers::parseOptions(QStringLiteral("space"), QStringLiteral(R"({"under":"/x"})"))
                 .usage.isEmpty());
}

void TestAgentFiles::jsonForTorrents()
{
    const QByteArray raw = Answers::files(twoTorrents());
    QVERIFY2(raw.startsWith(R"({"v":1,"command":"files","at":"2026-12-02T10:00:00Z","omaseed":)"),
             raw.constData());
    const QJsonObject answer = QJsonDocument::fromJson(raw).object();
    QVERIFY(answer.value(QStringLiteral("under")).isNull());
    const QJsonArray torrents = answer.value(QStringLiteral("torrents")).toArray();
    QCOMPARE(torrents.size(), 2);
    const QJsonObject film = torrents.at(0).toObject();
    QCOMPARE(film.value(QStringLiteral("contentPath")).toString(),
             QStringLiteral("/mnt/big/Film (2020)/film.mkv"));
    const QJsonObject file = film.value(QStringLiteral("files")).toArray().at(0).toObject();
    QCOMPARE(file.value(QStringLiteral("path")).toString(),
             QStringLiteral("/mnt/big/Film (2020)/film.mkv"));
    QCOMPARE(file.value(QStringLiteral("size")).toInteger(), 300);
    QCOMPARE(file.value(QStringLiteral("done")).toInteger(), 300);
    const QJsonObject sharer = film.value(QStringLiteral("sharesWith")).toArray().at(0).toObject();
    QCOMPARE(sharer.value(QStringLiteral("hash")).toString(), QStringLiteral("bbbb2222bbbb2222"));
    QCOMPARE(sharer.value(QStringLiteral("name")).toString(), QStringLiteral("Film 2020 other"));
    // C85 RC1: one on another saved server has its server, no hash.
    QCOMPARE(film.value(QStringLiteral("sharesWith")).toArray().at(1).toObject(),
             (QJsonObject{{QStringLiteral("name"), QStringLiteral("a torrent on attic")},
                          {QStringLiteral("server"), QStringLiteral("attic")}}));
    QVERIFY(film.value(QStringLiteral("seen")).toBool());
    QVERIFY(!film.value(QStringLiteral("capped")).toBool());
    const QJsonObject foreign = film.value(QStringLiteral("notOwned")).toArray().at(0).toObject();
    QCOMPARE(foreign.value(QStringLiteral("path")).toString(),
             QStringLiteral("/mnt/big/Film (2020)/film.en.srt"));
    QCOMPARE(foreign.value(QStringLiteral("size")).toInteger(), 3);
    QVERIFY(!foreign.contains(QStringLiteral("done")));
    const QJsonObject far = torrents.at(1).toObject();
    QVERIFY(!far.value(QStringLiteral("seen")).toBool());
    QVERIFY(far.value(QStringLiteral("notOwned")).toArray().isEmpty());
    QVERIFY(far.value(QStringLiteral("sharesWith")).toArray().isEmpty());
}

void TestAgentFiles::jsonUnder()
{
    Answers::FilesInput input = base();
    input.under = QStringLiteral("/mnt/big");
    input.underWalk.capped = true;
    input.underWalk.notOwned = {{QStringLiteral("/mnt/big/notes.txt"), 12, 0}};
    const QJsonObject answer = QJsonDocument::fromJson(Answers::files(input)).object();
    QCOMPARE(answer.value(QStringLiteral("under")).toString(), QStringLiteral("/mnt/big"));
    QVERIFY(answer.value(QStringLiteral("seen")).toBool());
    QVERIFY(answer.value(QStringLiteral("capped")).toBool());
    QCOMPARE(answer.value(QStringLiteral("notOwned")).toArray().size(), 1);
    QVERIFY(!answer.contains(QStringLiteral("torrents")));
}

void TestAgentFiles::linesForTorrents()
{
    const QJsonObject answer = QJsonDocument::fromJson(Answers::files(twoTorrents())).object();
    const QString text = Text::lines(answer, Text::TextStyle{});
    QVERIFY2(text.startsWith(QLatin1String("Film.2020.mkv (aaaa1111)\n"
                                           "  /mnt/big/Film (2020)/film.mkv\n"
                                           "  1 file, 300 B\n")),
             qPrintable(text));
    const QString flat = text.simplified();
    QVERIFY2(flat.contains(QLatin1String("shares its files with Film 2020 other (bbbb2222), a "
                                         "torrent on attic no torrent owns")),
             qPrintable(text));
    QVERIFY2(text.contains(QLatin1String("  attic may use these files too.\n")), qPrintable(text));
    QVERIFY2(text.contains(QLatin1String("no torrent owns 1 file in its folders, 3 B:\n")),
             qPrintable(text));
    QVERIFY(text.contains(QLatin1String("/mnt/big/Film (2020)/film.en.srt")));
    QVERIFY2(text.contains(QLatin1String("Far (cccc3333)\n  /downloads/Far\n  1 file, 10 B, 4 B "
                                         "done\n")),
             qPrintable(text));
    QVERIFY(text.contains(QLatin1String("omaseed can't see the server's disks from here")));
}

void TestAgentFiles::linesUnder()
{
    Answers::FilesInput input = base();
    input.under = QStringLiteral("/mnt/big");
    QString text =
        Text::lines(QJsonDocument::fromJson(Answers::files(input)).object(), Text::TextStyle{});
    QCOMPARE(text, QStringLiteral("/mnt/big\n  every file here is a torrent's\n"));
    input.underWalk.notOwned = {{QStringLiteral("/mnt/big/notes.txt"), 12, 0}};
    input.underWalk.capped = true;
    text = Text::lines(QJsonDocument::fromJson(Answers::files(input)).object(), Text::TextStyle{});
    QVERIFY2(text.contains(QLatin1String("no torrent owns 1 file here, 12 B:\n"
                                         "    12 B  /mnt/big/notes.txt\n")),
             qPrintable(text));
    QVERIFY(text.contains(QLatin1String("there may be more")));
}

QTEST_GUILESS_MAIN(TestAgentFiles)
#include "tst_agentfiles.moc"
