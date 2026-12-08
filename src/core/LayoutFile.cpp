#include "core/LayoutFile.hpp"

#include "core/LayoutReader.hpp"
#include "core/UserLayouts.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>

#include <algorithm>

namespace omaseed::core {

namespace {

// ---- writing values (docs/66 §2's look) ---------------------------------------------------

/// The members of every object in the order docs/66 §2 writes them; any other key after,
/// sorted (a column's width, by its name).
const QStringList &keyOrder()
{
    static const QStringList order{
        QStringLiteral("$schema"),     QStringLiteral("layout"),      QStringLiteral("version"),
        QStringLiteral("cloned_from"), QStringLiteral("description"), QStringLiteral("library"),
        QStringLiteral("rows"),        QStringLiteral("table"),       QStringLiteral("rail"),
        QStringLiteral("details"),     QStringLiteral("console"),     QStringLiteral("statusLine"),
        QStringLiteral("speeds"),      QStringLiteral("addWindow"),   QStringLiteral("display"),
        QStringLiteral("placement"),   QStringLiteral("columns"),     QStringLiteral("order"),
        QStringLiteral("hidden"),      QStringLiteral("widths"),      QStringLiteral("width"),
        QStringLiteral("height")};
    return order;
}

QStringList orderedKeys(const QJsonObject &object)
{
    QStringList keys = object.keys(); // sorted
    std::stable_sort(keys.begin(), keys.end(), [](const QString &a, const QString &b) {
        const auto rank = [](const QString &key) {
            const qsizetype at = keyOrder().indexOf(key);
            return at < 0 ? keyOrder().size() : at;
        };
        return rank(a) < rank(b);
    });
    return keys;
}

bool isScalar(const QJsonValue &value)
{
    return !value.isArray() && !value.isObject();
}

QString scalarText(const QJsonValue &value)
{
    const QByteArray array = QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(array.mid(1, array.size() - 2));
}

QString quoted(const QString &key)
{
    return scalarText(QJsonValue(key));
}

/// `value` as a file says it, its continuation lines at `indent` spaces: a list of names or a
/// short object of scalars on one line, anything else one member a line, two spaces deeper.
QString pretty(const QJsonValue &value, int indent)
{
    if (isScalar(value))
        return scalarText(value);
    const QString inner(indent + 2, QLatin1Char(' '));
    const QString outer(indent, QLatin1Char(' '));
    if (value.isArray()) {
        const QJsonArray array = value.toArray();
        if (array.isEmpty())
            return QStringLiteral("[]");
        QStringList items;
        const bool flat = std::all_of(
            array.begin(), array.end(), [](const QJsonValue &item) { return isScalar(item); });
        for (const QJsonValue &item : array)
            items << pretty(item, indent + 2);
        if (flat)
            return QLatin1Char('[') + items.join(QStringLiteral(", ")) + QLatin1Char(']');
        return QStringLiteral("[\n") + inner + items.join(QStringLiteral(",\n") + inner) +
               QLatin1Char('\n') + outer + QLatin1Char(']');
    }
    const QJsonObject object = value.toObject();
    if (object.isEmpty())
        return QStringLiteral("{}");
    QStringList members;
    bool flat = true;
    for (const QString &key : orderedKeys(object)) {
        const QJsonValue member = object.value(key);
        flat = flat && !pretty(member, 0).contains(QLatin1Char('\n'));
        members << quoted(key) + QStringLiteral(": ") + pretty(object.value(key), indent + 2);
    }
    const QString line =
        QStringLiteral("{ ") + members.join(QStringLiteral(", ")) + QStringLiteral(" }");
    if (flat && line.size() <= 60)
        return line;
    return QStringLiteral("{\n") + inner + members.join(QStringLiteral(",\n") + inner) +
           QLatin1Char('\n') + outer + QLatin1Char('}');
}

// ---- reading a file's own text (it already parsed) ----------------------------------------

struct Member
{
    QString key;
    qsizetype keyBegin = 0;
    qsizetype valueBegin = 0;
    qsizetype valueEnd = 0;
};

struct Object
{
    qsizetype open = 0;
    qsizetype close = 0;
    QList<Member> members;
};

qsizetype skipSpace(const QString &text, qsizetype at)
{
    while (at < text.size() && text.at(at).isSpace())
        ++at;
    return at;
}

/// From the opening quote to just past the closing one.
qsizetype skipString(const QString &text, qsizetype at)
{
    for (++at; at < text.size(); ++at) {
        if (text.at(at) == QLatin1Char('\\'))
            ++at;
        else if (text.at(at) == QLatin1Char('"'))
            return at + 1;
    }
    return at;
}

/// Just past the value that starts at `at`.
qsizetype skipValue(const QString &text, qsizetype at)
{
    const QChar first = text.at(at);
    if (first == QLatin1Char('"'))
        return skipString(text, at);
    if (first == QLatin1Char('{') || first == QLatin1Char('[')) {
        int depth = 0;
        while (at < text.size()) {
            const QChar c = text.at(at);
            if (c == QLatin1Char('"')) {
                at = skipString(text, at);
                continue;
            }
            if (c == QLatin1Char('{') || c == QLatin1Char('['))
                ++depth;
            else if ((c == QLatin1Char('}') || c == QLatin1Char(']')) && --depth == 0)
                return at + 1;
            ++at;
        }
        return at;
    }
    while (at < text.size() && !text.at(at).isSpace() && text.at(at) != QLatin1Char(',') &&
           text.at(at) != QLatin1Char('}') && text.at(at) != QLatin1Char(']'))
        ++at;
    return at;
}

QString keyOf(const QString &text, qsizetype begin, qsizetype end)
{
    const QByteArray array = '[' + text.mid(begin, end - begin).toUtf8() + ']';
    return QJsonDocument::fromJson(array).array().at(0).toString();
}

Object readObject(const QString &text, qsizetype open)
{
    Object object;
    object.open = open;
    qsizetype at = skipSpace(text, open + 1);
    while (at < text.size() && text.at(at) == QLatin1Char('"')) {
        Member member;
        member.keyBegin = at;
        const qsizetype keyEnd = skipString(text, at);
        member.key = keyOf(text, at, keyEnd);
        at = skipSpace(text, keyEnd) + 1; // past the ':'
        member.valueBegin = skipSpace(text, at);
        member.valueEnd = skipValue(text, member.valueBegin);
        object.members << member;
        at = skipSpace(text, member.valueEnd);
        if (at < text.size() && text.at(at) == QLatin1Char(','))
            at = skipSpace(text, at + 1);
    }
    object.close = at; // the '}'
    return object;
}

/// The whitespace that opens the line `at` is on.
QString lineIndent(const QString &text, qsizetype at)
{
    const qsizetype start = text.lastIndexOf(QLatin1Char('\n'), at - 1) + 1;
    qsizetype end = start;
    while (end < text.size() &&
           (text.at(end) == QLatin1Char(' ') || text.at(end) == QLatin1Char('\t')))
        ++end;
    return text.mid(start, end - start);
}

/// `name: value` added at the end of `object`, in the object's own style: one member a line
/// when its members are on their own lines, else on the line.
void insertMember(
    QString &text, const Object &object, const QString &name, const QJsonValue &value, bool root)
{
    if (!object.members.isEmpty()) {
        const Member &first = object.members.constFirst();
        const Member &last = object.members.constLast();
        const bool ownLines =
            text.mid(object.open, first.keyBegin - object.open).contains(QLatin1Char('\n'));
        const QString indent =
            ownLines ? lineIndent(text, first.keyBegin) : lineIndent(text, object.open);
        const QString member = quoted(name) + QStringLiteral(": ") +
                               pretty(value, int(indent.size()) + (ownLines ? 0 : 2));
        text.insert(last.valueEnd,
                    ownLines ? QStringLiteral(",\n") + indent + member
                             : QStringLiteral(", ") + member);
        return;
    }
    const QString outer = lineIndent(text, object.open);
    if (root) {
        const QString indent = outer + QStringLiteral("  ");
        const QString member =
            quoted(name) + QStringLiteral(": ") + pretty(value, int(indent.size()));
        text.replace(object.open + 1,
                     object.close - object.open - 1,
                     QLatin1Char('\n') + indent + member + QLatin1Char('\n') + outer);
    } else {
        const QString member =
            quoted(name) + QStringLiteral(": ") + pretty(value, int(outer.size()) + 2);
        text.replace(object.open + 1,
                     object.close - object.open - 1,
                     QLatin1Char(' ') + member + QLatin1Char(' '));
    }
}

void removeMember(QString &text, const Object &object, qsizetype index)
{
    const QList<Member> &members = object.members;
    if (index > 0) {
        const qsizetype from = members.at(index - 1).valueEnd;
        text.remove(from, members.at(index).valueEnd - from);
    } else if (members.size() > 1) {
        const qsizetype from = members.at(0).keyBegin;
        text.remove(from, members.at(1).keyBegin - from);
    } else {
        text.remove(object.open + 1, object.close - object.open - 1);
    }
}

qsizetype lastIndexOf(const Object &object, const QString &key)
{
    // QJsonDocument keeps the last of a key given twice; so does the edit.
    for (qsizetype i = object.members.size() - 1; i >= 0; --i)
        if (object.members.at(i).key == key)
            return i;
    return -1;
}

LayoutWrite refused(LayoutWrite::Status status, const QString &why, const QString &path)
{
    return LayoutWrite{status, why, path};
}

LayoutWrite save(const QString &path, const QByteArray &bytes)
{
    QSaveFile file(path);
    if (!QDir().mkpath(QFileInfo(path).absolutePath()) || !file.open(QIODevice::WriteOnly) ||
        file.write(bytes) < 0 || !file.commit())
        return refused(LayoutWrite::Status::NotWritten,
                       file.errorString().isEmpty() ? QStringLiteral("couldn't write it")
                                                    : file.errorString(),
                       path);
    return LayoutWrite{LayoutWrite::Status::Written, QString(), path};
}

/// Why a new layout can't be `name` in `dir`, as a refusal; Written when it can.
LayoutWrite newFolder(const QString &dir, const QString &name)
{
    const QString path = dir + QLatin1Char('/') + name + QStringLiteral("/layout.json");
    if (const QString problem = UserLayouts::nameProblem(name); !problem.isEmpty())
        return refused(LayoutWrite::Status::BadName, problem, path);
    if (QFileInfo::exists(dir + QLatin1Char('/') + name))
        return refused(LayoutWrite::Status::Exists,
                       QStringLiteral("a layout called %1 is already there").arg(name),
                       path);
    return LayoutWrite{LayoutWrite::Status::Written, QString(), path};
}

} // namespace

QString LayoutFile::schemaPath()
{
    return QStringLiteral("../../layout.schema.json");
}

QByteArray LayoutFile::text(const QJsonObject &keys)
{
    QJsonObject all = keys;
    all.insert(QStringLiteral("$schema"), schemaPath());
    all.insert(QStringLiteral("version"), LayoutReader::kVersion);
    QStringList members;
    for (const QString &key : orderedKeys(all))
        members << QStringLiteral("  ") + quoted(key) + QStringLiteral(": ") +
                       pretty(all.value(key), 2);
    return (QStringLiteral("{\n") + members.join(QStringLiteral(",\n")) + QStringLiteral("\n}\n"))
        .toUtf8();
}

LayoutWrite LayoutFile::edit(const QString &path, const QString &key, const QJsonValue &value)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return refused(LayoutWrite::Status::Unreadable, QStringLiteral("no layout.json"), path);
    const QByteArray bytes = file.readAll();
    file.close();

