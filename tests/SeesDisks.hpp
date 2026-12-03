#pragma once

// SeesDisks — for a test whose fake server's folders are this machine's (a temporary folder):
// the free space this machine reads agrees with the server's, so App's probe sees the server's
// disks (C14 E11) and reads them at the server's own paths. Also a file of `size` bytes.

#include "core/FreeSpace.hpp"
#include "core/GlobalState.hpp"
#include "core/SyncEngine.hpp"
#include "ui/app/App.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTest>

namespace seesdisks {

/// True once the probe sees the disks (the server's free space must be known by then).
inline bool seeTheDisks(omaseed::app::App &app)
{
    if (!QTest::qWaitFor([&app]() { return app.engine()->globalState()->freeSpaceOnDisk() > 0; },
                         5000))
        return false;
    const qint64 free = app.engine()->globalState()->freeSpaceOnDisk();
    app.setStorageReaderForTests([free](const QString &) {
        omaseed::core::StorageReading reading;
        reading.valid = true;
        reading.exists = true;
        reading.bytesFree = free;
        reading.bytesTotal = free * 2;
        reading.rootPath = QStringLiteral("/");
        return reading;
    });
    return QTest::qWaitFor([&app]() { return app.freeSpaceProbe().seesServerDisks(); }, 5000);
}

inline bool writeFile(const QString &path, qint64 size)
{
    if (!QDir().mkpath(QFileInfo(path).path()))
        return false;
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(QByteArray(size, 'x')) == size;
}

} // namespace seesdisks
