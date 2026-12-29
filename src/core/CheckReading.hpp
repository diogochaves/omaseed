#pragma once

// CheckReading — did a torrent's check read its files to the end? (DECISIONS C61 FT5, #379, #407.)
//
// An engine says the same after a check that passed and after one that was cut (stopped, or its
// daemon restarted), so what the polls saw of it tells them apart: its pace, against what it still
// had to read. MoveJob holds one per copy already there, CheckedStart one per torrent it starts
// once checked.

#include "core/Torrent.hpp"

#include <QDateTime>
#include <QtTypes>

namespace omaseed::core {

class TorrentModel;

struct CheckReading
{
    /// A check that reads the same for this long never ends (Deluge's hang, research/294-locate
    /// (5)).
    static constexpr qint64 kCheckStuckSeconds = 30 * 60;
    /// DECISIONS C61 FT3: a recheck taken but never seen running is done after this many polls (a
    /// small one can start and end between two), as the window's rechecks after a move do.
    static constexpr int kCheckQuietPolls = 4;
    /// A check that left early, or too early to tell, is asked again this many times.
    static constexpr int kCheckRepeats = 3;

    bool checkSeen = false; ///< the recheck was seen running, not only queued (not saved)
    // #379: whether the check ended or was cut, told by its pace (checkEnded).
    // Not saved: a resume asks the check again. But checkOwnPace and checksCut (#407): a
    // check cut before omaseed stopped is no more to be believed after it.
    double checkRead = -1;     ///< how far it had read when last seen running
    QDateTime checkReadAt;     ///< when that was
    double checkPace = 0;      ///< the fastest seen, of the whole per ms
    bool checkPaced = false;   ///< seen running at two polls, so that pace is its own
    QDateTime checkQuietAt;    ///< the ask, or the last poll it wasn't running in
    qint64 checkGapMs = 0;     ///< the longest between two polls, none seeing it run
    bool checkUnseen = false;  ///< the check before this one was never seen running
    bool checkCutOnce = false; ///< the check before this one was cut, seen running once
    /// The fastest of any check seen at two polls, this one too. Saved, from the first one
    /// on: a journal without it (an omaseed before #407) reads as the slowest there is, and
    /// no check is then believed unseen.
    double checkOwnPace = 0;
    /// checkOwnPace is from before omaseed was last started, no check was cut by then, and none was
    /// seen at its pace since. The disk was cold then, and its files may be in memory now: a check
    /// too fast for that pace is no proof of a cut (DECISIONS C86 CK2).
    bool checkPaceOld = false;
    int checksCut = 0;      ///< checks that left early, or too early to tell (saved)
    bool checkLost = false; ///< the server was lost since it was asked
    /// The stuck clock (#330's B2): the reading last taken while it checks, and when it
    /// last changed. Not saved: a resume asks it again.
    double checkProgress = -1;
    QDateTime checkChangedAt;
    int checkPolls = 0; ///< polls since the recheck was asked, none seen (not saved)
    /// Somebody stopped a check that omaseed asked (noteCut), or may have: what the last one cut,
    /// seen running once, still had to read, and the time since it was. A person's stop holds
    /// (DECISIONS C88 PE1), so what was stopped so isn't started. checkHalted is saved.
    bool checkHalted = false;
    double cutLeft = 0;
    qint64 cutMs = 0;
    /// The recheck's answer: 0 none yet, 1 taken, -1 none to trust, asked again (not saved).
    int checkAnswer = 0;

    static bool checking(TorrentPhase phase);
    /// How far the running check has read: Transmission says it apart from `progress`.
    static double readingOf(const Torrent &torrent);
    /// How far every check on the server has read, added up: one queued behind another reads
    /// nothing, so its stuck clock stands only when none of them reads on.
    static double readingOfAll(const TorrentModel &torrents);

    /// Transmission's error of a torrent asked to start while its files were gone. It still starts
    /// it by itself once a check has read files there, whatever they read, a stop or not
    /// (research/415-point-in-error). It forgets that only by a start and a stop, the check after
    /// that stop has landed (DECISIONS C88 PE1).
    static bool startsByItself(const Torrent &torrent);

    /// The check is asked (again) now: nothing read of the one before counts.
    void askCheck(const QDateTime &at);
    /// One poll of a check: how far it has read, or that it only waits.
    void noteCheck(const Torrent &torrent, const QDateTime &at);
    /// A poll that doesn't show it checking. The engine keeps the old progress until its check
    /// (research/294-locate (2)): false until the check was seen, or was taken and then quiet for
    /// a while.
    bool checkSettled(const QDateTime &at);
    /// No longer checking: whether it read to its end, as far as the polls can tell.
    bool checkEnded(const Torrent &torrent, const QDateTime &at) const;
    /// The same with `pace` as the fastest one known, 0 for none.
    bool checkEndedAt(double pace, const Torrent &torrent, const QDateTime &at) const;
    /// It left early with the server never lost: stopped by somebody when its own pace says that it
    /// had far to go. One seen only once is judged by the next check's pace (halted()).
    void noteCut(const QDateTime &at);
    /// A check was stopped by somebody, as far as the paces seen can tell.
    bool halted() const;
    /// It was cut, or can't be told: true while it is to be asked again.
    bool checkAgain();
    /// The stuck clock, with `read` as this poll's reading: true once it has stood still for
    /// kCheckStuckSeconds.
    bool checkStuck(double read, const QDateTime &at);
};

} // namespace omaseed::core
