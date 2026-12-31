// SPDX-License-Identifier: GPL-3.0-or-later
// The search of the desktop finds the events: the real service, started by a bus of its own, with a window that is made up.
#include "answers.h"

#include <KRunner/ResultsModel>
#include <KRunner/RunnerManager>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMetaType>
#include <QDBusReply>
#include <QDBusVirtualObject>
#include <QDate>
#include <QDir>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <signal.h>

using namespace Qt::StringLiterals;

static const QString App = u"lu.waldrich.Calendar"_s, Krunner = u"org.kde.krunner1"_s;

static QDBusMessage ask(const QString &path, const QString &interface, const QString &method, const QVariantList &arguments)
{
    auto message = QDBusMessage::createMethodCall(App, path, interface, method);
    message.setArguments(arguments);
    return QDBusConnection::sessionBus().call(message);
}
static auto match(const QString &query) { return QDBusReply<QList<RemoteMatch>>(ask(u"/runner"_s, Krunner, u"Match"_s, {query})).value(); }
static void run(const QString &id, const QString &action = {}) { ask(u"/runner"_s, Krunner, u"Run"_s, {id, action}); }
static QStringList titles(const QList<RemoteMatch> &found)
{
    QStringList out;
    for (const auto &one : found)
        out << std::get<1>(one);
    return out;
}

// The window, as far as it is asked here.
class Window : public QDBusVirtualObject
{
public:
    QStringList asked;
    QString introspect(const QString &) const override { return {}; }
    bool handleMessage(const QDBusMessage &message, const QDBusConnection &) override
    {
        QStringList words{message.member()};
        for (const QVariant &one : message.arguments())
            words << one.toString();
        asked << words.join(u' ');
        return true;
    }
};

class TestAnswers : public QObject
{
    Q_OBJECT
    Window m_window;

