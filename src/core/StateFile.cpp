#include "core/StateFile.hpp"

#include "core/KeepAside.hpp"
#include "core/Paths.hpp"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>

#include <utility>

namespace omaseed::core {

namespace {

StateFile::Unusable &listener()
{
    static StateFile::Unusable one;
    return one;
}

/// readStrict(), telling apart why there is nothing: `damaged` when the bytes were read and are
/// no JSON object, else they couldn't be read (permissions, an I/O error).
std::optional<QJsonObject> readWhole(bool *damaged, QString *reason)
{
    *damaged = false;
    QFile file(StateFile::path());
    if (!file.exists())
        return QJsonObject{{QStringLiteral("version"), 1}};
    if (!file.open(QIODevice::ReadOnly)) {
        *reason = file.errorString();
        return std::nullopt;
    }
    const QByteArray bytes = file.readAll();
    if (file.error() != QFileDevice::NoError) {
        *reason = file.errorString();
        return std::nullopt;
    }
    QJsonParseError error{};
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) {
        *damaged = true;
        *reason = error.error != QJsonParseError::NoError ? error.errorString()
                                                          : QStringLiteral("not an object");
        return std::nullopt;
    }
    return doc.object();
}

} // namespace

QString StateFile::path()
{
    return paths::configDir() + QStringLiteral("/state.json");
}

QJsonObject StateFile::read()
{
    QFile file(path());
    if (!file.open(QIODevice::ReadOnly))
        return QJsonObject{{QStringLiteral("version"), 1}};

    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject())
        return QJsonObject{{QStringLiteral("version"), 1}};

    return doc.object();
}

std::optional<QJsonObject> StateFile::readStrict()
{
    QString reason;
    bool damaged = false;
    return readWhole(&damaged, &reason);
}

bool StateFile::write(const QJsonObject &state)
{
    const QString filePath = path();
    QDir().mkpath(QFileInfo(filePath).absolutePath());

    // Written aside and renamed into place: a crash or a full disk mid-write leaves the old
    // file whole instead of a truncated one that read() would turn into an empty state.
    QSaveFile file(filePath);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QJsonDocument(state).toJson(QJsonDocument::Indented));
    return file.commit();
}

QJsonObject StateFile::readSection(const QString &key)
{
    return read().value(key).toObject();
}

void StateFile::writeSection(const QString &key, const QJsonObject &value)
{
    writeValue(key, value);
}

void StateFile::writeValue(const QString &key, const QJsonValue &value)
{
    bool damaged = false;
    QString reason;
    std::optional<QJsonObject> state = readWhole(&damaged, &reason);
    if (!state) {
        const QString kept = damaged ? keepAside(path()) : QString();
        qWarning().noquote() << (kept.isEmpty()
                                     ? QStringLiteral("%1 can't be read (%2); nothing is written")
                                           .arg(path(), reason)
                                     : QStringLiteral("%1 can't be read (%2); it is kept as %3")
                                           .arg(path(), reason, kept));
        if (listener())
            listener()(kept, reason);
        if (kept.isEmpty())
            return;
        state = QJsonObject{{QStringLiteral("version"), 1}};
    }
    state->insert(key, value);
    write(*state);
}

void StateFile::setUnusableListener(Unusable unusable)
{
    listener() = std::move(unusable);
}

} // namespace omaseed::core
