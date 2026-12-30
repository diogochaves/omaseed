#include "core/MoveJob.hpp"

#include "core/KeepAside.hpp"
#include "core/Paths.hpp"
#include "core/SharedData.hpp"
#include "core/TorrentModel.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMetaEnum>
#include <QSaveFile>

#include <algorithm>

namespace omaseed::core {

namespace {

constexpr int kFileVersion = 1;
/// A torrent sent, not moving and not at its target on this many polls in a row, this long
/// after it was sent, is no longer with the server (a restart emptied its queue): sent again.
/// Two polls, so the log's failure line (read after each poll) comes first when there is one.
constexpr int kLostPolls = 2;
constexpr qint64 kLostAfterSeconds = 10;
constexpr int kMaxSends = 3;
/// Transmission's stop lands a moment after its answer, and the first poll after it may have been
/// asked before; one still running this long after is started and stopped again.
constexpr int kCyclePolls = 2;
constexpr qint64 kCycleSeconds = 5;
/// M14: stuck after 4 × the expected time, and never before 10 min.
constexpr qint64 kStuckFactor = 4;
constexpr qint64 kStuckFloorSeconds = 600;
/// The speed is read over the last 10 min of landings.
constexpr qint64 kSpeedWindowSeconds = 600;
/// M15: errors and missing files are tied to the job for 24 h after its end.
constexpr qint64 kAfterSeconds = 24 * 3600;
/// #407: the pace of a check whose journal doesn't say one was cut: so slow that none ends
/// between two polls. One seen at its own pace is faster, and takes its place.
constexpr double kPaceNotKept = 1e-15;
/// What a check may read less than the torrent had, one still downloading: its pieces half
/// downloaded are lost to it. So many bytes, from 1 to 10 % of it.
constexpr double kHalfPiecesBytes = 64.0 * 1024 * 1024;
constexpr double kHalfPiecesLeast = 0.01;
constexpr double kHalfPiecesMost = 0.1;

template<class E>
QString keyOf(E value)
{
    return QString::fromLatin1(QMetaEnum::fromType<E>().valueToKey(int(value)));
}

template<class E>
E valueOf(const QJsonValue &json, E fallback)
{
    bool ok = false;
    const int value = QMetaEnum::fromType<E>().keyToValue(json.toString().toLatin1(), &ok);
    return ok ? E(value) : fallback;
}

QString dateText(const QDateTime &at)
{
    return at.isValid() ? at.toUTC().toString(Qt::ISODateWithMs) : QString();
}

QDateTime dateOf(const QJsonValue &json)
{
    return QDateTime::fromString(json.toString(), Qt::ISODateWithMs);
}

bool withServer(MoveJob::Step step)
{
    return step == MoveJob::Step::Queued || step == MoveJob::Step::Moving;
}

bool sendable(MoveJob::Step step)
{
    return step != MoveJob::Step::LeftOut && step != MoveJob::Step::AlreadyThere;
}

QString kindKey(MovePlan::Item::Kind kind)
{
    switch (kind) {
    case MovePlan::Item::Kind::Move:
    case MovePlan::Item::Kind::PulledIn:
        return QStringLiteral("move");
    case MovePlan::Item::Kind::AlreadyThere:
        return QStringLiteral("alreadyThere");
    case MovePlan::Item::Kind::UseCopy:
        return QStringLiteral("useCopy"); // DECISIONS C61 FT2
    case MovePlan::Item::Kind::LeftOut:
    case MovePlan::Item::Kind::Spans:
    case MovePlan::Item::Kind::MovedSince:
    case MovePlan::Item::Kind::IntoItself:
        return QStringLiteral("leftOut");
    }
    return QStringLiteral("leftOut");
}

/// DECISIONS C61 FT1: what the plan found at a left-out torrent's target, by its code.
QString foundKey(MovePlan::Item::Found found)
{
    switch (found) {
    case MovePlan::Item::Found::Differs:
        return QStringLiteral("differs-at-destination");
    case MovePlan::Item::Found::Partly:
        return QStringLiteral("partly-at-destination");
    case MovePlan::Item::Found::CannotCompare:
        return QStringLiteral("cannot-compare");
    case MovePlan::Item::Found::Same:
        return QStringLiteral("same");
    default:
        return {};
    }
}

QJsonArray filesJson(const QList<ContentFile> &files)
{
    QJsonArray out;
    for (const ContentFile &file : files)
        out.append(
            QJsonObject{{QStringLiteral("path"), file.path}, {QStringLiteral("size"), file.size}});
    return out;
}

QList<ContentFile> filesOf(const QJsonValue &json)
{
    QList<ContentFile> out;
    for (const QJsonValue &value : json.toArray()) {
        ContentFile file;
        file.path = value.toObject().value(QStringLiteral("path")).toString();
        file.size = value.toObject().value(QStringLiteral("size")).toInteger();
        out << file;
    }
    return out;
}

bool checking(TorrentPhase phase)
{
    return CheckReading::checking(phase);
}

int percentOf(double progress)
{
    return int(std::clamp(progress, 0.0, 1.0) * 100.0);
}

bool inError(const Torrent &torrent)
{
    return torrent.status.phase == TorrentPhase::Errored ||
           torrent.status.phase == TorrentPhase::Missing;
}

/// MoveJob::Entry::had, as this poll reads it; what is known holds where the poll can't say: in
/// error, checking, or 0 % (its files may have left already).
double hadNow(const Torrent &torrent, double known)
{
    if (checking(torrent.status.phase))
        return known;
    if (torrent.progress > 0 && (known < 0 || !inError(torrent)))
        return torrent.progress;
    // One that was whole once is taken as whole.
    return known < 0 && inError(torrent) && torrent.completionOn.isValid() ? 1.0 : known;
}

/// The second of a pair checked where the first took their files: it is as it was. One still
/// downloading lacks what it lacked before (#402).
bool readsWhatItHad(const Torrent &torrent, double had)
{
    if (torrent.progress >= 1.0)
        return true;
    if (had < 0 || had >= 1.0 || torrent.progress <= 0)
        return false;
    const double lost = std::clamp(kHalfPiecesBytes / double(std::max<qint64>(1, torrent.size)),
                                   kHalfPiecesLeast,
                                   kHalfPiecesMost);
    return torrent.progress >= had - lost;
}

} // namespace

MoveJob::MoveJob(QObject *parent)
    : QObject(parent)
{
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(1000);
    connect(&m_saveTimer, &QTimer::timeout, this, &MoveJob::save);
    // L6: a quiet job shows once it has run 3 s.
    m_showTimer.setSingleShot(true);
    m_showTimer.setInterval(3000);
    connect(&m_showTimer, &QTimer::timeout, this, [this]() {
        if (m_shown || !isActive())
            return;
        m_shown = true;
        touch();
    });
    // L10: every 2 s while a torrent moves.
    m_liveTimer.setInterval(2000);
    connect(&m_liveTimer, &QTimer::timeout, this, &MoveJob::sampleLive);
}

QString MoveJob::defaultFilePath(const QString &serverId)
{
    return paths::configDir() + QStringLiteral("/moves/") + serverId + QStringLiteral(".json");
}

void MoveJob::setTorrents(TorrentModel *torrents)
{
    m_torrents = torrents;
}

QDateTime MoveJob::now() const
{
    return m_clock ? m_clock() : QDateTime::currentDateTimeUtc();
}

MoveJob::Entry *MoveJob::find(const QString &hash)
{
    for (Entry &entry : m_entries) {
        if (entry.hash == hash)
            return &entry;
    }
    return nullptr;
}

void MoveJob::readRuns(Entry &entry) const
{
    entry.wasRunning = entry.ranUnknown = false;
    if (m_torrents.isNull() || m_torrents->indexOfHash(entry.hash) < 0)
        return;
    switch (m_torrents->torrent(entry.hash).status.phase) {
    case TorrentPhase::Stopped:
        // By omaseed (Pause Torrents): it runs again after it.
        entry.wasRunning = m_heldProbe && m_heldProbe(entry.hash);
        return;
    case TorrentPhase::Errored:
    case TorrentPhase::Missing:
    case TorrentPhase::Unknown:
        return;
    case TorrentPhase::Checking:
    case TorrentPhase::Loading:
    case TorrentPhase::Moving: {
        // They hide a stop: what it read before them, if it was seen.
        const std::optional<bool> stopped = m_torrents->stoppedUnder(entry.hash);
        entry.wasRunning = !stopped.value_or(true);
        entry.ranUnknown = !stopped;
        return;
    }
    default:
        entry.wasRunning = true;
    }
}

const MoveJob::Entry *MoveJob::entry(const QString &hash) const
{
    for (const Entry &one : m_entries) {
        if (one.hash == hash)
            return &one;
    }
    return nullptr;
}

bool MoveJob::isActive() const
{
    switch (m_state) {
    case State::Running:
    case State::Pausing:
    case State::Paused:
    case State::Ending:
    case State::Carrying:
        return true;
    default:
        return false;
    }
}

QJsonObject
MoveJob::planJson(const MovePlan &plan, bool carryLoose, qint64 looseBytes, const QJsonObject &spec)
{
    QJsonArray items;
    // DECISIONS C61: a copy already there is used only once whoever starts the move says so
    // (the sheet's line, `do move`'s answer: #330's B1, C1); until then it is left out.
    const bool useCopies = spec.value(QStringLiteral("useCopies")).toBool();
    for (const MovePlan::Item &item : plan.items()) {
        const bool copy = item.kind == MovePlan::Item::Kind::UseCopy && useCopies;
        QJsonObject json{{QStringLiteral("hash"), item.hash},
                         {QStringLiteral("name"), item.name},
                         {QStringLiteral("from"), item.from},
                         {QStringLiteral("to"), item.to},
                         {QStringLiteral("bytes"), item.bytes},
                         {QStringLiteral("kind"),
                          item.kind == MovePlan::Item::Kind::UseCopy && !copy
                              ? QStringLiteral("leftOut")
                              : kindKey(item.kind)},
                         {QStringLiteral("why"), item.why}};
        if (item.sharedBytes > 0)
            json.insert(QStringLiteral("sharedBytes"), item.sharedBytes);
        if (item.autoTmm)
            json.insert(QStringLiteral("autoTmm"), true);
        if (item.rename)
            json.insert(QStringLiteral("rename"), true);
        if (!item.drive.isEmpty())
            json.insert(QStringLiteral("drive"), item.drive);
        // #330: the summary's left-out words, each by what was found there.
        if (!copy && (item.kind == MovePlan::Item::Kind::LeftOut ||
                      item.kind == MovePlan::Item::Kind::UseCopy)) {
            if (const QString found = foundKey(item.found); !found.isEmpty())
                json.insert(QStringLiteral("found"), found);
        }
        if (copy) {
            // FT3: the sizes noted now, kept with the job through a quit.
            json.insert(QStringLiteral("copyFiles"), filesJson(item.copyFiles));
            json.insert(QStringLiteral("copyBytes"), item.copyBytes);
            if (item.keepSource)
                json.insert(QStringLiteral("keepSource"), true);
            if (!item.sharedWith.isEmpty())
                json.insert(QStringLiteral("sharedWith"),
                            QJsonArray::fromStringList(item.sharedWith));
        }
        items.append(json);
    }
    QJsonObject json{{QStringLiteral("root"), plan.root()},
                     {QStringLiteral("newPath"), plan.newPath()},
                     {QStringLiteral("sameDrive"), plan.sameDrive()},
                     {QStringLiteral("carryLoose"), carryLoose},
                     {QStringLiteral("looseBytes"), looseBytes},
                     {QStringLiteral("items"), items}};
    QJsonObject withKind = spec;
    if (!withKind.contains(QStringLiteral("kind")))
        withKind.insert(QStringLiteral("kind"),
                        plan.isSelection() ? QStringLiteral("selection")
                                           : QStringLiteral("folder"));
    json.insert(QStringLiteral("spec"), withKind);
    return json;
}

bool MoveJob::start(const MovePlan &plan,
                    const QString &serverId,
                    bool carryLoose,
                    qint64 looseBytes,
                    const QJsonObject &spec)
{
    if (!plan.canMove())
        return false;
    return startJson(planJson(plan, carryLoose, looseBytes, spec), serverId);
}

bool MoveJob::startJson(const QJsonObject &json, const QString &serverId)
{
    if (m_state != State::Idle || !m_queued.isEmpty()) {
        // M18: one at a time; this one waits behind the running one (or its summary), and
        // behind any other that waits.
        m_queued.append(json);
        touch();
        return false;
    }
    m_serverId = serverId;
    startPlan(json);
    return true;
}

void MoveJob::startPlan(const QJsonObject &plan)
{
    m_spec = plan.value(QStringLiteral("spec")).toObject();
    m_root = plan.value(QStringLiteral("root")).toString();
    m_newPath = plan.value(QStringLiteral("newPath")).toString();
    m_sameDrive = plan.value(QStringLiteral("sameDrive")).toBool();
    m_carryLoose = plan.value(QStringLiteral("carryLoose")).toBool();
    m_looseBytes = plan.value(QStringLiteral("looseBytes")).toInteger();
    m_entries.clear();
    for (const QJsonValue &value : plan.value(QStringLiteral("items")).toArray()) {
        const QJsonObject item = value.toObject();
        Entry entry;
        entry.hash = item.value(QStringLiteral("hash")).toString();
        entry.name = item.value(QStringLiteral("name")).toString();
        entry.from = item.value(QStringLiteral("from")).toString();
        entry.to = item.value(QStringLiteral("to")).toString();
        entry.bytes = item.value(QStringLiteral("bytes")).toInteger();
        entry.sharedBytes = item.value(QStringLiteral("sharedBytes")).toInteger();
        entry.why = item.value(QStringLiteral("why")).toString();
        entry.found = item.value(QStringLiteral("found")).toString();
        entry.autoTmm = item.value(QStringLiteral("autoTmm")).toBool();
        entry.rename = item.value(QStringLiteral("rename")).toBool();
        entry.drive = item.value(QStringLiteral("drive")).toString();
        const QString kind = item.value(QStringLiteral("kind")).toString();
        entry.useCopy = kind == QLatin1String("useCopy");
        entry.step = kind == QLatin1String("move") || entry.useCopy ? Step::Waiting
                     : kind == QLatin1String("alreadyThere")        ? Step::AlreadyThere
                                                                    : Step::LeftOut;
        if (entry.useCopy) {
            entry.copyFiles = filesOf(item.value(QStringLiteral("copyFiles")));
            entry.copyBytes = item.value(QStringLiteral("copyBytes")).toInteger();
            entry.sharedWith = item.value(QStringLiteral("sharedWith")).toVariant().toStringList();
            // FT4: the sheet's tick off keeps every source copy; FT6: a sharer keeps its own.
            entry.keepSource = item.value(QStringLiteral("keepSource")).toBool() ||
                               m_spec.value(QStringLiteral("keepSource")).toBool();
        }
        if (entry.step == Step::Waiting)
            readRuns(entry);
        if (entry.step == Step::Waiting && !m_torrents.isNull() &&
            m_torrents->indexOfHash(entry.hash) >= 0)
            entry.had = hadNow(m_torrents->torrent(entry.hash), entry.had);
        m_entries << entry;
    }
    const QDateTime at = now();
    m_startedAt = at;
    m_runningSince = at;
    m_progressAt = at;
    m_endedAt = QDateTime();
    m_lastLandedAt = QDateTime();
    m_probeDone = false;
    m_pauseReason = PauseReason::None;
    m_carried = -1;
    m_stayed = -1;
    m_landedWhileAway = 0;
    m_secondsAway = 0;
    m_nearlyFullHash.clear();
    m_liveHash.clear();
    m_liveBytes = -1;
    m_liveFirstBytes = -1;
    m_liveFirstAt = QDateTime();
    m_liveBlind = false;
    m_shown = !isQuiet();
    if (!m_shown)
        m_showTimer.start();
    setState(State::Running);
    pump();
    touch();
}

void MoveJob::startQueued()
{
    if (m_state == State::Idle && !m_queued.isEmpty())
        startNext();
}

void MoveJob::startNext()
{
    while (!m_queued.isEmpty()) {
        QJsonObject next = m_queued.constFirst();
        const QJsonObject spec = next.value(QStringLiteral("spec")).toObject();
        // L12: checked again now, against the library as it is.
        if (m_replan && !spec.isEmpty()) {
            const std::optional<QJsonObject> fresh = m_replan(spec);
            if (!fresh.has_value())
                break; // not known yet: it keeps its place
            if (fresh->isEmpty()) {
                m_queued.removeFirst();
                Q_EMIT queuedDropped(spec.value(QStringLiteral("title")).toString());
                continue;
            }
            next = *fresh;
        }
        m_queued.removeFirst();
        startPlan(next);
        return;
    }
    touch();
}

QString MoveJob::kind() const
{
    const QString kind = m_spec.value(QStringLiteral("kind")).toString();
    return kind.isEmpty() ? QStringLiteral("folder") : kind;
}

QString MoveJob::title() const
{
    const QString title = m_spec.value(QStringLiteral("title")).toString();
    if (!title.isEmpty())
        return title;
    const QString root = SharedData::normalize(m_root);
    const qsizetype slash = root.lastIndexOf(QLatin1Char('/'));
    return slash < 0 || root == QLatin1String("/") ? root : root.mid(slash + 1);
}

QStringList MoveJob::queuedTitles() const
{
    QStringList titles;
    for (const QJsonObject &plan : m_queued) {
        QString title =
            plan.value(QStringLiteral("spec")).toObject().value(QStringLiteral("title")).toString();
        if (title.isEmpty()) {
            const QString root = plan.value(QStringLiteral("root")).toString();
            title = root.mid(root.lastIndexOf(QLatin1Char('/')) + 1);
        }
        titles << title;
    }
    return titles;
}

QList<std::pair<QString, qint64>> MoveJob::promisedMoves() const
{
    QList<std::pair<QString, qint64>> out;
    if (m_state != State::Idle && !m_sameDrive) {
        for (const Entry &entry : m_entries) {
            // C61 FT2: a copy already there writes nothing.
            if (!entry.useCopy && !entry.rename &&
                (entry.step == Step::Waiting || entry.step == Step::Queued ||
                 entry.step == Step::Moving))
                out.append({entry.to, entry.bytes});
        }
    }
    for (const QJsonObject &plan : m_queued) {
        if (plan.value(QStringLiteral("sameDrive")).toBool())
            continue;
        for (const QJsonValue &value : plan.value(QStringLiteral("items")).toArray()) {
            const QJsonObject item = value.toObject();
            if (item.value(QStringLiteral("kind")).toString() == QLatin1String("move") &&
                !item.value(QStringLiteral("rename")).toBool())
                out.append({item.value(QStringLiteral("to")).toString(),
                            item.value(QStringLiteral("bytes")).toInteger()});
        }
    }
    return out;
}

QList<QJsonObject> MoveJob::queuedSpecs() const
{
    QList<QJsonObject> specs;
    for (const QJsonObject &plan : m_queued) {
        QJsonObject spec = plan.value(QStringLiteral("spec")).toObject();
        spec.insert(QStringLiteral("newPath"), plan.value(QStringLiteral("newPath")));
        specs << spec;
    }
    return specs;
}

QStringList MoveJob::queuedRoots() const
{
    QStringList roots;
    for (const QJsonObject &plan : m_queued)
        roots << plan.value(QStringLiteral("root")).toString();
    return roots;
}

void MoveJob::dropQueued(int index)
{
    if (index < 0 || index >= m_queued.size())
        return;
    m_queued.removeAt(index);
    touch();
}

void MoveJob::setState(State state)
{
    if (m_state == state)
        return;
    m_state = state;
    // L6: a pause asks something of someone; a quiet job shows from then on.
    if (state == State::Paused || state == State::Pausing || state == State::Ending)
        m_shown = true;
    updateLiveTimer();
    Q_EMIT stateChanged();
}

void MoveJob::updateLiveTimer()
{
    const bool moving =
        m_state == State::Running || m_state == State::Pausing || m_state == State::Ending;
    if (moving && m_growthProbe && !m_liveTimer.isActive())
        m_liveTimer.start();
    else if ((!moving || !m_growthProbe) && m_liveTimer.isActive())
        m_liveTimer.stop();
}

void MoveJob::sampleLive()
{
    const Entry *moving = nullptr;
    for (const Entry &entry : std::as_const(m_entries)) {
        if (entry.step == Step::Moving) {
            moving = &entry;
            break;
        }
    }
    if (moving == nullptr || !m_growthProbe) {
        if (!m_liveHash.isEmpty()) {
            m_liveHash.clear();
            m_liveBytes = -1;
            Q_EMIT changed();
        }
        return;
    }
    const qint64 bytes = m_growthProbe(moving->hash, moving->to);
    const QDateTime at = now();
    if (m_liveHash != moving->hash)
        m_liveBlind = false;
    else if (m_liveBlind)
        return; // #162: this torrent's size at its target tells nothing; B2's words
    if (bytes < 0) {
        const bool was = m_liveBytes >= 0 || m_liveHash != moving->hash;
        m_liveHash = moving->hash;
        m_liveBytes = -1;
        if (was)
            Q_EMIT changed();
        return;
    }
    if (m_liveHash != moving->hash || m_liveBytes < 0) {
        m_liveHash = moving->hash;
        // #162 (a): qBittorrent creates a file at its target at full length before it copies
        // (seen on ntfs3; libtorrent keeps a sparse file sparse), so a first reading already
        // at the torrent's size measures nothing. The band falls back to board 43 B2's
        // "moving for …" until this torrent lands, rather than read 100 % from its first
        // second.
        m_liveBlind = moving->bytes > 0 && bytes >= moving->bytes;
        m_liveBytes = m_liveBlind ? -1 : bytes;
        m_liveFirstBytes = m_liveBytes;
        m_liveFirstAt = at;
        Q_EMIT changed();
    } else if (bytes != m_liveBytes) {
        // M14: a file growing at the destination is progress.
        m_liveBytes = bytes;
        m_progressAt = at;
        Q_EMIT changed();
    }
}

qint64 MoveJob::liveBytes(const QString &hash) const
{
    if (hash.isEmpty() || hash != m_liveHash || m_liveBytes < 0)
        return -1;
    const Entry *one = entry(hash);
    if (one == nullptr || one->step != Step::Moving)
        return -1;
    return std::min(m_liveBytes, one->bytes);
}

QHash<QString, QString> MoveJob::movedFrom() const
{
    QHash<QString, QString> out;
    for (const Entry &entry : m_entries) {
        // C61 FT8: a copy used is a move (C16 L11's move back is an ordinary one).
        if (entry.step == Step::Moved || entry.step == Step::Checked)
            out.insert(entry.hash, entry.from);
    }
    return out;
}

QHash<QString, QString> MoveJob::movedTo() const
{
    QHash<QString, QString> out;
    for (const Entry &entry : m_entries) {
        if (entry.step == Step::Moved || entry.step == Step::Checked)
            out.insert(entry.hash, entry.to);
    }
    return out;
}

QStringList MoveJob::hadAutoTmm() const
{
    QStringList out;
    for (const Entry &entry : m_entries) {
        // C61 FT2, #349: the re-point turned it off as a move does; move back puts it on.
        if ((entry.step == Step::Moved || entry.step == Step::Checked) && entry.autoTmm)
            out << entry.hash;
    }
    return out;
}

void MoveJob::pause(PauseReason reason)
{
    if (m_state != State::Running)
        return;
    m_pauseReason = reason;
    setState(withServer() > 0 && reason != PauseReason::Stuck ? State::Pausing : State::Paused);
    touch();
}

void MoveJob::resume()
{
    if (m_state != State::Paused && m_state != State::Pausing)
        return;
    m_pauseReason = PauseReason::None;
    m_nearlyFullHash.clear();
    const QDateTime at = now();
    m_runningSince = at;
    m_progressAt = at;
    setState(State::Running);
    pump();
    settle();
    touch();
}

void MoveJob::end()
{
    if (m_state != State::Running && m_state != State::Pausing && m_state != State::Paused)
        return;
    rejoinTaken();
    if (canEnd()) {
        finishEnded();
        return;
    }
    setState(State::Ending);
    pump();
    settle();
    touch();
}

bool MoveJob::canEnd() const
{
    // Stuck: what is with the server may never land; the job ends now, and a late landing
    // still counts on the next polls.
    // A copy being checked lands like any other, its source deleted (#388), and a short one on
    // its way back is seen home (#378): Ending until then. So is one whose files this move took:
    // left behind it would have none.
    const bool rejoining =
        std::any_of(m_entries.cbegin(), m_entries.cend(), [](const Entry &entry) {
            return entry.rejoins && entry.step == Step::Waiting;
        });
    return !rejoining && (withServer() == 0 || m_pauseReason == PauseReason::Stuck) &&
           copiesBusy() == 0 && copiesGoingBack() == 0;
}

void MoveJob::finishEnded()
{
    m_endedAt = now();
    // A copy the job stopped but whose re-point was lost is where it was.
    for (Entry &entry : m_entries) {
        if (entry.step == Step::Waiting && hasStopped(entry))
            startUnread(entry);
    }
    setState(State::Ended);
    touch();
    Q_EMIT finished();
}

void MoveJob::keepWaiting()
{
    if (m_state != State::Paused || m_pauseReason != PauseReason::Stuck)
        return;
    resume();
}

void MoveJob::finishCarry(int carried, int stayed)
{
    if (m_state != State::Carrying)
        return;
    m_carried = carried;
    m_stayed = stayed;
    m_endedAt = now();
    setState(State::Done);
    touch();
    Q_EMIT finished();
}

void MoveJob::hideSummary()
{
    if (!m_shown || (m_state != State::Done && m_state != State::Ended))
        return;
    m_shown = false;
    touch();
}

void MoveJob::closeSummary()
{
    if (m_state != State::Done && m_state != State::Ended && m_state != State::Idle)
        return;
    reset();
    startNext();
}

void MoveJob::reset()
{
    m_showTimer.stop();
    m_spec = QJsonObject();
    m_recordId.clear();
    m_shown = false;
    m_liveHash.clear();
    m_liveBytes = -1;
    m_liveBlind = false;
    m_entries.clear();
    m_root.clear();
    m_newPath.clear();
    m_pauseReason = PauseReason::None;
    m_startedAt = QDateTime();
    m_endedAt = QDateTime();
    m_lastLandedAt = QDateTime();
    setState(State::Idle);
}

void MoveJob::setConnected(bool connected)
{
    if (m_connected == connected)
        return;
    m_connected = connected;
    // DECISIONS C61 FT5 (#379): what was checking may have been cut: asked again when it is back.
    if (!connected) {
        for (Entry &entry : m_entries)
            entry.checkLost = entry.useCopy;
    }
    // T4: a stuck queue is usually freed by restarting qBittorrent; when it is back, what
    // hadn't landed is sent again.
    if (connected && m_state == State::Paused && m_pauseReason == PauseReason::Stuck)
        resume();
    pump();
    Q_EMIT changed();
}

qint64 MoveJob::freeAfter(const Entry &entry, bool *known) const
{
    *known = false;
    if (m_sameDrive || entry.rename || !m_roomProbe)
        return -1;
    const qint64 free = m_roomProbe(entry.to);
    if (free < 0)
        return -1;
    *known = true;
    qint64 pending = 0;
    for (const Entry &other : m_entries) {
        // Only what is known to go to another drive takes nothing from this one.
        const bool elsewhere =
            !entry.drive.isEmpty() && !other.drive.isEmpty() && other.drive != entry.drive;
        if (!::omaseed::core::withServer(other.step) || other.rename || elsewhere)
            continue;
        // What is written already is no longer in `free`.
        pending += other.bytes - std::max<qint64>(0, liveBytes(other.hash));
    }
    // #426: what it shares with those before it is there with them, once each of them went.
    const bool shares =
        entry.sharedBytes > 0 &&
        std::all_of(m_entries.cbegin(), m_entries.cend(), [&entry](const Entry &other) {
            return &other >= &entry || other.step == Step::Moved ||
                   ::omaseed::core::withServer(other.step);
        });
    return free - pending - entry.bytes + (shares ? entry.sharedBytes : 0);
}

void MoveJob::pump()
{
    if (!m_connected)
        return;
    if (m_state == State::Ending || m_state == State::Ended) {
        pumpCopies(); // nothing new is sent; what rejoins this move's own files still goes
        return;
    }
    if (m_state != State::Running)
        return;
    int with = withServer();
    const int limit = m_probeDone ? m_ahead : 1;
    bool gone = false;
    for (Entry &entry : m_entries) {
        if (with >= limit || m_state != State::Running)
            break;
        if (entry.step != Step::Waiting || entry.useCopy) // C61 FT2: no wave
            continue;
        // #415: its files are on their way with another; once they land, the look below finds them.
        if (takenByOneSent(entry))
            continue;
        // C55 SF2 (#320): none of its files where it is; a send would only change its path.
        if (filesGone(entry)) {
            gone = gone || entry.step == Step::Failed;
            continue;
        }
        bool known = false;
        const qint64 after = freeAfter(entry, &known);
        if (known && after < m_lowDiskThreshold) {
            m_nearlyFullHash = entry.hash;
            m_nearlyFullFreeAfter = after;
            pause(PauseReason::NearlyFull);
            Q_EMIT pausedItself(PauseReason::NearlyFull);
            return;
        }
        // C20 (#138): whether it was running, as the job first sends it; a later send (after a
        // restart or a stuck move) finds it in whatever state the move left it.
        if (entry.sends == 0)
            readRuns(entry);
        entry.step = Step::Queued;
        entry.sentAt = now();
        entry.unsure = false;
        entry.quietPolls = 0;
        ++entry.sends;
        ++with;
        touch();
        const QString hash = entry.hash;
        const QString to = entry.to;
        Q_EMIT sendRequested({hash}, to);
        // The handler may have answered at once and changed the list: start over.
        pump();
        return;
    }
    // Every one left failed here: nothing with the server to wait for.
    if (gone)
        settle();
    pumpCopies();
}

bool MoveJob::takenByThisMove(const Entry &entry) const
{
    if (!m_sharersProbe || m_torrents.isNull() || m_torrents->indexOfHash(entry.hash) < 0)
        return false;
    const QStringList there = m_sharersProbe(entry.hash, entry.to);
    return std::any_of(m_entries.cbegin(), m_entries.cend(), [&](const Entry &other) {
        return other.step == Step::Moved && there.contains(other.hash);
    });
}

bool MoveJob::takenByOneSent(const Entry &entry) const
{
    if (m_torrents.isNull() || m_torrents->indexOfHash(entry.hash) < 0)
        return false;
    // The same content and size in one folder, as the sharers probe tells them. By the content's
    // name: what comes before it changes as the move lands.
    const auto name = [](const Torrent &torrent) {
        return SharedData::normalize(torrent.contentPath).section(QLatin1Char('/'), -1);
    };
    const Torrent &torrent = m_torrents->torrent(entry.hash);
    return std::any_of(m_entries.cbegin(), m_entries.cend(), [&](const Entry &other) {
        if (other.hash == entry.hash || !::omaseed::core::withServer(other.step) ||
            other.from != entry.from || other.to != entry.to ||
            m_torrents->indexOfHash(other.hash) < 0)
            return false;
        const Torrent &sent = m_torrents->torrent(other.hash);
        return sent.size == torrent.size && !name(sent).isEmpty() && name(sent) == name(torrent);
    });
}

bool MoveJob::filesGone(Entry &entry)
{
    const QString why =
        entry.sends == 0 && m_sourceProbe ? m_sourceProbe(entry.hash, entry.from) : QString();
    if (why.isEmpty())
        return false;
    if (takenByThisMove(entry) && (m_checksInError || !inError(m_torrents->torrent(entry.hash)))) {
        // #402: pumpCopies() points it at them; no file is its own to delete.
        entry.rejoins = true;
        entry.useCopy = true;
        entry.keepSource = true;
        touch();
    } else {
        failGone(entry, why);
    }
    return true;
}

void MoveJob::failGone(Entry &entry, const QString &why)
{
    entry.step = Step::Failed;
    entry.reason = why;
    entry.causeKey = QStringLiteral("filesGone");
    touch();
}

void MoveJob::rejoinTaken()
{
    for (Entry &entry : m_entries) {
        // The ones with no file left for another reason are "not moved", as the rest.
        if (entry.step == Step::Waiting && !entry.useCopy && takenByThisMove(entry))
            filesGone(entry);
    }
}

void MoveJob::pumpCopies()
{
    const bool ending = m_state == State::Ending || m_state == State::Ended;
    if ((m_state != State::Running && !ending) || !m_connected || copiesBusy() > 0)
        return;
    // DECISIONS C61 FT2: one at a time, smallest first: the engine checks one after another
    // anyway, and a quit leaves at most one cut.
    Entry *next = nullptr;
    for (Entry &entry : m_entries) {
        if (entry.useCopy && entry.step == Step::Waiting && (!ending || entry.rejoins) &&
            (next == nullptr || entry.bytes < next->bytes))
            next = &entry;
    }
    if (next == nullptr)
        return;
    sendCopy(*next);
    if (next->step == Step::Failed) {
        settle();
        pumpCopies();
    }
}

void MoveJob::sendCopy(Entry &entry)
{
    // C20: whether it ran, as the job first takes it: only those start again.
    if (entry.sends == 0 && !entry.rejoins)
        readRuns(entry);
    if (entry.sends == 0)
        entry.wasFailed = inError(m_torrents->torrent(entry.hash));
    if (entry.sends == 0 && entry.rejoins) {
        // It may have gone into error while it waited its turn.
        if (!m_checksInError && inError(m_torrents->torrent(entry.hash))) {
            const QString why = m_sourceProbe ? m_sourceProbe(entry.hash, entry.from) : QString();
            failGone(entry,
                     why.isEmpty() ? tr("its copy in %1 couldn't be checked").arg(entry.to) : why);
            return;
        }
        if (!tellRan(entry))
            return; // onRanResult() goes on
    }
    pointCopy(entry);
}

bool MoveJob::tellRan(Entry &entry)
{
    // An error and a move hide a person's stop (qBittorrent ranks them above it), and the server
    // says it. During a check it can't: what it read before is all that tells (readRuns).
    switch (m_torrents->torrent(entry.hash).status.phase) {
    case TorrentPhase::Errored:
    case TorrentPhase::Missing:
    case TorrentPhase::Moving:
    case TorrentPhase::Unknown:
        break;
    default:
        readRuns(entry);
        entry.ranAskedAt = QDateTime();
        entry.ranAsks = 0;
        return true;
    }
    const QDateTime at = now();
    if (entry.ranAskedAt.isValid() && entry.ranAskedAt.secsTo(at) < kLostAfterSeconds)
        return false;
    if (entry.ranAsks >= kMaxSends) {
        // Never answered: as the job knew it.
        entry.ranAskedAt = QDateTime();
        entry.ranAsks = 0;
        return true;
    }
    entry.ranAskedAt = at;
    ++entry.ranAsks;
    const QString hash = entry.hash;
    Q_EMIT ranRequested(hash);
    return false; // answered at once, onRanResult() has gone on already
}

void MoveJob::startUnread(const Entry &entry)
{
    if (!entry.wasRunning)
        return;
    const QString hash = entry.hash;
    if (entry.wasFailed)
        Q_EMIT leftStopped(hash, -1);
    else
        Q_EMIT startRequested({hash});
}

void MoveJob::startRead(const Entry &entry, const Torrent &torrent)
{
    if (entry.ranUnknown)
        Q_EMIT leftStopped(QString(entry.hash), percentOf(torrent.progress));
    if (!entry.wasRunning)
        return;
    const QString hash = entry.hash;
    Q_EMIT startRequested({hash});
}

bool MoveJob::hasStopped(const Entry &entry) const
{
    if (!entry.useCopy)
        return false;
    switch (entry.step) {
    case Step::Pointing:
    case Step::Checking:
        return true;
    case Step::Short:
        return entry.backStage != 0;
    case Step::Waiting:
        // Its re-point was lost. finishEnded() gave its start away; one that rejoins still goes.
        return entry.sends > 0 && (m_state != State::Ended || entry.rejoins);
    default:
        return false;
    }
}

QStringList MoveJob::stoppedToRun() const
{
    QStringList out;
    for (const Entry &entry : m_entries) {
        if (entry.wasRunning && hasStopped(entry))
            out << entry.hash;
    }
    return out;
}

QStringList MoveJob::noteStopped(const QStringList &hashes)
{
    QStringList out = stoppedToRun();
    out.removeIf([&](const QString &hash) { return !hashes.contains(hash); });
    for (const QString &hash : std::as_const(out))
        find(hash)->wasRunning = false;
    if (!out.isEmpty())
        touch();
    return out;
}

void MoveJob::noteStarted(const QStringList &hashes)
{
    for (Entry &entry : m_entries) {
        if (!hashes.contains(entry.hash) || !hasStopped(entry))
            continue;
        entry.wasRunning = true;
        entry.wasFailed = entry.ranUnknown = false;
        touch();
    }
}

void MoveJob::onRanResult(const QString &hash, std::optional<bool> ran, const ApiError &error)
{
    Entry *entry = find(hash);
    if (entry == nullptr || !entry->ranAskedAt.isValid() || error.leavesUnknown())
        return; // no answer: a later poll asks again
    entry->ranAskedAt = QDateTime();
    entry->ranAsks = 0;
    if (ran.has_value()) {
        entry->wasRunning = *ran;
        entry->ranUnknown = false;
    }
    if (entry->step == Step::Checking) {
        stopForCheck(*entry);
    } else if (entry->rejoins && entry->step == Step::Waiting && m_connected && copiesBusy() == 0 &&
               (m_state == State::Running || m_state == State::Ending || m_state == State::Ended)) {
        pointCopy(*entry); // else it is asked again at its turn
    }
    touch();
}

void MoveJob::stopForCheck(Entry &entry)
{
    if (entry.startsItself || CheckReading::startsByItself(m_torrents->torrent(entry.hash))) {
        startThenStop(entry);
        return;
    }
    entry.checkNext = true;
    touch();
    saveBeforeStop(entry);
    const QString hash = entry.hash;
    Q_EMIT stopRequested({hash});
}

void MoveJob::saveBeforeStop(const Entry &entry)
{
    if ((entry.wasRunning || entry.startsItself) && m_saveTimer.isActive())
        saveNow();
}

void MoveJob::startThenStop(Entry &entry)
{
    entry.startsItself = true;
    entry.checkNext = false;
    entry.cycleAskedAt = QDateTime();
    entry.cycledAt = QDateTime();
    if (paused()) { // followStartThenStop() asks once it is over
        touch();
        return;
    }
    entry.cycleAskedAt = now();
    ++entry.cycles;
    touch();
    saveBeforeStop(entry);
    const QString hash = entry.hash;
    Q_EMIT startThenStopRequested(hash);
}

void MoveJob::onStartThenStopResult(const QString &hash, const ApiError &error)
{
    Entry *entry = find(hash);
    if (entry == nullptr || entry->step != Step::Checking || !entry->cycleAskedAt.isValid())
        return;
    entry->cycleAskedAt = QDateTime();
    if (error.isError())
        return; // the next poll asks again
    entry->startsItself = false;
    entry->cycledAt = now();
    entry->cyclePolls = 0;
    touch();
}

bool MoveJob::followStartThenStop(Entry &entry, const Torrent &torrent, const QDateTime &at)
{
    if (m_restored) // restoreCopies() has just asked it again
        return false;
    if (entry.startsItself) {
        if (paused() ||
            (entry.cycleAskedAt.isValid() && entry.cycleAskedAt.secsTo(at) < kLostAfterSeconds))
            return false;
    } else {
        if (++entry.cyclePolls < kCyclePolls)
            return false;
        const TorrentPhase phase = torrent.status.phase;
        if (CheckReading::startsByItself(torrent)) { // no file there either
            entry.cycledAt = QDateTime();
            goShort(entry, torrent);
            return true;
        }
        if (phase == TorrentPhase::Stopped || inError(torrent)) {
            entry.cycledAt = QDateTime();
            askRecheck(entry);
            return true;
        }
        if (entry.cycledAt.secsTo(at) < kCycleSeconds)
            return false;
    }
    if (entry.cycles < kMaxSends) {
        startThenStop(entry);
        return true;
    }
    // Checked, it would run over a copy nobody has read: it stays there, stopped, both kept.
    entry.step = Step::Failed;
    entry.cycledAt = QDateTime();
    entry.causeKey = QStringLiteral("copyShort");
    entry.reason = tr("its copy in %1 couldn't be checked").arg(entry.to);
    const QString hash = entry.hash;
    Q_EMIT stopRequested({hash});
    if (entry.wasRunning)
        Q_EMIT leftStopped(hash, -1);
    return true;
}

void MoveJob::pointCopy(Entry &entry)
{
    entry.step = Step::Pointing;
    entry.sentAt = now();
    entry.unsure = false;
    entry.quietPolls = 0;
    ++entry.sends;
    touch();
    const QString hash = entry.hash;
    const QString to = entry.to;
    // In error and not stopped, qBittorrent's recheck there never ends (research/402-shared-pair).
    // It wasn't running, so it stays stopped after (C20).
    const bool inError = m_torrents->indexOfHash(hash) >= 0 &&
                         m_torrents->torrent(hash).status.phase == TorrentPhase::Errored;
    const bool stop = entry.wasRunning || entry.rejoins || inError;
    // Told now: once stopped, or where its files are, its error no longer says it.
    entry.startsItself =
        entry.startsItself || CheckReading::startsByItself(m_torrents->torrent(hash));
    // C61 FT2: stopped, re-pointed without moving (locate's way, C50 GT2), rechecked while
    // stopped once a poll shows it there.
    if (stop) {
        saveBeforeStop(entry);
        Q_EMIT stopRequested({hash});
    }
    Q_EMIT pointAtRequested({hash}, to);
}

void MoveJob::askRecheck(Entry &entry)
{
    entry.sentAt = now();
    entry.askCheck(entry.sentAt);
    const QString hash = entry.hash;
    Q_EMIT recheckRequested({hash});
}

void MoveJob::goShort(Entry &entry, const Torrent &torrent, ShortWhy why)
{
    const bool stuck = why == ShortWhy::Stuck;
    // DECISIONS C61 FT5: below 100 %, or in error: back at its old folder, rechecked there,
    // started again if it ran; the copy at the target is left as found.
    // #402: one that follows its files stays: pointed back, it would take them from the other.
    entry.step = entry.rejoins ? Step::Failed : Step::Short;
    entry.checkedPercent = why == ShortWhy::Read ? percentOf(torrent.progress) : -1;
    entry.causeKey = stuck ? QStringLiteral("copyStuck") : QStringLiteral("copyShort");
    if (stuck)
        entry.reason = tr("its copy in %1 was still checking after %2 min; nothing deleted")
                           .arg(entry.to)
                           .arg(kCheckStuckSeconds / 60);
    else if (why == ShortWhy::Cut)
        entry.reason = tr("its copy in %1 couldn't be checked: %2")
                           .arg(entry.to, tr("its check was stopped before the end"));
    else if (torrent.status.phase != TorrentPhase::Errored)
        entry.reason = tr("its copy in %1 checked %2 %").arg(entry.to).arg(entry.checkedPercent);
    else if (torrent.errorMessage.isEmpty())
        entry.reason = tr("its copy in %1 couldn't be checked").arg(entry.to);
    else
        entry.reason =
            tr("its copy in %1 couldn't be checked: %2").arg(entry.to, torrent.errorMessage);
    if (entry.rejoins) {
        if (entry.wasRunning)
            Q_EMIT leftStopped(entry.hash, entry.checkedPercent);
        return;
    }
    entry.backStage = 1;
    entry.sentAt = now();
    entry.quietPolls = 0;
    entry.sends = 1; // the re-points home, from here on
    const QString hash = entry.hash;
    const QString from = entry.from;
    Q_EMIT copyShort(hash);
    Q_EMIT pointAtRequested({hash}, from);
}

bool MoveJob::followCopy(Entry &entry, const Torrent &torrent, bool fullUpdate, const QDateTime &at)
{
    const QString save = SharedData::normalize(torrent.savePath);
    const TorrentPhase phase = torrent.status.phase;
    const QString hash = entry.hash;
    // restoreCopies() has just asked them again.
    const bool cut = (fullUpdate && !m_restored) || entry.checkLost;
    switch (entry.step) {
    case Step::Waiting:
        if (save != entry.from) {
            const bool stopped = hasStopped(entry);
            entry.step = Step::Elsewhere; // its category moved it, or someone else did
            entry.reason = tr("it was moved to %1 by something else; nothing deleted").arg(save);
            if (stopped)
                startUnread(entry); // for a re-point that was lost
            return true;
        }
        return false;
    case Step::Pointing:
        if (save == entry.to) {
            entry.step = Step::Checking;
            if (!entry.checkingAt.isValid())
                entry.checkingAt = at;
            if (entry.startsItself || CheckReading::startsByItself(torrent))
                startThenStop(entry);
            else
                askRecheck(entry);
            return true;
        }
        if (save != entry.from) {
            // DECISIONS C61 FT5: found pointed elsewhere: no delete, said; what the job
            // stopped starts again.
            entry.step = Step::Elsewhere;
            entry.reason = tr("it was pointed at %1 by something else; nothing deleted").arg(save);
            startUnread(entry);
            return true;
        }
        // Queued behind another move it reads moving: it is with the server (#399).
        if (phase == TorrentPhase::Moving || (m_movingHint && m_movingHint(hash)))
            return false;
        // Not there yet, no refusal heard: is the request lost? As a lost send (M13).
        if (!fullUpdate &&
            (entry.sentAt.secsTo(at) < kLostAfterSeconds || ++entry.quietPolls < kLostPolls))
            return false;
        entry.quietPolls = 0;
        if (entry.sends >= kMaxSends) {
            entry.step = Step::Failed;
            entry.reason =
                tr("%1 didn't point it at %2")
                    .arg(m_engineName.isEmpty() ? QStringLiteral("qBittorrent") : m_engineName,
                         entry.to);
            entry.causeKey = QStringLiteral("notTaken");
            startUnread(entry);
        } else {
            entry.step = Step::Waiting;
        }
        return true;
    case Step::Checking:
        if (save != entry.to) {
            entry.step = Step::Elsewhere;
            entry.reason = tr("it was pointed at %1 during its check; nothing deleted").arg(save);
            if (entry.wasRunning) // the files it has now are the copy nobody has read
                Q_EMIT leftStopped(hash, -1);
            return true;
        }
        // restoreCopies() found it in error: stopped first, checked from the next poll on.
        if (entry.ranAskedAt.isValid()) {
            if (tellRan(entry))
                stopForCheck(entry);
            return false;
        }
        if (entry.startsItself || entry.cycledAt.isValid())
            return followStartThenStop(entry, torrent, at);
        if (entry.checkNext) {
            if (m_restored)
                return false;
            entry.checkNext = false;
            askRecheck(entry);
            return true;
        }
        // The last ask got no answer to trust, or the server was lost or restarted since: a
        // cut check isn't taken up again, and still reads 100 % (#379, DECISIONS C61 FT5).
        if (entry.checkAnswer < 0 || cut) {
            askRecheck(entry);
            return true;
        }
        if (checking(phase)) {
            const bool paced = entry.checkOwnPace > 0;
            entry.noteCheck(torrent, at);
            // #407: written down once known, so a kill during the check keeps it.
            if (!entry.checkStuck(CheckReading::readingOf(torrent), at))
                return !paced && entry.checkOwnPace > 0;
            // DECISIONS C61 FT5 (#330's B2): a check that never ends proves nothing: back to
            // its old folder as a short one, in its own words; nothing deleted.
            goShort(entry, torrent, ShortWhy::Stuck);
            return true;
        }
        // No reading counts before the check was seen, or taken and then quiet for a while.
        if (!entry.checkSettled(at))
            return false;
        // #379: stopped by someone, it reads as one that passed: asked again, a few times.
        // Still no telling after that: nothing is deleted.
        if (phase != TorrentPhase::Errored && phase != TorrentPhase::Missing &&
            !entry.checkEnded(torrent, at)) {
            if (entry.checkAgain())
                askRecheck(entry);
            else
                goShort(entry, torrent, ShortWhy::Cut);
            return true;
        }
        // DECISIONS C61 FT3's gate: omaseed's own reading at the target, 100 %, not checking,
        // no error. One that follows its files (#402) is as whole as it was before the move.
        if (inError(torrent) ||
            !(entry.rejoins ? readsWhatItHad(torrent, entry.had) : torrent.progress >= 1.0)) {
            goShort(entry, torrent);
        } else if (entry.rejoins) {
            // #402: with the files it shares, as any torrent moved.
            entry.useCopy = false;
            entry.keepSource = false;
            landed(entry);
            startRead(entry, torrent);
        } else {
            entry.step = Step::Checked;
            entry.checkedPercent = 100;
            entry.landedAt = at;
            m_lastLandedAt = at;
            m_progressAt = at;
            Q_EMIT copyChecked(hash);
            startRead(entry, torrent);
        }
        return true;
    case Step::Short:
        if (entry.backStage == 1) {
            if (save == entry.from) {
                entry.backStage = 2;
                askRecheck(entry);
                return true;
            }
            if (save != entry.to) {
                entry.backStage = 0; // someone else took it elsewhere
                return true;
            }
            // qBittorrent moves one at a time: queued behind another it reads moving.
            if (phase == TorrentPhase::Moving || (m_movingHint && m_movingHint(hash)))
                return false;
            // Taken and not there yet: lost? As the re-point there (Pointing).
            if (entry.sentAt.secsTo(at) < kLostAfterSeconds || ++entry.quietPolls < kLostPolls)
                return false;
            if (entry.sends >= kMaxSends) {
                entry.backStage = 0; // it stays at the target, short; its block says why
                entry.line =
                    tr("%1 didn't point it at %2")
                        .arg(m_engineName.isEmpty() ? QStringLiteral("qBittorrent") : m_engineName,
                             entry.from);
                return true;
            }
            entry.quietPolls = 0;
            entry.sentAt = at;
            ++entry.sends;
            const QString from = entry.from;
            Q_EMIT pointAtRequested({hash}, from);
            return true;
        }
        if (entry.backStage == 2) {
            if (save != entry.from) {
                entry.backStage = 0;
                return true;
            }
            if (entry.checkAnswer < 0 || cut) {
                askRecheck(entry);
                return true;
            }
            if (checking(phase)) {
                entry.noteCheck(torrent, at);
                if (!entry.checkStuck(CheckReading::readingOf(torrent), at))
                    return false;
                // #330's B2: its check at home never ends either: left as it is, said.
                entry.line = tr("its recheck in %1 didn't end").arg(entry.from);
            } else if (!entry.checkSeen && (entry.checkAnswer == 0 ||
                                            ++entry.checkPolls < CheckReading::kCheckQuietPolls))
                return false;
            finishBack(entry);
            return true;
        }
        return false;
    case Step::Checked:
        // M15: what goes wrong with it in the next 24 h belongs to the job's record.
        if (entry.later.isEmpty() &&
            (phase == TorrentPhase::Errored || phase == TorrentPhase::Missing)) {
            entry.later = phase == TorrentPhase::Errored ? QStringLiteral("error")
                                                         : QStringLiteral("missingFiles");
            return true;
        }
        return false;
    default:
        return false;
    }
}

void MoveJob::finishBack(Entry &entry)
{
    entry.backStage = 0;
    const QString hash = entry.hash;
    const bool autoTmm = entry.autoTmm;
    const Torrent &torrent = m_torrents->torrent(hash);
    // Its own files again: it runs over them as it did, unless it was in error over them.
    if (entry.wasRunning && entry.wasFailed && (inError(torrent) || torrent.progress < 1))
        Q_EMIT leftStopped(hash, inError(torrent) ? -1 : percentOf(torrent.progress));
    else
        startRead(entry, torrent);
    // #349 (assumed): back where it had automatic management, which the re-point turned off:
    // on again (it stays where it is).
    if (autoTmm)
        Q_EMIT autoManagementRequested({hash}, true);
}

void MoveJob::restoreCopies()
{
    // DECISIONS C61 FT5 after a quit, a lost session or server (M13): a cut recheck is started
    // again, and a copy that passed before the quit with no delete noted passes only once
    // omaseed reads the gate again.
    for (Entry &entry : m_entries) {
        if (!entry.useCopy)
            continue;
        const bool rechecking =
            entry.step == Step::Checking || (entry.step == Step::Short && entry.backStage == 2);
        const bool failed =
            m_torrents->indexOfHash(entry.hash) >= 0 && inError(m_torrents->torrent(entry.hash));
        if (rechecking) {
            // In error it may not have been stopped yet; whether it ran is known, or was asked.
            const bool starts =
                entry.startsItself ||
                (failed && CheckReading::startsByItself(m_torrents->torrent(entry.hash)));
            if (entry.step == Step::Checking && (starts || (failed && !entry.rejoins)))
                stopForCheck(entry);
            else
                askRecheck(entry);
            continue;
        }
        if (entry.step != Step::Checked || entry.keepSource || entry.deletedBytes >= 0 ||
            m_torrents->indexOfHash(entry.hash) < 0)
            continue;
        const Torrent &torrent = m_torrents->torrent(entry.hash);
        if (SharedData::normalize(torrent.savePath) != entry.to)
            continue; // pointed elsewhere since: no delete
        const TorrentPhase phase = torrent.status.phase;
        if (!checking(phase) && phase != TorrentPhase::Errored && phase != TorrentPhase::Missing &&
            torrent.progress >= 1.0) {
            const QString hash = entry.hash;
            Q_EMIT copyChecked(hash);
        } else {
            entry.step = Step::Checking;
            entry.wasFailed = entry.wasFailed || failed;
            // In error and not stopped, qBittorrent never ends its check (#415).
            if (!failed)
                askRecheck(entry);
            else if (tellRan(entry))
                stopForCheck(entry);
        }
    }
}

void MoveJob::onPointResult(const QStringList &hashes, const ApiError &error)
{
    if (!error.isError())
        return;
    for (const QString &hash : hashes) {
        Entry *entry = find(hash);
        if (entry == nullptr || !entry->useCopy)
            continue;
        if (entry->step == Step::Short && entry->backStage == 1) {
            // No answer is no refusal (#388): it may have been taken. The polls tell, and
            // followCopy() sends it again when it wasn't.
            if (error.kind() == ApiError::Kind::Network ||
                error.kind() == ApiError::Kind::Timeout ||
                error.kind() == ApiError::Kind::Cancelled || error.kind() == ApiError::Kind::Server)
                continue;
            // DECISIONS C61 FT5: it stays at the target, short; its block says why.
            entry->backStage = 0;
            entry->line = tr("couldn't point it back at %1: %2").arg(entry->from, error.message());
            continue;
        }
        if (entry->step != Step::Pointing)
            continue;
        switch (error.kind()) {
        case ApiError::Kind::Network:
        case ApiError::Kind::Timeout:
        case ApiError::Kind::Cancelled:
        case ApiError::Kind::Server:
            entry->unsure = true; // the polls tell
            break;
        case ApiError::Kind::NotFound:
            entry->step = Step::Removed;
            entry->reason = tr("removed from the server; nothing deleted");
            break;
        default:
            entry->step = Step::Failed;
            entry->reason = error.message();
            entry->causeKey = QStringLiteral("refused");
            startUnread(*entry);
            break;
        }
    }
    settle();
    pumpCopies();
    touch();
}

void MoveJob::onRecheckResult(const QStringList &hashes, const ApiError &error)
{
    for (const QString &hash : hashes) {
        Entry *entry = find(hash);
        if (entry == nullptr || !entry->useCopy)
            continue;
        const bool atTarget = entry->step == Step::Checking;
        const bool back = entry->step == Step::Short && entry->backStage == 2;
        if (!atTarget && !back)
            continue;
        if (!error.isError()) {
            entry->checkAnswer = 1;
            continue;
        }
        if (error.kind() == ApiError::Kind::NotFound) {
            if (atTarget) {
                entry->step = Step::Removed;
                entry->reason = tr("removed from the server; nothing deleted");
            } else {
                entry->backStage = 0;
            }
            continue;
        }
        // No answer to trust: asked again on the next poll.
        if (error.kind() == ApiError::Kind::Network || error.kind() == ApiError::Kind::Timeout ||
            error.kind() == ApiError::Kind::Cancelled || error.kind() == ApiError::Kind::Server) {
            entry->checkAnswer = -1;
            continue;
        }
        if (back) {
            // Refused at home: left there as it is, said, and started again (#378).
            entry->line =
                tr("its copy in %1 couldn't be checked: %2").arg(entry->from, error.message());
            finishBack(*entry);
            continue;
        }
        if (!m_torrents.isNull() && m_torrents->indexOfHash(hash) >= 0) {
            // DECISIONS C61 FT5: refused, so no reading to gate on: it goes back.
            goShort(*entry, m_torrents->torrent(hash));
            entry->reason =
                tr("its copy in %1 couldn't be checked: %2").arg(entry->to, error.message());
        }
    }
    settle();
    pumpCopies();
    touch();
}

void MoveJob::noteSourceDeleted(const QString &hash, qint64 bytes)
{
    Entry *entry = find(hash);
    if (entry == nullptr || !entry->useCopy)
        return;
    entry->deletedBytes = std::max<qint64>(0, bytes);
    touch();
}

void MoveJob::onSendResult(const QStringList &hashes, const ApiError &error)
{
    if (!error.isError())
        return;
    bool refused = false;
    bool failedNow = false; // by this answer: one that failed before says nothing of it (#388)
    const bool wasProbe = !m_probeDone;
    for (const QString &hash : hashes) {
        Entry *entry = find(hash);
        if (entry == nullptr || !::omaseed::core::withServer(entry->step))
            continue;
        switch (error.kind()) {
        case ApiError::Kind::Network:
        case ApiError::Kind::Timeout:
        case ApiError::Kind::Cancelled:
        case ApiError::Kind::Server:
            // No answer, or none to trust: the next polls tell whether it was taken.
            entry->unsure = true;
            break;
        case ApiError::Kind::NotFound:
            entry->step = Step::Removed;
            break;
        default:
            entry->step = Step::Failed;
            entry->reason = error.message();
            entry->causeKey =
                error.kind() == ApiError::Kind::Conflict    ? QStringLiteral("cantCreate")
                : error.kind() == ApiError::Kind::Forbidden ? QStringLiteral("noAccess")
                                                            : QStringLiteral("refused");
            failedNow = true;
            refused = refused || error.kind() == ApiError::Kind::Conflict ||
                      error.kind() == ApiError::Kind::Forbidden;
            break;
        }
    }
    // Nothing left to send: there is nothing to hold back, so the job just ends (C16: a quick
    // move's failure is told in its line).
    if ((refused || (wasProbe && failedNow)) && m_state == State::Running && waiting() > 0) {
        const PauseReason reason = wasProbe ? PauseReason::FirstFailed : PauseReason::Refused;
        pause(reason);
        Q_EMIT pausedItself(reason);
    }
    settle();
    pump();
    touch();
}

void MoveJob::onFailed(const QString &hash,
                       const QDateTime &at,
                       const QString &reason,
                       const QString &causeKey,
                       const QString &line)
{
    Entry *entry = find(hash);
    if (entry == nullptr || !::omaseed::core::withServer(entry->step))
        return;
    // A line from before this send is about an earlier one.
    if (entry->sentAt.isValid() && at.isValid() && at < entry->sentAt.addSecs(-2))
        return;
    entry->step = Step::Failed;
    entry->reason = reason;
    entry->causeKey = causeKey;
    entry->line = line;
    entry->unsure = false;
    if (m_state == State::Running || m_state == State::Pausing) {
        PauseReason why = PauseReason::None;
        if (!m_probeDone)
            why = PauseReason::FirstFailed;
        else if (causeKey == QLatin1String("diskFull"))
            why = PauseReason::NoSpace;
        // The first failing with nothing left to send just ends the job; a full disk always
        // says so.
        if (why != PauseReason::None &&
            (why != PauseReason::FirstFailed || m_state == State::Pausing || waiting() > 0)) {
            if (m_state == State::Running)
                pause(why);
            else
                m_pauseReason = why;
            Q_EMIT pausedItself(why);
        }
    }
    settle();
    pump();
    touch();
}

void MoveJob::onNotMoved(const QString &hash)
{
    const Entry *entry = find(hash);
    if (entry == nullptr || !::omaseed::core::withServer(entry->step))
        return;
    const QString engine = m_engineName.isEmpty() ? QStringLiteral("qBittorrent") : m_engineName;
    const QString to = entry->to;
    onFailed(hash,
             QDateTime(),
             tr("%1 didn't move it and doesn't say why").arg(engine),
             QStringLiteral("silent"),
             tr("%1 took the move to %2, but the torrent never started moving and is still in "
                "%3. %1 says why only in its own log; most often it couldn't make the folder.")
                 .arg(engine, entry->to, entry->from));
    Q_EMIT notMoved(hash, to, now());
}

void MoveJob::landed(Entry &entry)
{
    const QDateTime at = now();
    entry.step = Step::Moved;
    entry.landedAt = at;
    entry.unsure = false;
    m_lastLandedAt = at;
    m_progressAt = at;
    m_probeDone = true;
}

void MoveJob::onSynced(bool fullUpdate)
{
    if (m_torrents.isNull() || m_state == State::Idle)
        return;
    const QDateTime at = now();
    const bool after = m_state == State::Done || m_state == State::Ended;
    // #244 (Diogo, 2026-11-06): a summary whose torrents were all deleted after the end names
    // nothing left; the app closes it. One that keeps any of them stays, the deleted ones
    // counted as removed.
    if (after && !m_entries.isEmpty() &&
        std::none_of(m_entries.cbegin(), m_entries.cend(), [this](const Entry &entry) {
            return m_torrents->indexOfHash(entry.hash) >= 0;
        })) {
        Q_EMIT allGone();
        return;
    }
    if (after && m_endedAt.isValid() && m_endedAt.secsTo(at) > kAfterSeconds && !m_restored &&
        copiesBusy() == 0 && copiesGoingBack() == 0)
        return;

    if (m_restored)
        restoreCopies();
    int landedNow = 0;
    bool dirty = false;
    for (Entry &entry : m_entries) {
        if (!sendable(entry.step) || entry.step == Step::Removed)
            continue;
        const int row = m_torrents->indexOfHash(entry.hash);
        if (row < 0) {
            // C61 FT5: a copy removed before its gate gets no delete; one that passed or went
            // back stays as it ended.
            if (entry.step != Step::Moved && entry.step != Step::Checked &&
                entry.step != Step::Short) {
                if (entry.useCopy && entry.step != Step::Failed && entry.step != Step::Elsewhere)
                    entry.reason = tr("removed from the server; nothing deleted");
                entry.step = Step::Removed;
                dirty = true;
            }
            if (entry.step == Step::Short && entry.backStage != 0) {
                entry.backStage = 0; // nothing left to see home
                dirty = true;
            }
            continue;
        }
        const Torrent &torrent = m_torrents->torrent(entry.hash);
        if (entry.useCopy) {
            if (followCopy(entry, torrent, fullUpdate, at))
                dirty = true;
            continue;
        }
        const QString save = SharedData::normalize(torrent.savePath);
        const bool moving = torrent.status.phase == TorrentPhase::Moving ||
                            (m_movingHint && m_movingHint(entry.hash));
        if (entry.step == Step::Moved) {
            // M15: what goes wrong with it in the next 24 h belongs to the job's record.
            const TorrentPhase phase = torrent.status.phase;
            if (entry.later.isEmpty() &&
                (phase == TorrentPhase::Errored || phase == TorrentPhase::Missing)) {
                entry.later = phase == TorrentPhase::Errored ? QStringLiteral("error")
                                                             : QStringLiteral("missingFiles");
                dirty = true;
            }
            continue;
        }
        if (save == entry.to && !moving) {
            landed(entry);
            ++landedNow;
            dirty = true;
            continue;
        }
        if (::omaseed::core::withServer(entry.step)) {
            if (moving) {
                entry.unsure = false;
                entry.quietPolls = 0;
                continue;
            }
            if (save != entry.from) {
                entry.step = Step::Elsewhere;
                dirty = true;
                continue;
            }
            // Not moving, not landed, no failure heard: is it still with the server? Not
            // after a restart (a full update), nor after kLostPolls quiet polls.
            if (!fullUpdate &&
                (entry.sentAt.secsTo(at) < kLostAfterSeconds || ++entry.quietPolls < kLostPolls))
                continue;
            entry.quietPolls = 0;
            if (entry.sends >= kMaxSends) {
                entry.step = Step::Failed;
                entry.reason =
                    tr("%1 didn't take it")
                        .arg(m_engineName.isEmpty() ? QStringLiteral("qBittorrent") : m_engineName);
                entry.causeKey = QStringLiteral("notTaken");
            } else {
                entry.step = Step::Waiting;
            }
            dirty = true;
            continue;
        }
        if (entry.step == Step::Waiting && !moving && save != entry.from) {
            entry.step = Step::Elsewhere; // its category moved it, or someone else did
            dirty = true;
        }
        if (entry.step == Step::Waiting && entry.sends == 0)
            entry.had = hadNow(torrent, entry.had);
    }

    // The one moving now: the first sent that hasn't landed and reads moving.
    const Entry *first = nullptr;
    for (const Entry &entry : std::as_const(m_entries)) {
        if (!::omaseed::core::withServer(entry.step))
            continue;
        const int row = m_torrents->indexOfHash(entry.hash);
        const bool moving =
            row >= 0 && (m_torrents->torrent(entry.hash).status.phase == TorrentPhase::Moving ||
                         (m_movingHint && m_movingHint(entry.hash)));
        if (moving && (first == nullptr || entry.sentAt < first->sentAt))
            first = &entry;
    }
    for (Entry &entry : m_entries) {
        if (!::omaseed::core::withServer(entry.step))
            continue;
        const Step step = &entry == first ? Step::Moving : Step::Queued;
        if (step == Step::Moving && entry.step != Step::Moving)
            entry.movingSince = at;
        if (entry.step != step) {
            entry.step = step;
            dirty = true;
        }
    }

    if (m_restored) {
        m_restored = false;
        m_landedWhileAway = landedNow;
        m_secondsAway = m_savedAt.isValid() ? std::max<qint64>(0, m_savedAt.secsTo(at)) : 0;
        dirty = true;
    }
    if (fullUpdate && m_state == State::Paused && m_pauseReason == PauseReason::Stuck)
        resume();

    checkStuck();
    if (landedNow > 0 && (m_state == State::Ending || m_state == State::Ended))
        rejoinTaken();
    settle();
    pump();
    if (dirty)
        touch();
    else
        Q_EMIT changed();
}

void MoveJob::checkStuck()
{
    if (m_state != State::Running || withServer() == 0)
        return;
    const Entry *now_ = nullptr;
    for (const Entry &entry : std::as_const(m_entries)) {
        if (entry.step == Step::Moving) {
            now_ = &entry;
            break;
        }
    }
    if (now_ == nullptr)
        return;
    const QDateTime at = now();
    sampleLive();
    QDateTime since = m_progressAt;
    if (now_->movingSince.isValid() && now_->movingSince > since)
        since = now_->movingSince;
    const qint64 limit = std::max(kStuckFloorSeconds, kStuckFactor * expected().count());
    if (since.isValid() && since.secsTo(at) > limit) {
        pause(PauseReason::Stuck);
        Q_EMIT pausedItself(PauseReason::Stuck);
    }
}

void MoveJob::settle()
{
    const int with = withServer();
    if (m_state == State::Pausing && with == 0) {
        setState(State::Paused);
    } else if (m_state == State::Ending && canEnd()) {
        finishEnded();
    } else if (m_state == State::Running && with == 0 && waiting() == 0 && copiesBusy() == 0 &&
               copiesGoingBack() == 0) {
        finishTorrents();
    }
}

void MoveJob::finishTorrents()
{
    if (m_carryLoose) {
        setState(State::Carrying);
        touch();
        Q_EMIT carryWanted();
        return;
    }
    m_endedAt = now();
    setState(State::Done);
    touch();
    Q_EMIT finished();
}

QStringList MoveJob::hashes() const
{
    QStringList out;
    for (const Entry &entry : m_entries) {
        if (sendable(entry.step) && entry.step != Step::Removed)
            out << entry.hash;
    }
    return out;
}

QHash<QString, QStringList> MoveJob::filesAlsoAt() const
{
    QHash<QString, QStringList> out;
    for (const Entry &entry : m_entries) {
        QStringList at;
        switch (entry.step) {
        case Step::Waiting:
            // Paused, the first of a pair may have landed with nobody having looked yet.
            if (entry.rejoins || isActive())
                at << entry.to;
            break;
        case Step::Queued:
        case Step::Moving:
        case Step::Pointing:
        case Step::Checking:
            at << entry.to;
            // A copy that checks short goes back to the one there (FT5).
            if (!entry.rejoins)
                at << entry.from;
            break;
        case Step::Short:
            if (entry.backStage != 0)
                at << entry.from;
            break;
        case Step::Failed:
            if (entry.rejoins)
                at << entry.to;
            break;
        default:
            break;
        }
        if (!at.isEmpty())
            out.insert(entry.hash, at);
    }
    return out;
}

int MoveJob::count(Step step) const
{
    return int(std::count_if(m_entries.cbegin(), m_entries.cend(), [step](const Entry &entry) {
        return entry.step == step;
    }));
}

int MoveJob::copiesGoingBack() const
{
    return int(std::count_if(m_entries.cbegin(), m_entries.cend(), [](const Entry &entry) {
        return entry.step == Step::Short && entry.backStage != 0;
    }));
}

int MoveJob::total() const
{
    return int(std::count_if(m_entries.cbegin(), m_entries.cend(), [](const Entry &entry) {
        return sendable(entry.step);
    }));
}

qint64 MoveJob::bytesTotal() const
{
    qint64 bytes = 0;
    for (const Entry &entry : m_entries) {
        // C61 FT2: a copy already there copies nothing.
        if (sendable(entry.step) && (!entry.useCopy || entry.rejoins) &&
            entry.step != Step::Removed && entry.step != Step::Elsewhere)
            bytes += entry.bytes;
    }
    return bytes;
}

qint64 MoveJob::bytesMoved() const
{
    qint64 bytes = 0;
    for (const Entry &entry : m_entries) {
        if (entry.step == Step::Moved)
            bytes += entry.bytes;
    }
    // L10: and what of the moving one is already at its target.
    return bytes + std::max<qint64>(0, liveBytes(m_liveHash));
}

int MoveJob::percent() const
{
    const qint64 all = bytesTotal();
    if (all <= 0)
        return total() > 0 ? (moved() + count(Step::Checked)) * 100 / total() : 0;
    return int(std::clamp<qint64>(bytesMoved() * 100 / all, 0, 100));
}

qint64 MoveJob::speed() const
{
    const QDateTime at = now();
    QDateTime from = at.addSecs(-kSpeedWindowSeconds);
    if (m_runningSince.isValid() && m_runningSince > from)
        from = m_runningSince;
    const qint64 span = from.secsTo(at);
    if (span <= 0)
        return 0;
    qint64 bytes = 0;
    for (const Entry &entry : m_entries) {
        if (entry.step == Step::Moved && entry.landedAt.isValid() && entry.landedAt >= from)
            bytes += entry.bytes;
    }
    // L10: the moving one's growth at its target, from its first reading.
    const qint64 grown = liveBytes(m_liveHash) >= 0 && m_liveFirstAt.isValid()
                             ? std::max<qint64>(0, m_liveBytes - m_liveFirstBytes)
                             : 0;
    if (bytes == 0 && grown > 0) {
        const qint64 since = m_liveFirstAt.secsTo(at);
        return since > 0 ? grown / since : 0;
    }
    return (bytes + grown) / span;
}

qint64 MoveJob::secondsLeft() const
{
    if (m_sameDrive)
        return -1;
    const qint64 rate = speed();
    if (rate <= 0)
        return -1;
    return (bytesTotal() - bytesMoved()) / rate;
}

std::chrono::seconds MoveJob::expected() const
{
    const qint64 rate = speed();
    if (rate <= 0)
        return std::chrono::seconds(0);
    for (const Entry &entry : m_entries) {
        if (entry.step == Step::Moving)
            return std::chrono::seconds(entry.bytes / rate);
    }
    return std::chrono::seconds(0);
}

QString MoveJob::current() const
{
    for (const Entry &entry : m_entries) {
        if (entry.step == Step::Moving)
            return entry.hash;
    }
    return {};
}

MoveJob::Summary MoveJob::summary() const
{
    Summary summary;
    summary.kind = kind();
    summary.title = title();
    summary.root = m_root;
    summary.newPath = m_newPath;
    summary.total = total();
    summary.moved = moved();
    summary.failed = failed();
    summary.leftOut = count(Step::LeftOut);
    summary.alreadyThere = count(Step::AlreadyThere);
    summary.removed = count(Step::Removed);
    summary.elsewhere = count(Step::Elsewhere);
    summary.notMoved = waiting() + withServer() + copiesBusy();
    summary.bytesMoved = bytesMoved();
    for (const Entry &entry : m_entries) {
        if (!entry.useCopy || entry.rejoins)
            continue;
        ++summary.copies;
        summary.copiesChecked += entry.step == Step::Checked ? 1 : 0;
        summary.copiesShort += entry.step == Step::Short ? 1 : 0;
        summary.copiesChecking += entry.step == Step::Checking ? 1 : 0;
        summary.bytesDeleted += std::max<qint64>(0, entry.deletedBytes);
    }
    summary.startedAt = m_startedAt;
    summary.endedAt = m_endedAt;
    summary.endedEarly = m_state == State::Ended;
    for (const Entry &entry : m_entries) {
        if (entry.step == Step::Failed)
            summary.failedHashes << entry.hash;
    }
    return summary;
}

QStringList MoveJob::addedDuring() const
{
    QStringList out;
    if (m_torrents.isNull() || m_root.isEmpty() || !m_startedAt.isValid())
        return out;
    QSet<QString> known;
    for (const Entry &entry : m_entries)
        known.insert(entry.hash);
    // #164 (a): only those qBittorrent added after the job started. A torrent's or a
    // selection's root is a save path other torrents share, and those were there before;
    // qBittorrent's added_on is in whole seconds, so the job's own second counts.
    const qint64 since = m_startedAt.toSecsSinceEpoch();
    for (int row = 0; row < m_torrents->count(); ++row) {
        const Torrent &torrent = m_torrents->torrentAt(row);
        if (!known.contains(torrent.hash) && torrent.addedOn.isValid() &&
            torrent.addedOn.toSecsSinceEpoch() >= since &&
            SharedData::isUnder(torrent.savePath, m_root))
            out << torrent.hash;
    }
    return out;
}

// ---- the file ---------------------------------------------------------------------------

void MoveJob::setRecordId(const QString &id)
{
    m_recordId = id;
    touch();
}

void MoveJob::touch()
{
    Q_EMIT changed();
    if (!m_filePath.isEmpty() && !m_saveTimer.isActive())
        m_saveTimer.start();
}

void MoveJob::saveNow()
{
    m_saveTimer.stop();
    save();
}

void MoveJob::save()
{
    if (m_filePath.isEmpty())
        return;
    if (m_state == State::Idle && m_queued.isEmpty()) {
        QFile::remove(m_filePath);
        return;
    }
    QDir().mkpath(QFileInfo(m_filePath).path());
    QSaveFile file(m_filePath);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(toJson()).toJson(QJsonDocument::Indented));
    file.commit();
}