    static QString in(int days, const QString &time = {}) { return QDate::currentDate().addDays(days).toString(Qt::ISODate) + (time.isEmpty() ? QString() : u'T' + time); }
    static void save(const QJsonObject &fields)
    {
        const auto said = ask(u"/Calendar"_s, App, u"Save"_s, {QString::fromUtf8(QJsonDocument(fields).toJson())});
        QVERIFY2(said.type() == QDBusMessage::ReplyMessage, qPrintable(said.errorMessage()));
    }

private Q_SLOTS:
    void initTestCase()
    {
        qDBusRegisterMetaType<RemoteMatch>();
        qDBusRegisterMetaType<QList<RemoteMatch>>();
        auto bus = QDBusConnection::sessionBus();
        QVERIFY(bus.registerVirtualObject(u"/Window"_s, &m_window) && bus.registerService(App + u".Window"_s));
    }
    void krunner()
    {
        KRunner::ResultsModel model;
        model.runnerManager()->setAllowedRunners({App});
        const auto find = [&](const QString &query) {
            model.setQueryString(query);
            return QTest::qWaitFor([&] { return !model.querying(); }, 10'000);
        };
        QVERIFY(find(u"d"_s));
        QVERIFY(!QDBusConnection::sessionBus().interface()->isServiceRegistered(App)); // nothing runs before there is something to answer
        save({{u"title"_s, u"Dentist, again"_s}, {u"start"_s, in(9, u"09:30"_s)}, {u"end"_s, in(9, u"10:00"_s)}});
        save({{u"title"_s, u"Call the dentist"_s}, {u"start"_s, in(2, u"09:30"_s)}, {u"end"_s, in(2, u"10:00"_s)}, {u"place"_s, u"Praça Açaí"_s}, {u"notes"_s, u"about the invoice"_s}});
        save({{u"title"_s, u"Dentist, before"_s}, {u"start"_s, in(-9)}, {u"end"_s, in(-9)}, {u"allDay"_s, true}});
        QVERIFY(find(u"dentist"_s));
        QCOMPARE(model.rowCount(), 3);
        const auto best = model.getQueryMatch(model.index(0, 0));
        QCOMPARE(best.text(), u"Call the dentist"_s); // the next one
        const QDate day = QDate::currentDate().addDays(2);
        QCOMPARE(best.subtext(), QLocale().toString(day, day.year() == QDate::currentDate().year() ? u"ddd d MMM"_s : u"d MMM yyyy"_s) + u' ' + QLocale().toString(QTime(9, 30), QLocale::ShortFormat) + u" · Praça Açaí"_s);
        QCOMPARE(model.getQueryMatch(model.index(1, 0)).text(), u"Dentist, again"_s);
        QCOMPARE(best.matchCategory(), u"Calendar"_s);
        model.run(model.index(0, 0));
        QTRY_VERIFY(!m_window.asked.isEmpty() && m_window.asked.last().startsWith(u"Show "_s));
    }
    void byTitleAndPlace()
    {
        QCOMPARE(titles(match(u"acai praca"_s)), QStringList(u"Call the dentist"_s));
        QCOMPARE(match(u"invoice"_s).size(), 0); // only in the notes
        QCOMPARE(match(u"dentist invoice"_s).size(), 0);
        QCOMPARE(match(u" d "_s).size(), 0);
        for (int i = 0; i < 7; ++i)
            save({{u"title"_s, u"Many"_s}, {u"start"_s, in(i)}, {u"end"_s, in(i)}, {u"allDay"_s, true}});
        QCOMPARE(match(u"many"_s).size(), 5);
    }
    void open()
    {
        const QString id = std::get<0>(match(u"again"_s).value(0));
        ask(u"/runner"_s, Krunner, u"SetActivationToken"_s, {u"token"_s});
        m_window.asked.clear();
        run(id);
        QTRY_COMPARE(m_window.asked, (QStringList{u"Token token"_s, u"Show "_s + QString(id).replace(u'/', u' ')}));
        run(u"999/x"_s);
        run(u"rubbish"_s);
        QTest::qWait(200);
        QCOMPARE(m_window.asked.size(), 2);
    }
    void cleanupTestCase() { ::kill(QDBusConnection::sessionBus().interface()->servicePid(App), SIGTERM); }
};

int main(int argc, char *argv[])
{
    if (!qEnvironmentVariableIsSet("ANSWERS_HOME")) {
        QTemporaryDir home; // nothing of the person who runs this is read or written
        const auto put = [&](const QString &from, const QString &folder) {
            QFile in(from), out(home.filePath(folder) + from.section(u'/', -1));
            if (!QDir(home.path()).mkpath(folder) || !in.open(QIODevice::ReadOnly) || !out.open(QIODevice::WriteOnly))
                qFatal("%s can't be copied", qPrintable(from));
            out.write(in.readAll().replace(BIN_DIR "/", BUILD_DIR "/")); // the program that was just built
        };
        put(QStringLiteral(BUILD_DIR "/lu.waldrich.Calendar.service"), u"data/dbus-1/services/"_s);
        put(QStringLiteral(BUILD_DIR "/krunner/lu.waldrich.Calendar.desktop"), u"data/krunner/dbusplugins/"_s);
        QDir(home.path()).mkdir(u"run"_s, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        for (const auto &[name, folder] : {std::pair("HOME", ""), {"XDG_CONFIG_HOME", "/config"}, {"XDG_DATA_HOME", "/data"}, {"XDG_STATE_HOME", "/state"}, {"XDG_CACHE_HOME", "/cache"}, {"XDG_RUNTIME_DIR", "/run"}, {"XDG_DATA_DIRS", "/none"}, {"ANSWERS_HOME", ""}})
            qputenv(name, home.path().toUtf8() + folder);
        qputenv("DBUS_SYSTEM_BUS_ADDRESS", "unix:path=/nonexistent");
        qputenv("QT_QPA_PLATFORM", "offscreen");
        QStringList arguments{u"--"_s};
        for (int i = 0; i < argc; ++i)
            arguments << QString::fromLocal8Bit(argv[i]);
        return QProcess::execute(u"dbus-run-session"_s, arguments);
    }
    QGuiApplication app(argc, argv);
    TestAnswers test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_answers.moc"
