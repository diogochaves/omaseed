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
constexpr std::array kHashes{"infoHashV1", "infoHashV2"};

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

/// True when both are magnets of one torrent: a hybrid's link has two hashes, and a v1 or a v2 link
/// of the same torrent one of them (#421).
bool sameTorrent(const QVariantMap &one, const QVariantMap &other)
{
    if (text(one, "kind") != QLatin1String("magnet") ||
        text(other, "kind") != QLatin1String("magnet"))
        return false;
    const QString key = AddLookups::keyOf(one);
    if (!key.isEmpty() && key == AddLookups::keyOf(other))
        return true;
    return std::any_of(std::begin(kHashes), std::end(kHashes), [&one, &other](const char *hash) {
        const QString its = text(one, hash);
        return !its.isEmpty() && its.compare(text(other, hash), Qt::CaseInsensitive) == 0;
    });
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

MetadataLookup *AddLookups::make(const QVariantMap &addable)
{
    auto *lookup = new MetadataLookup(this);
    const QString kind = text(addable, "kind");
    // C26 SR9: a search result's link goes through its plugin.
    const QString downloader =
        kind == QLatin1String("url") ? text(addable, "downloader") : QString();
    lookup->setFetch(
        [this, downloader](const QString &source) { return m_fetch(source, downloader); });
    lookup->setClockScale(m_scale);
    if (m_testNow >= 0)
        setClock(lookup);
    m_asked.insert(lookup, addable);
    connect(lookup, &MetadataLookup::changed, this, [this, lookup]() { onChanged(lookup); });
    return lookup;
}

MetadataLookup *AddLookups::start(const QVariantMap &addable)
{
    MetadataLookup *lookup = make(addable);
    const QString key = keyOf(addable);
    m_lookups.insert(key, lookup);
    connect(lookup, &MetadataLookup::fetched, this, [this, lookup]() {
        for (const Sheet sheet : kSheets) {
            if (m_places.at(sheet).shared == lookup)
                Q_EMIT listIn(sheet);
        }
    });
    lookup->setServer(m_ready, m_canFetch);
    lookup->start(key, text(addable, "value"), text(addable, "kind"));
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
        m_held.cbegin(), m_held.cend(), [lookup](const Held &h) { return h.lookup == lookup; });
    if (shown || waitedFor)
        return;
    // D6: the server goes on looking. F4's minute: past it a lookup is one of a magnet nobody
    // seeds, which never answers.
    if (lookup->kind() == QLatin1String("magnet") && asking(lookup->phase()))
        m_letGo.insert(key, {m_asked.value(lookup), QDeadlineTimer(std::chrono::minutes(1))});
    m_lookups.remove(key);
    end(lookup);
}

void AddLookups::end(MetadataLookup *lookup)
{
    m_asked.remove(lookup);
    lookup->disconnect(this);
    lookup->stop();
    lookup->deleteLater(); // this may be its own signal
}

MetadataLookup *AddLookups::askingFor(const QVariantMap &request)
{
    for (auto it = m_asked.cbegin(); it != m_asked.cend(); ++it) {
        if (asking(it.key()->phase()) && sameTorrent(it.value(), request))
            return it.key();
    }
    m_letGo.removeIf(
        [](QHash<QString, LetGo>::iterator it) { return it.value().until.hasExpired(); });
    for (auto it = m_letGo.cbegin(); it != m_letGo.cend(); ++it) {
        if (m_lookups.contains(it.key()) || !sameTorrent(it.value().addable, request))
            continue;
        MetadataLookup *lookup = start(QVariantMap(it.value().addable));
        if (asking(lookup->phase()))
            return lookup;
        endUnused(lookup); // the server can't say
        return nullptr;
    }
    return nullptr;
}

bool AddLookups::hold(const QVariantMap &request)
{
    if (text(request, "kind") != QLatin1String("magnet") || keyOf(request).isEmpty())
        return false;
    MetadataLookup *lookup = askingFor(request);
    if (lookup == nullptr)
        return false;
    qInfo().noquote()
        << QStringLiteral("add: %1 waits for its file list first (#193)").arg(keyOf(request));
    m_held.append({request, lookup});
    Q_EMIT holdingChanged();
    return true;
}

bool AddLookups::isAsking(const QVariantMap &request) const
{
    for (auto it = m_asked.cbegin(); it != m_asked.cend(); ++it) {
        if (asking(it.key()->phase()) && sameTorrent(it.value(), request))
            return true;
    }
    return std::any_of(m_letGo.cbegin(), m_letGo.cend(), [&request](const LetGo &one) {
        return !one.until.hasExpired() && sameTorrent(one.addable, request);
    });
}

void AddLookups::askAgain(const QVariantMap &request, std::function<void(bool listed)> then)
{
    MetadataLookup *lookup = make(request);
    m_again.append({lookup, std::move(then)});
    // The server just answered an add that only one with lookups refuses that way.
    lookup->setServer(true, true);
    lookup->start(keyOf(request), text(request, "value"), text(request, "kind"));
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
    QList<Held> others;
    for (const Held &held : std::as_const(m_held)) {
        if (held.lookup == lookup)
            ready.append(held.request);
        else
            others.append(held);
    }
    const auto again = std::find_if(
        m_again.begin(), m_again.end(), [lookup](const Again &a) { return a.lookup == lookup; });
    const bool askedAgain = again != m_again.end();
    if (ready.isEmpty() && !askedAgain)
        return;
    m_letGo.remove(key); // no add of it waits twice
    qInfo().noquote()
        << QStringLiteral("add: %1 goes now, its lookup %2").arg(key, lookup->phaseName());
    std::function<void(bool)> then;
    if (askedAgain) {
        then = std::move(again->then);
        m_again.erase(again);
        end(lookup);
    }
    if (!ready.isEmpty()) {
        m_held = others;
        Q_EMIT holdingChanged();
    }
    if (then)
        then(listed);
    for (QVariantMap &request : ready) {
        // D5's stop condition is for a list that is not in yet. It is in now: "add stopped" is a
        // plain stopped add. The list of another link of its torrent isn't this one's.
        if (listed && keyOf(request) == key)
            request[QStringLiteral("untilMetadata")] = false;
        Q_EMIT addReady(request);
    }
    if (!askedAgain)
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
    m_ready = false;
    m_canFetch = false;
    QList<QVariantMap> ended;
    const QList<Held> held = std::exchange(m_held, {});
    for (const Held &one : held)
        ended.append(one.request);
    if (!ended.isEmpty())
        Q_EMIT holdingChanged();
    const QList<Again> again = std::exchange(m_again, {});
    for (const Again &one : again)
        end(one.lookup);
    const QList<MetadataLookup *> lookups = m_lookups.values();
    for (MetadataLookup *lookup : lookups)
        endUnused(lookup);
    m_letGo.clear();
    // F4's minute is about the server asked, and the next one never was (#421).
    const QList<MetadataLookup *> open = m_lookups.values();
    for (MetadataLookup *lookup : open)
        lookup->leaveServer();
    for (const Again &one : again)
        one.then(false);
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
    const QList<MetadataLookup *> lookups = m_asked.keys();
    for (MetadataLookup *lookup : lookups) {
        setClock(lookup);
        if (ms >= 0)
            lookup->wake();
    }
}

} // namespace omaseed::app