QJsonObject MoveJob::toJson() const
{
    QJsonArray entries;
    for (const Entry &entry : m_entries) {
        QJsonObject json{{QStringLiteral("hash"), entry.hash},
                         {QStringLiteral("name"), entry.name},
                         {QStringLiteral("from"), entry.from},
                         {QStringLiteral("to"), entry.to},
                         {QStringLiteral("bytes"), entry.bytes},
                         {QStringLiteral("step"), keyOf(entry.step)},
                         {QStringLiteral("sends"), entry.sends}};
        if (entry.sharedBytes > 0)
            json.insert(QStringLiteral("sharedBytes"), entry.sharedBytes);
        if (entry.autoTmm)
            json.insert(QStringLiteral("autoTmm"), true);
        if (entry.wasRunning)
            json.insert(QStringLiteral("wasRunning"), true);
        if (entry.wasFailed)
            json.insert(QStringLiteral("wasFailed"), true);
        if (entry.had > 0 && (entry.step == Step::Waiting || entry.rejoins))
            json.insert(QStringLiteral("had"), entry.had);
        if (entry.rename)
            json.insert(QStringLiteral("rename"), true);
        if (!entry.drive.isEmpty())
            json.insert(QStringLiteral("drive"), entry.drive);
        if (entry.useCopy) {
            // DECISIONS C61 FT3 (#349): the noted sizes survive a quit.
            json.insert(QStringLiteral("useCopy"), true);
            json.insert(QStringLiteral("copyFiles"), filesJson(entry.copyFiles));
            json.insert(QStringLiteral("copyBytes"), entry.copyBytes);
            if (entry.keepSource)
                json.insert(QStringLiteral("keepSource"), true);
            if (entry.rejoins)
                json.insert(QStringLiteral("rejoins"), true);
            if (entry.startsItself)
                json.insert(QStringLiteral("startsItself"), true);
            if (!entry.sharedWith.isEmpty())
                json.insert(QStringLiteral("sharedWith"),
                            QJsonArray::fromStringList(entry.sharedWith));
            if (entry.checkedPercent >= 0)
                json.insert(QStringLiteral("checkedPercent"), entry.checkedPercent);
            if (entry.backStage != 0)
                json.insert(QStringLiteral("backStage"), entry.backStage);
            if (entry.deletedBytes >= 0)
                json.insert(QStringLiteral("deletedBytes"), entry.deletedBytes);
            if (entry.checkingAt.isValid())
                json.insert(QStringLiteral("checkingAt"), dateText(entry.checkingAt));
            // #407: 0 too, "none was seen": without the key it isn't known (fromJson).
            if (entry.step == Step::Checking || entry.step == Step::Checked) {
                json.insert(QStringLiteral("checkOwnPace"), entry.checkOwnPace);
                json.insert(QStringLiteral("checksCut"), entry.checksCut);
            }
            if (entry.ranUnknown)
                json.insert(QStringLiteral("ranUnknown"), true);
        }
        const auto put = [&json](const char *key, const QString &value) {
            if (!value.isEmpty())
                json.insert(QLatin1String(key), value);
        };
        put("reason", entry.reason);
        put("causeKey", entry.causeKey);
        put("line", entry.line);
        put("why", entry.why);
        put("found", entry.found);
        put("later", entry.later);
        put("sentAt", dateText(entry.sentAt));
        put("movingSince", dateText(entry.movingSince));
        put("landedAt", dateText(entry.landedAt));
        entries.append(json);
    }
    QJsonArray queued;
    for (const QJsonObject &plan : m_queued)
        queued.append(plan);
    return {{QStringLiteral("version"), kFileVersion},
            {QStringLiteral("server"), m_serverId},
            {QStringLiteral("spec"), m_spec},
            {QStringLiteral("recordId"), m_recordId},
            {QStringLiteral("shown"), m_shown},
            {QStringLiteral("state"), keyOf(m_state)},
            {QStringLiteral("pauseReason"), keyOf(m_pauseReason)},
            {QStringLiteral("root"), m_root},
            {QStringLiteral("newPath"), m_newPath},
            {QStringLiteral("sameDrive"), m_sameDrive},
            {QStringLiteral("carryLoose"), m_carryLoose},
            {QStringLiteral("looseBytes"), m_looseBytes},
            {QStringLiteral("carried"), m_carried},
            {QStringLiteral("stayed"), m_stayed},
            {QStringLiteral("probeDone"), m_probeDone},
            {QStringLiteral("startedAt"), dateText(m_startedAt)},
            {QStringLiteral("endedAt"), dateText(m_endedAt)},
            {QStringLiteral("lastLandedAt"), dateText(m_lastLandedAt)},
            {QStringLiteral("savedAt"), dateText(now())},
            {QStringLiteral("entries"), entries},
            {QStringLiteral("queued"), queued}};
}