    // C49 LY3 a: a file omaseed can't read whole is the person's to fix, never written over.
    const Layout before = LayoutReader::parse(bytes);
    if (!before.drawn())
        return refused(LayoutWrite::Status::Unreadable,
                       before.reason == QLatin1String("newer")
                           ? QStringLiteral("written by a newer omaseed")
                           : QStringLiteral("the file is %1: fix it first").arg(before.reason),
                       path);

    const QStringList parts = key.split(QLatin1Char('.'));
    if (key.isEmpty() || parts.contains(QString()) || parts.first() == QLatin1String("version") ||
        parts.first() == QLatin1String("$schema"))
        return refused(LayoutWrite::Status::BadValue,
                       QStringLiteral("%1 is not a key omaseed sets").arg(key),
                       path);

    QString text = QString::fromUtf8(bytes);
    qsizetype open = skipSpace(text, 0);
    for (qsizetype i = 0; i < parts.size(); ++i) {
        const Object object = readObject(text, open);
        const qsizetype at = lastIndexOf(object, parts.at(i));
        const bool last = i == parts.size() - 1;
        if (at >= 0 && !last) {
            const Member &member = object.members.at(at);
            if (text.at(member.valueBegin) != QLatin1Char('{'))
                return refused(LayoutWrite::Status::BadValue,
                               QStringLiteral("%1 is not an object")
                                   .arg(parts.mid(0, i + 1).join(QLatin1Char('.'))),
                               path);
            open = member.valueBegin;
            continue;
        }
        if (at >= 0) {
            const Member &member = object.members.at(at);
            if (value.isUndefined())
                removeMember(text, object, at);
            else
                text.replace(member.valueBegin,
                             member.valueEnd - member.valueBegin,
                             pretty(value, int(lineIndent(text, member.keyBegin).size())));
            break;
        }
        if (value.isUndefined())
            return LayoutWrite{LayoutWrite::Status::Written, QString(), path}; // not there
        // Not there: the rest of the path made as objects, added at this object's end.
        QJsonValue nested = value;
        for (qsizetype j = parts.size() - 1; j > i; --j)
            nested = QJsonObject{{parts.at(j), nested}};
        insertMember(text, object, parts.at(i), nested, i == 0);
        break;
    }

