#include "ui/app/AddLookups.hpp"

#include "core/TorrentFile.hpp"

#include <QDebug>
#include <QTimer>

#include <algorithm>
#include <chrono>
#include <utility>

namespace omaseed::app {

using namespace core;

namespace {

constexpr std::array kSheets{AddLookups::Main, AddLookups::Window};

/// The phases in which the server is looking the magnet up for us: asked, and not yet at F4's
/// "may never come".
bool asking(MetadataLookup::Phase phase)
{
    return phase == MetadataLookup::Phase::Quiet || phase == MetadataLookup::Phase::Fetching ||
           phase == MetadataLookup::Phase::Slow;
}

QString text(const QVariantMap &addable, const char *key)
{
    return addable.value(QLatin1String(key)).toString();
}

QStringList trackersOf(const QVariantMap &addable)
{
    return addable.value(QStringLiteral("trackers")).toStringList();
}

} // namespace

AddLookups::AddLookups(Fetch fetch, PrivateHost privateHost, QObject *parent)
    : QObject(parent)
    , m_fetch(std::move(fetch))
    , m_privateHost(std::move(privateHost))
{
    for (Place &place : m_places)
        place.own = new MetadataLookup(this);
}

QString AddLookups::keyOf(const QVariantMap &addable)
{
    if (text(addable, "kind") != QLatin1String("magnet"))
        return text(addable, "value");
    return TorrentFile::torrentIdFor(text(addable, "infoHashV1"), text(addable, "infoHashV2"));
}

MetadataLookup *AddLookups::of(Sheet sheet) const
{
    const Place &place = m_places.at(sheet);
    return place.shared != nullptr ? place.shared : place.own;
}

void AddLookups::lookUp(Sheet sheet, const QVariantMap &addable)
{
    const QString kind = text(addable, "kind");
    const bool lookable = addable.value(QStringLiteral("valid")).toBool() &&
                          !addable.value(QStringLiteral("pending")).toBool() &&
                          (kind == QLatin1String("magnet") || kind == QLatin1String("url"));
    if (!lookable) {
        letGo(sheet);
        return;
    }
    // Its list is in already: nothing to ask.
    if (!text(addable, "token").isEmpty())
        return;
    Place &place = m_places.at(sheet);
    const QString key = keyOf(addable);
    // The same magnet again (the field was read again, say, after a keystroke past the hash): the
    // same files under the same token, so the choices made stay.
    if (key != keyOf(place.addable))
        place.token.clear();
    place.addable = addable;
    MetadataLookup *lookup = m_lookups.value(key);
    if (lookup != nullptr && lookup->phase() == MetadataLookup::Phase::Done) {
        moveTo(sheet, lookup);
        sayListLater(sheet);
        return;
    }
    if (kind == QLatin1String("magnet")) {
        const QString host = m_privateHost(trackersOf(addable));
        if (!host.isEmpty()) {
            place.own->startPrivate(key, text(addable, "value"), host);
            moveTo(sheet, nullptr);
            return;
        }
    }
    moveTo(sheet, lookup != nullptr ? lookup : start(addable));
}

void AddLookups::letGo(Sheet sheet)
{
    Place &place = m_places.at(sheet);
    place.token.clear();
    place.addable.clear();
    place.own->stop();
    moveTo(sheet, nullptr);
}

MetadataLookup *AddLookups::start(const QVariantMap &addable)
{
    auto *lookup = new MetadataLookup(this);
    const QString key = keyOf(addable);
    const QString kind = text(addable, "kind");
    // C26 SR9: a search result's link goes through its plugin.
    const QString downloader =
        kind == QLatin1String("url") ? text(addable, "downloader") : QString();
    lookup->setFetch(
        [this, downloader](const QString &source) { return m_fetch(source, downloader); });
    lookup->setClockScale(m_scale);
    if (m_testNow >= 0)
        setClock(lookup);
    m_lookups.insert(key, lookup);
    connect(lookup, &MetadataLookup::changed, this, [this, lookup]() { onChanged(lookup); });
    connect(lookup, &MetadataLookup::fetched, this, [this, lookup]() {
        for (const Sheet sheet : kSheets) {
            if (m_places.at(sheet).shared == lookup)
                Q_EMIT listIn(sheet);
        }
    });
    lookup->setServer(m_ready, m_canFetch);
    lookup->start(key, text(addable, "value"), kind);
    return lookup;
}

void AddLookups::moveTo(Sheet sheet, MetadataLookup *lookup)
{
    Place &place = m_places.at(sheet);
    if (place.shared == lookup)
        return;
    MetadataLookup *left = std::exchange(place.shared, lookup);
    if (lookup != nullptr)
        place.own->stop();
    Q_EMIT lookupChanged(sheet);
    endUnused(left);
}

void AddLookups::endUnused(MetadataLookup *lookup)
{
    if (lookup == nullptr || m_lookups.value(lookup->key()) != lookup)
        return;
    const QString key = lookup->key();
    const bool shown = std::any_of(m_places.cbegin(), m_places.cend(), [lookup](const Place &p) {
        return p.shared == lookup;
    });
    const bool waitedFor = std::any_of(
        m_held.cbegin(), m_held.cend(), [&key](const auto &held) { return keyOf(held) == key; });
    if (shown || waitedFor)
        return;
    // D6: the server goes on looking. F4's minute: past it a lookup is one of a magnet nobody
    // seeds, which never answers.
    if (lookup->kind() == QLatin1String("magnet") && asking(lookup->phase()))
        m_letGo.insert(key, QDeadlineTimer(std::chrono::minutes(1)));
    m_lookups.remove(key);
    lookup->disconnect(this);
    lookup->stop();
    lookup->deleteLater(); // this may be its own signal
}

bool AddLookups::hold(const QVariantMap &request)
{
    if (text(request, "kind") != QLatin1String("magnet"))
        return false;
    const QString key = keyOf(request);
    if (key.isEmpty())
        return false;
    MetadataLookup *lookup = m_lookups.value(key);
    if (lookup != nullptr ? !asking(lookup->phase())
                          : m_letGo.value(key, QDeadlineTimer(0)).hasExpired())
        return false;
    qInfo().noquote() << QStringLiteral("add: %1 waits for its file list first (#193)").arg(key);
    m_held.append(request);
    Q_EMIT holdingChanged();
    if (lookup == nullptr)
        start(request);
    return true;
}

void AddLookups::onChanged(MetadataLookup *lookup)
{
    const QString key = lookup->key();
    const MetadataLookup::Phase phase = lookup->phase();
    if (asking(phase))
        return;
    const bool listed = phase == MetadataLookup::Phase::Done;
    if (listed || phase == MetadataLookup::Phase::Never)
        m_letGo.remove(key);
    QList<QVariantMap> ready;
    QList<QVariantMap> others;
    for (const QVariantMap &request : std::as_const(m_held))
        (keyOf(request) == key ? ready : others).append(request);
    if (ready.isEmpty())
        return;
    m_letGo.remove(key); // no add of it waits twice
    m_held = others;
    Q_EMIT holdingChanged();
    qInfo().noquote()
        << QStringLiteral("add: %1 goes now, its lookup %2").arg(key, lookup->phaseName());
    for (QVariantMap &request : ready) {
        // D5's stop condition is for a list that is not in yet. It is in now: "add stopped" is a
        // plain stopped add.
        if (listed)
            request[QStringLiteral("untilMetadata")] = false;
        Q_EMIT addReady(request);
    }
    endUnused(lookup);
}

void AddLookups::sayListLater(Sheet sheet)
{
    QMetaObject::invokeMethod(
        this,
        [this, sheet]() {
            if (of(sheet)->phase() == MetadataLookup::Phase::Done)
                Q_EMIT listIn(sheet);
        },
        Qt::QueuedConnection);
}

void AddLookups::setServer(bool ready, bool canFetch)
{
    m_ready = ready;
    m_canFetch = canFetch;
    for (const Sheet sheet : kSheets) {
        const Place &place = m_places.at(sheet);
        if (!ready || place.shared == nullptr ||
            place.shared->phase() != MetadataLookup::Phase::Waiting ||
            place.shared->kind() != QLatin1String("magnet"))
            continue;
        const QString host = m_privateHost(trackersOf(place.addable));
        if (host.isEmpty())
            continue;
        place.own->startPrivate(place.shared->key(), text(place.addable, "value"), host);
        moveTo(sheet, nullptr);
    }
    const QList<MetadataLookup *> lookups = m_lookups.values();
    for (MetadataLookup *lookup : lookups)
        lookup->setServer(ready, canFetch);
}

QList<QVariantMap> AddLookups::leaveServer()
{
    const QList<QVariantMap> ended = std::exchange(m_held, {});
    if (!ended.isEmpty())
        Q_EMIT holdingChanged();
    const QList<MetadataLookup *> lookups = m_lookups.values();
    for (MetadataLookup *lookup : lookups)
        endUnused(lookup);
    m_letGo.clear();
    return ended;
}

void AddLookups::setClock(MetadataLookup *lookup)
{
    if (m_testNow < 0)
        lookup->setManualClock({});
    else
        lookup->setManualClock([this]() { return qint64(m_testNow); });
}

void AddLookups::setTestClock(double ms)
{
    m_testNow = ms;
    const QList<MetadataLookup *> lookups = m_lookups.values();
    for (MetadataLookup *lookup : lookups) {
        setClock(lookup);
        if (ms >= 0)
            lookup->wake();
    }
}

} // namespace omaseed::app
