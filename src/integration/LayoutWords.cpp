#include "integration/LayoutWords.hpp"

#include "core/AgentAnswers.hpp"
#include "core/AgentWords.hpp"
#include "core/LayoutFile.hpp"
#include "core/LayoutReader.hpp"
#include "core/StateFile.hpp"
#include "core/UserLayouts.hpp"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>

#include <algorithm>

namespace omaseed::integration::LayoutWords {

namespace {

namespace AgentWords = core::AgentWords;
using core::Layout;
using core::LayoutFile;
using core::LayoutReader;
using core::LayoutWrite;
using core::UserLayouts;
using Fields = QList<std::pair<QString, QJsonValue>>;

QString shortPath(const QString &path, const QString &home)
{
    if (!home.isEmpty() && (path == home || path.startsWith(home + QLatin1Char('/'))))
        return QLatin1Char('~') + path.mid(home.size());
    return path;
}

QJsonValue orNull(const QString &text)
{
    return text.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(text);
}

/// The words a reason says (C49 LY4 a's reasons, as the Layout row says them).
QString reasonWords(const QString &reason)
{
    if (reason == QLatin1String("unparseable"))
        return QStringLiteral("its layout.json doesn't parse");
    if (reason == QLatin1String("no version"))
        return QStringLiteral("it has no version");
    if (reason == QLatin1String("newer"))
        return QStringLiteral("its version is newer than this omaseed");
    if (reason == QLatin1String("missing"))
        return QStringLiteral("its folder has no layout.json");
    return reason;
}

QJsonObject listed(const QString &name, const QString &path, const Layout &layout)
{
    const bool builtIn = path.isEmpty();
    const QJsonValue from =
        layout.clonedFrom.layout.isEmpty()
            ? QJsonValue(QJsonValue::Null)
            : QJsonValue(QJsonObject{{QStringLiteral("layout"), layout.clonedFrom.layout},
                                     {QStringLiteral("version"), layout.clonedFrom.version}});
    return {{QStringLiteral("name"), name},
            {QStringLiteral("builtIn"), builtIn},
            {QStringLiteral("path"), builtIn ? QJsonValue(QJsonValue::Null) : QJsonValue(path)},
            {QStringLiteral("reads"), layout.drawn()},
            {QStringLiteral("reason"), orNull(layout.reason)},
            {QStringLiteral("version"), layout.version},
            {QStringLiteral("description"), orNull(layout.description)},
            {QStringLiteral("clonedFrom"), from},
            {QStringLiteral("dropped"), static_cast<int>(layout.drops.size())}};
}

QString listLines(const QJsonObject &answer, const QString &home)
{
    const QJsonArray layouts = answer.value(QLatin1String("layouts")).toArray();
    const QString choice = answer.value(QLatin1String("choice")).toString();
    qsizetype width = 0;
    for (const QJsonValue &layout : layouts)
        width = std::max(width, layout.toObject().value(QLatin1String("name")).toString().size());
    QString out;
    for (const QJsonValue &value : layouts) {
        const QJsonObject layout = value.toObject();
        const QString name = layout.value(QLatin1String("name")).toString();
        QStringList columns{name.leftJustified(width)};
        columns << (layout.value(QLatin1String("builtIn")).toBool()
                        ? QStringLiteral("built in")
                        : shortPath(layout.value(QLatin1String("path")).toString(), home));
        if (!layout.value(QLatin1String("reads")).toBool()) {
            columns << QStringLiteral("doesn't read: ") +
                           reasonWords(layout.value(QLatin1String("reason")).toString());
        } else {
            const QString description = layout.value(QLatin1String("description")).toString();
            if (!description.isEmpty())
                columns << description;
            if (const int dropped = layout.value(QLatin1String("dropped")).toInt(); dropped > 0)
                columns << QStringLiteral("%1 dropped").arg(dropped);
        }
        out += (name == choice ? QStringLiteral("* ") : QStringLiteral("  ")) +
               columns.join(QStringLiteral("   ")).trimmed() + QLatin1Char('\n');
    }
    const QJsonValue pinned = answer.value(QLatin1String("pinned"));
    if (pinned.isString())
        out += QStringLiteral("OMASEED_LAYOUT=%1 arranges the window whatever is chosen.\n")
                   .arg(pinned.toString());
    return out;
}

QString useLines(const QJsonObject &answer)
{
    const QJsonObject layout = answer.value(QLatin1String("layout")).toObject();
    const QString name = layout.value(QLatin1String("name")).toString();
    QString out = answer.value(QLatin1String("live")).toBool()
                      ? QStringLiteral("%1 arranges the open window, and is kept.").arg(name)
                      : QStringLiteral("%1 is saved: omaseed is arranged by it when it next "
                                       "starts.")
                            .arg(name);
    if (const int dropped = layout.value(QLatin1String("dropped")).toInt(); dropped > 0)
        out += (dropped == 1 ? QStringLiteral(" 1 key is left at omarchy's")
                             : QStringLiteral(" %1 keys are left at omarchy's").arg(dropped)) +
               QStringLiteral(": omaseed check --layout %1 names them.").arg(name);
    return out + QLatin1Char('\n');
}

/// A dropped value as one short piece of text: a string as it is, anything else as JSON.
QString scalar(const QJsonValue &value)
{
    if (value.isString())
        return value.toString();
    const QByteArray array = QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(array.mid(1, array.size() - 2));
}

QString checkLines(const QJsonObject &answer, const QString &home)
{
    const QString name = answer.value(QLatin1String("layout")).toString();
    const bool drawn = answer.value(QLatin1String("drawn")).toBool();
    QStringList head{name};
    head << (drawn ? QStringLiteral("drawn")
                   : QStringLiteral("drawn as omarchy: %1")
                         .arg(answer.value(QLatin1String("why")).toString()));
    head << QStringLiteral("skin %1").arg(answer.value(QLatin1String("skin")).toString());
    head << answer.value(QLatin1String("display")).toString();
    QString out = head.join(QStringLiteral(" · ")) + QLatin1Char('\n');
    for (const QJsonValue &value : answer.value(QLatin1String("dropped")).toArray()) {
        const QJsonObject drop = value.toObject();
        const QJsonValue dropped = drop.value(QLatin1String("value"));
        out +=
            QStringLiteral("  dropped %1%2: %3\n")
                .arg(drop.value(QLatin1String("key")).toString(),
                     dropped.isNull() || dropped.isUndefined() ? QString()
                                                               : QLatin1Char(' ') + scalar(dropped),
                     drop.value(QLatin1String("why")).toString());
    }
    out += QStringLiteral("  %1\n").arg(
        shortPath(answer.value(QLatin1String("picture")).toString(), home));
    return out;
}

QString codeOf(LayoutWrite::Status status)
{
    switch (status) {
    case LayoutWrite::Status::BadName:
        return QStringLiteral("bad-name");
    case LayoutWrite::Status::Exists:
        return QStringLiteral("layout-exists");
    case LayoutWrite::Status::Unreadable:
        return QStringLiteral("unreadable");
    case LayoutWrite::Status::Written:
        return QString();
    case LayoutWrite::Status::BadValue:
    case LayoutWrite::Status::NotWritten:
        break;
    }
    return QStringLiteral("not-written");
}

} // namespace

Pick pick(const QString &layoutsDir, const QString &name)
{
    Pick picked;
    if (UserLayouts::builtInNames().contains(name)) {
        picked.layout = LayoutReader::omarchy();
        picked.layout.name = name;
        return picked;
    }
    if (const QString problem = UserLayouts::nameProblem(name); !problem.isEmpty()) {
        picked.code = QStringLiteral("bad-name");
        picked.message = QStringLiteral("%1 can't be a layout's name: %2.").arg(name, problem);
        return picked;
    }
    const QString path = layoutsDir + QLatin1Char('/') + name;
    if (layoutsDir.isEmpty() || !QFileInfo(path).isDir()) {
        picked.code = QStringLiteral("unknown-layout");
        picked.message =
            QStringLiteral("No layout called %1. omaseed layout list lists them.").arg(name);
        return picked;
    }
    picked.path = path;
    picked.layout = LayoutReader::resolved(UserLayouts::readFolder(path, name));
    picked.layout.name = name;
    if (!picked.layout.drawn()) {
        picked.code = QStringLiteral("unreadable");
        picked.message = QStringLiteral("%1 doesn't read (%2): omaseed check --layout %1 says why.")
                             .arg(name, reasonWords(picked.layout.reason));
    }
    return picked;
}

QString savedChoice()
{
    const QString choice = core::StateFile::readSection(QStringLiteral("appearance"))
                               .value(QStringLiteral("layout"))
                               .toString()
                               .trimmed();
    return choice.isEmpty() ? QStringLiteral("omarchy") : choice;
}

QByteArray list(const QString &layoutsDir,
                const QString &choice,
                const QString &pinned,
                const QDateTime &at,
                const QString &omaseed)
{
    QJsonArray layouts;
    for (const QString &name : UserLayouts::builtInNames())
        layouts << listed(name, QString(), LayoutReader::omarchy());
    if (!layoutsDir.isEmpty()) {
        const UserLayouts folder(layoutsDir);
        for (const core::UserLayout &layout : folder.list())
            layouts << listed(layout.name, layout.path, layout.layout);
    }
    Fields fields = core::AgentAnswers::envelope(QStringLiteral("layout list"), at, omaseed);
    fields << std::pair{QStringLiteral("choice"), QJsonValue(choice)}
           << std::pair{QStringLiteral("pinned"), orNull(pinned)}
           << std::pair{QStringLiteral("layouts"), QJsonValue(layouts)};
    return AgentWords::orderedJson(fields);
}

Outcome clone(const QString &layoutsDir,
              const QString &from,
              const QString &name,
              const QDateTime &at,
              const QString &omaseed)
{
    Outcome outcome;
    const Pick source = pick(layoutsDir, from);
    if (!source.code.isEmpty()) {
        outcome.code = source.code;
        outcome.message = source.message;
        return outcome;
    }
    if (const QString problem = UserLayouts::nameProblem(name); !problem.isEmpty()) {
        outcome.code = QStringLiteral("bad-name");
        outcome.message = QStringLiteral("%1 can't be a layout's name: %2.").arg(name, problem);
        return outcome;
    }
    // Never over what is there, nor beside a name that differs only in case (as C37 U3).
    const QDir dir(layoutsDir);
    QString taken;
    if (QFileInfo::exists(dir.filePath(name)))
        taken = dir.filePath(name);
    for (const QString &entry :
         dir.entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
        if (taken.isEmpty() && entry.compare(name, Qt::CaseInsensitive) == 0)
            taken = dir.filePath(entry);
    if (!taken.isEmpty()) {
        outcome.code = QStringLiteral("layout-exists");
        outcome.message = QStringLiteral("There's already a layout called %1, in %2. Pick "
                                         "another name, or remove that folder first.")
                              .arg(name, taken);
        return outcome;
    }

    const LayoutWrite write = LayoutFile::clone(layoutsDir, source.layout, name);
    if (!write.ok()) {
        outcome.code = codeOf(write.status);
        outcome.message = QStringLiteral("%1 can't be written: %2.").arg(write.path, write.why);
        return outcome;
    }
    Fields fields = core::AgentAnswers::envelope(QStringLiteral("layout clone"), at, omaseed);
    fields << std::pair{QStringLiteral("layout"), QJsonValue(name)}
           << std::pair{QStringLiteral("path"), QJsonValue(write.path)}
           << std::pair{QStringLiteral("from"), QJsonValue(from)};
    outcome.json = AgentWords::orderedJson(fields);
    return outcome;
}

QByteArray use(const QString &name,
               const Layout &layout,
               bool live,
               const QDateTime &at,
               const QString &omaseed)
{
    Fields fields = core::AgentAnswers::envelope(QStringLiteral("layout use"), at, omaseed);
    fields << std::pair{QStringLiteral("layout"),
                        QJsonValue(QJsonObject{
                            {QStringLiteral("name"), name},
                            {QStringLiteral("drawn"), layout.drawn()},
                            {QStringLiteral("reason"), orNull(layout.reason)},
                            {QStringLiteral("dropped"), static_cast<int>(layout.drops.size())}})}
           << std::pair{QStringLiteral("live"), QJsonValue(live)};
    return AgentWords::orderedJson(fields);
}

Outcome saveChoice(const QString &name)
{
    Outcome outcome;
    std::optional<QJsonObject> state = core::StateFile::readStrict();
    if (!state) {
        outcome.code = QStringLiteral("not-written");
        outcome.message = QStringLiteral(
            "state.json doesn't parse, so the choice isn't saved: omaseed would write over it. "
            "Open omaseed and pick the layout in Settings.");
        return outcome;
    }
    QJsonObject appearance = state->value(QStringLiteral("appearance")).toObject();
    appearance.insert(QStringLiteral("layout"), name);
    state->insert(QStringLiteral("appearance"), appearance);
    if (!core::StateFile::write(*state)) {
        outcome.code = QStringLiteral("not-written");
        outcome.message = QStringLiteral("%1 can't be written, so the choice isn't saved.")
                              .arg(core::StateFile::path());
    }
    return outcome;
}

QByteArray check(const CheckFacts &facts, const QDateTime &at, const QString &omaseed)
{
    QJsonArray dropped;
    for (const core::LayoutDrop &drop : facts.layout.drops)
        dropped.append(QJsonObject{{QStringLiteral("key"), drop.key},
                                   {QStringLiteral("value"), drop.value},
                                   {QStringLiteral("why"), drop.why}});
    Fields fields = core::AgentAnswers::envelope(QStringLiteral("check --layout"), at, omaseed);
    fields << std::pair{QStringLiteral("layout"), QJsonValue(facts.name)}
           << std::pair{QStringLiteral("version"), QJsonValue(facts.layout.version)}
           << std::pair{QStringLiteral("drawn"), QJsonValue(facts.layout.drawn())};
    if (!facts.layout.drawn())
        fields << std::pair{QStringLiteral("why"), QJsonValue(reasonWords(facts.layout.reason))};
    fields << std::pair{QStringLiteral("dropped"), QJsonValue(dropped)}
           << std::pair{QStringLiteral("skin"), QJsonValue(facts.skin)}
           << std::pair{QStringLiteral("display"), QJsonValue(facts.display)}
           << std::pair{QStringLiteral("picture"), QJsonValue(facts.picture)};
    return AgentWords::orderedJson(fields);
}

QString lines(const QJsonObject &answer, const QString &home)
{
    const QString command = answer.value(QLatin1String("command")).toString();
    if (command == QLatin1String("layout list"))
        return listLines(answer, home);
    if (command == QLatin1String("layout clone")) {
        const QString name = answer.value(QLatin1String("layout")).toString();
        return QStringLiteral("%1: a copy of %2 in %3. omaseed check --layout %1 draws it.\n")
            .arg(name,
                 answer.value(QLatin1String("from")).toString(),
                 shortPath(answer.value(QLatin1String("path")).toString(), home));
    }
    if (command == QLatin1String("layout use"))
        return useLines(answer);
    if (command == QLatin1String("check --layout"))
        return checkLines(answer, home);
    return QString();
}

} // namespace omaseed::integration::LayoutWords