    const QByteArray written = text.toUtf8();
    if (written == bytes)
        return LayoutWrite{LayoutWrite::Status::Written, QString(), path};
    QJsonParseError error{};
    QJsonDocument::fromJson(written, &error);
    const Layout after = LayoutReader::parse(written);
    if (error.error != QJsonParseError::NoError || !after.drawn())
        return refused(
            LayoutWrite::Status::NotWritten, QStringLiteral("the edit wouldn't read back"), path);
    // LY9 a: a value the reader would drop is refused, with the reader's why.
    for (const LayoutDrop &drop : after.drops) {
        if (before.drops.contains(drop))
            continue;
        if (drop.key == key || drop.key.startsWith(key + QLatin1Char('.')) ||
            key.startsWith(drop.key + QLatin1Char('.')))
            return refused(LayoutWrite::Status::BadValue,
                           QStringLiteral("%1: %2").arg(drop.key, drop.why),
                           path);
    }
    return save(path, written);
}

LayoutWrite
LayoutFile::create(const QString &layoutsDir, const QString &name, const QJsonObject &keys)
{
    const LayoutWrite free = newFolder(layoutsDir, name);
    if (!free.ok())
        return free;
    return save(free.path, text(keys));
}

LayoutWrite LayoutFile::clone(const QString &layoutsDir, const Layout &from, const QString &name)
{
    // docs/66 §2: every key written out, so the person (or their agent) sees each one.
    QJsonObject keys = LayoutReader::toJson(from, true);
    keys.insert(QStringLiteral("cloned_from"),
                QJsonObject{{QStringLiteral("layout"), from.name},
                            {QStringLiteral("version"),
                             from.drawn() ? from.version : LayoutReader::kVersion}});
    return create(layoutsDir, name, keys);
}

QString LayoutFile::freeName(const QString &layoutsDir, const QString &base)
{
    const auto free = [&layoutsDir](const QString &name) {
        return UserLayouts::nameProblem(name).isEmpty() &&
               !QFileInfo::exists(layoutsDir + QLatin1Char('/') + name);
    };
    if (free(base))
        return base;
    if (!UserLayouts::nameProblem(base + QStringLiteral("-2")).isEmpty())
        return {}; // no name counts up from it
    for (int n = 2;; ++n)
        if (const QString name = base + QStringLiteral("-%1").arg(n); free(name))
            return name;
}

} // namespace omaseed::core
