#include "integration/Theme.hpp"
#include "integration/ThemeReader.hpp"
#include "integration/UserSkins.hpp"
#include "ui/app/App.hpp"
#include "ui/i18n/Translations.hpp"

#include "OwnClock.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QQmlContext>
#include <QQmlEngine>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtQuickTest>

#include <memory>

namespace {

/// The Agents row's link the skill (#286) writes links under $HOME. ctest points it at the
/// build's qml-env; run directly, a run would link into the person's ~/.claude and ~/.agents,
/// so a home outside the build tree is pointed at the tests' own here, before anything reads
/// it (as tests/OffscreenDefault.cpp does for the XDG homes).
const bool homeInsideBuild = [] {
    if (!qgetenv("HOME").startsWith(QByteArrayLiteral(OMASEED_TEST_BUILD_DIR)))
        qputenv("HOME", QByteArrayLiteral(OMASEED_TEST_XDG_DIR "/home"));
    // #288 (DECISIONS C49): the built-in layout, its edits in memory, as ctest pins it; a run
    // outside ctest too.
    if (!qEnvironmentVariableIsSet("OMASEED_LAYOUT"))
        qputenv("OMASEED_LAYOUT", "omarchy");
    return true;
}();

} // namespace

/// Files on disk for the QML tests, as `TestFiles` (a context property): a private temporary
/// folder, gone when the run ends, and a way to put a file in it. #64's rename guard reads a
/// real folder.
class TestFiles : public QObject
{
    Q_OBJECT

public:
    Q_INVOKABLE QString folder() const { return m_dir.path(); }

    /// Writes `text` to `relativePath` under folder(), making its folders; whether it worked.
    Q_INVOKABLE bool write(const QString &relativePath, const QString &text)
    {
        return m_dir.isValid() && writeFile(m_dir.filePath(relativePath), text);
    }

    /// Writes `text` to `relativePath` under the config home, making its folders; whether it
    /// worked. The config home is the harness's: ctest gives each file its own empty one
    /// (tests/qml/CMakeLists.txt, #195), a direct run the build's (tests/OffscreenDefault.cpp).
    /// For a test that needs a file a used install has, such as omaseed/state.json.
    Q_INVOKABLE bool writeConfig(const QString &relativePath, const QString &text)
    {
        const QString home =
            QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
        if (!home.startsWith(QStringLiteral(OMASEED_TEST_BUILD_DIR)))
            return false;
        return writeFile(home + QLatin1Char('/') + relativePath, text);
    }

    /// What `relativePath` under folder() holds, or "" when it can't be read.
    Q_INVOKABLE QString read(const QString &relativePath) const
    {
        QFile file(m_dir.filePath(relativePath));
        return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
    }

    /// Removes `relativePath` under folder(); whether it is gone.
    Q_INVOKABLE bool remove(const QString &relativePath)
    {
        const QString path = m_dir.filePath(relativePath);
        return !QFileInfo::exists(path) || QFile::remove(path);
    }

private:
    static bool writeFile(const QString &path, const QString &text)
    {
        if (!QDir().mkpath(QFileInfo(path).path()))
            return false;
        QFile file(path);
        const QByteArray bytes = text.toUtf8();
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
    }

    QTemporaryDir m_dir;
};

/// The base size every Theme in the run reads, as `TestTheme` (a context property): the
/// Appearance pane's override, without the App that applies it in the real launch (#156);
/// the skin choice likewise.
/// A test that moves it puts it back to 0, the shell's own (12, the harness's empty XDG).
class TestTheme : public QObject
{
    Q_OBJECT

public:
    explicit TestTheme(omaseed::integration::ThemeReader *reader)
        : m_reader(reader)
    {}

    Q_INVOKABLE void setBaseSize(int pixels) { m_reader->setBaseSizeOverride(pixels); }
    /// Appearance's skin choice as App hands it to the reader (#171). A test that moves it
    /// puts it back to "omarchy".
    Q_INVOKABLE void setSkinChoice(const QString &choice) { m_reader->setSkinChoice(choice); }

    /// Hands `app` (the QML `App`) the reader as main() does, so App.userSkins lists the
    /// harness's skins folder and App.skinChoice repaints at once (C37 U1); null takes it
    /// back. A test that attaches detaches before it ends.
    Q_INVOKABLE void attach(QObject *app, bool on)
    {
        if (auto *target = qobject_cast<omaseed::app::App *>(app))
            target->attachTheme(on ? m_reader : nullptr);
    }

    /// Writes `text` as the person's skin `name` (`<config home>/omaseed/skins/<name>/
    /// skin.json`, the harness's own XDG), making its folder; whether it worked.
    Q_INVOKABLE bool writeSkin(const QString &name, const QString &text)
    {
        const QString dir = skinsDir() + QLatin1Char('/') + name;
        QFile file(dir + QStringLiteral("/skin.json"));
        const QByteArray bytes = text.toUtf8();
        return QDir().mkpath(dir) && file.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
               file.write(bytes) == bytes.size();
    }

    /// Removes the person's skin `name`, its folder and all; whether it is gone.
    Q_INVOKABLE bool removeSkin(const QString &name)
    {
        QDir dir(skinsDir() + QLatin1Char('/') + name);
        return !dir.exists() || dir.removeRecursively();
    }

    /// How many skins the reader lists now, for a test waiting out the watch's debounce.
    Q_INVOKABLE int userSkinCount() const
    {
        return m_reader->userSkins() ? int(m_reader->userSkins()->skins().size()) : -1;
    }

private:
    QString skinsDir() const
    {
        return m_reader->userSkins()
                   ? m_reader->userSkins()->dir()
                   : omaseed::integration::ThemeReader::Paths::fromEnvironment().skinsDir;
    }

    omaseed::integration::ThemeReader *m_reader;
};

/// tests/OwnClock.hpp's clock, as `TestClock` (a context property): for a time limit that a
/// loaded machine's wait for a CPU should not trip (#355). Read on the GUI thread, as QML is.
class TestClock : public QObject
{
    Q_OBJECT

public:
    /// Milliseconds; only the difference of two readings means anything.
    Q_INVOKABLE double now() const { return ownclock::nowMs(); }
};

/// Hook for the QML test engine: hands each test file's engine the TestFiles, TestTheme and
/// TestClock above. The reader is the one every engine's Theme binds to, as main() wires its own.
class Setup : public QObject
{
    Q_OBJECT

public slots:
    void applicationAvailable()
    {
        // The app's English catalogue (C41, #197), so a `%n` string reads as people see it.
        omaseed::i18n::installTranslations(QCoreApplication::instance());
        m_reader = std::make_unique<omaseed::integration::ThemeReader>();
        m_theme = std::make_unique<TestTheme>(m_reader.get());
        omaseed::integration::Theme::setDefaultReader(m_reader.get());
    }

    void qmlEngineAvailable(QQmlEngine *engine)
    {
        engine->rootContext()->setContextProperty(QStringLiteral("TestFiles"), &m_files);
        engine->rootContext()->setContextProperty(QStringLiteral("TestTheme"), m_theme.get());
        engine->rootContext()->setContextProperty(QStringLiteral("TestClock"), &m_clock);
    }

    void cleanupTestCase() { omaseed::integration::Theme::setDefaultReader(nullptr); }

private:
    TestFiles m_files;
    TestClock m_clock;
    std::unique_ptr<omaseed::integration::ThemeReader> m_reader;
    std::unique_ptr<TestTheme> m_theme;
};

QUICK_TEST_MAIN_WITH_SETUP(omaseed_qml, Setup)

#include "tst_qml.moc"