bool MoveJob::fromJson(const QJsonObject &json)
{
    if (json.value(QStringLiteral("version")).toInt() != kFileVersion)
        return false;
    const State state = valueOf(json.value(QStringLiteral("state")), State::Idle);
    m_queued.clear();
    for (const QJsonValue &plan : json.value(QStringLiteral("queued")).toArray())
        m_queued << plan.toObject();
    if (state == State::Idle && m_queued.isEmpty())
        return false;

    m_serverId = json.value(QStringLiteral("server")).toString();
    m_spec = json.value(QStringLiteral("spec")).toObject();
    m_recordId = json.value(QStringLiteral("recordId")).toString();
    m_root = json.value(QStringLiteral("root")).toString();
    m_newPath = json.value(QStringLiteral("newPath")).toString();
    m_sameDrive = json.value(QStringLiteral("sameDrive")).toBool();
    m_carryLoose = json.value(QStringLiteral("carryLoose")).toBool();
    m_looseBytes = json.value(QStringLiteral("looseBytes")).toInteger();
    m_carried = json.value(QStringLiteral("carried")).toInt(-1);
    m_stayed = json.value(QStringLiteral("stayed")).toInt(-1);
    m_probeDone = json.value(QStringLiteral("probeDone")).toBool();
    m_startedAt = dateOf(json.value(QStringLiteral("startedAt")));
    m_endedAt = dateOf(json.value(QStringLiteral("endedAt")));
    m_lastLandedAt = dateOf(json.value(QStringLiteral("lastLandedAt")));
    m_savedAt = dateOf(json.value(QStringLiteral("savedAt")));
    m_pauseReason = valueOf(json.value(QStringLiteral("pauseReason")), PauseReason::None);
    m_entries.clear();
    for (const QJsonValue &value : json.value(QStringLiteral("entries")).toArray()) {
        const QJsonObject item = value.toObject();
        Entry entry;
        entry.hash = item.value(QStringLiteral("hash")).toString();
        entry.name = item.value(QStringLiteral("name")).toString();
        entry.from = item.value(QStringLiteral("from")).toString();
        entry.to = item.value(QStringLiteral("to")).toString();
        entry.bytes = item.value(QStringLiteral("bytes")).toInteger();
        entry.sharedBytes = item.value(QStringLiteral("sharedBytes")).toInteger();
        entry.step = valueOf(item.value(QStringLiteral("step")), Step::Waiting);
        entry.sends = item.value(QStringLiteral("sends")).toInt();
        entry.reason = item.value(QStringLiteral("reason")).toString();
        entry.causeKey = item.value(QStringLiteral("causeKey")).toString();
        entry.line = item.value(QStringLiteral("line")).toString();
        entry.why = item.value(QStringLiteral("why")).toString();
        entry.found = item.value(QStringLiteral("found")).toString();
        entry.later = item.value(QStringLiteral("later")).toString();
        entry.autoTmm = item.value(QStringLiteral("autoTmm")).toBool();
        entry.wasRunning = item.value(QStringLiteral("wasRunning")).toBool();
        entry.wasFailed = item.value(QStringLiteral("wasFailed")).toBool();
        entry.had = item.value(QStringLiteral("had")).toDouble(-1);
        entry.rename = item.value(QStringLiteral("rename")).toBool();
        entry.drive = item.value(QStringLiteral("drive")).toString();
        entry.sentAt = dateOf(item.value(QStringLiteral("sentAt")));
        entry.movingSince = dateOf(item.value(QStringLiteral("movingSince")));
        entry.landedAt = dateOf(item.value(QStringLiteral("landedAt")));
        entry.useCopy = item.value(QStringLiteral("useCopy")).toBool();
        if (entry.useCopy) {
            entry.copyFiles = filesOf(item.value(QStringLiteral("copyFiles")));
            entry.copyBytes = item.value(QStringLiteral("copyBytes")).toInteger();
            entry.keepSource = item.value(QStringLiteral("keepSource")).toBool();
            entry.rejoins = item.value(QStringLiteral("rejoins")).toBool();
            entry.startsItself = item.value(QStringLiteral("startsItself")).toBool();
            entry.sharedWith = item.value(QStringLiteral("sharedWith")).toVariant().toStringList();
            entry.checkedPercent = item.value(QStringLiteral("checkedPercent")).toInt(-1);
            entry.backStage = item.value(QStringLiteral("backStage")).toInt();
            entry.deletedBytes = item.value(QStringLiteral("deletedBytes")).toInteger(-1);
            entry.checkingAt = dateOf(item.value(QStringLiteral("checkingAt")));
            entry.ranUnknown = item.value(QStringLiteral("ranUnknown")).toBool();
            if (entry.step == Step::Checking || entry.step == Step::Checked) {
                entry.checkOwnPace =
                    item.value(QStringLiteral("checkOwnPace")).toDouble(kPaceNotKept);
                entry.checksCut = item.value(QStringLiteral("checksCut")).toInt();
                entry.checkPaceOld = entry.checkOwnPace > kPaceNotKept && entry.checksCut == 0;
            }
        }
        m_entries << entry;
    }

    State next = state;
    if (state == State::Pausing)
        next = State::Paused; // what was with the server finished, or the polls will say
    // J5: "pause and quit" means the rest wait until omaseed runs again; it runs again.
    if (next == State::Paused && m_pauseReason == PauseReason::Quit) {
        next = State::Running;
        m_pauseReason = PauseReason::None;
    }
    const QDateTime at = now();
    m_runningSince = at;
    m_progressAt = at; // a long absence is not "stuck"
    m_restored = true;
    m_state = next;
    // L6: a job still going after a restart has been at it a while: it shows. A quiet one
    // that had ended unseen stays unseen.
    m_shown = json.value(QStringLiteral("shown")).toBool() || isActive();
    updateLiveTimer();
    Q_EMIT stateChanged();
    Q_EMIT changed();
    if (m_state == State::Idle && !m_queued.isEmpty())
        startNext();
    return true;
}

bool MoveJob::restore()
{
    if (m_filePath.isEmpty())
        return false;
    QFile file(m_filePath);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    file.close();
    if (!document.isObject()) {
        // The moves that waited are only in there: the next job must not write over it (#394).
        const QString kept = keepAside(m_filePath);
        qWarning().noquote() << QStringLiteral("moves: %1 could not be read; it is kept as %2")
                                    .arg(m_filePath, kept.isEmpty() ? m_filePath : kept);
        return false;
    }
    return fromJson(document.object());
}

} // namespace omaseed::core
