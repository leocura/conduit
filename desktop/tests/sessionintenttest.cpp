/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include <QTest>

#include <plugins/audiostream/sessionintent.h>

/**
 * Phase B's core decision, on its own: what "the user still wants this" means, what revokes it, and
 * what a daemon restart does to it that a dropped Wi-Fi link must not.
 */
class TestSessionIntent : public QObject
{
    Q_OBJECT

private:
    static QString toPeer()
    {
        return QStringLiteral("to-peer");
    }
    static QString fromPeer()
    {
        return QStringLiteral("from-peer");
    }
    static QString epochA()
    {
        return QStringLiteral("epoch-a");
    }
    static QString epochB()
    {
        return QStringLiteral("epoch-b");
    }

private Q_SLOTS:
    void testDirectionsAreIndependent()
    {
        SessionIntents intents;
        intents.set(toPeer(), SessionIntents::Origin::User, epochA());

        QVERIFY(intents.isActive(toPeer()));
        QVERIFY(!intents.isActive(fromPeer()));
        QCOMPARE(intents.activeDirections(), QStringList{toPeer()});

        intents.set(fromPeer(), SessionIntents::Origin::AutoStart, epochA());
        QCOMPARE(intents.activeDirections(), QStringList({fromPeer(), toPeer()}));

        intents.clear(toPeer());
        QVERIFY(!intents.isActive(toPeer()));
        QVERIFY(intents.isActive(fromPeer()));
    }

    /** A link that dropped and came back is the same daemon, so the wish is still live. */
    void testIntentSurvivesWithinOneDaemon()
    {
        SessionIntents saved;
        saved.set(toPeer(), SessionIntents::Origin::User, epochA());
        const QString serialized = saved.serialized(toPeer());
        QVERIFY(!serialized.isEmpty());

        // What the plugin does when it is rebuilt by the link coming back.
        SessionIntents restored;
        restored.restore(toPeer(), serialized, epochA());

        QVERIFY(restored.isActive(toPeer()));
        QCOMPARE(restored.origin(toPeer()), SessionIntents::Origin::User);
    }

    /** A daemon restart is not a drop, and resuming somebody's audio across one is a surprise. */
    void testIntentDoesNotSurviveADaemonRestart()
    {
        SessionIntents saved;
        saved.set(toPeer(), SessionIntents::Origin::User, epochA());

        SessionIntents restored;
        restored.restore(toPeer(), saved.serialized(toPeer()), epochB());

        QVERIFY(!restored.isActive(toPeer()));
    }

    void testOriginSurvivesTheRoundTrip()
    {
        SessionIntents saved;
        saved.set(fromPeer(), SessionIntents::Origin::AutoStart, epochA());

        SessionIntents restored;
        restored.restore(fromPeer(), saved.serialized(fromPeer()), epochA());

        QVERIFY(restored.isActive(fromPeer()));
        QCOMPARE(restored.origin(fromPeer()), SessionIntents::Origin::AutoStart);
    }

    void testRestoringRubbishIsNotAnIntent()
    {
        SessionIntents intents;
        intents.restore(toPeer(), QString(), epochA());
        intents.restore(toPeer(), QStringLiteral("user"), epochA());
        intents.restore(toPeer(), QStringLiteral(":epoch-a"), epochA());
        QVERIFY(!intents.isActive(toPeer()));
    }

    /** An empty serialisation is what clears the setting on disk. */
    void testNoIntentSerialisesToNothing()
    {
        SessionIntents intents;
        QVERIFY(intents.serialized(toPeer()).isEmpty());
    }

    /** The peer said do not come back. Arguing with it four more times is not recovery. */
    void testTerminalReasonClearsIntentImmediately()
    {
        const QStringList terminal{QStringLiteral("user-stopped"),
                                   QStringLiteral("no-audio-device"),
                                   QStringLiteral("denied"),
                                   QStringLiteral("unsupported-codec")};

        for (const QString &reason : terminal) {
            SessionIntents intents;
            intents.set(toPeer(), SessionIntents::Origin::User, epochA());
            QCOMPARE(intents.noteFailure(toPeer(), reason), SessionIntents::Recovery::GiveUp);
            QVERIFY2(!intents.isActive(toPeer()), qPrintable(reason));
        }
    }

    /**
     * device-disconnected is explicitly not terminal: it names the path Phase B exists to make
     * survivable, and in practice it barely arrives at all, because the packet carrying it travels
     * over the link that just died.
     */
    void testLinkShapedReasonsAreRecoverable()
    {
        const QStringList recoverable{QStringLiteral("device-disconnected"),
                                      QStringLiteral("transport-failed"),
                                      QStringLiteral("error"),
                                      QStringLiteral("busy"),
                                      QStringLiteral("no-transport"),
                                      QString()};

        for (const QString &reason : recoverable) {
            SessionIntents intents;
            intents.set(toPeer(), SessionIntents::Origin::User, epochA());
            QCOMPARE(intents.noteFailure(toPeer(), reason), SessionIntents::Recovery::RetryAfter);
            QVERIFY2(intents.isActive(toPeer()), qPrintable(reason));
        }
    }

    void testBudgetIsFourAttemptsThenTerminal()
    {
        SessionIntents intents;
        intents.set(toPeer(), SessionIntents::Origin::User, epochA());

        const QList<int> expectedBackoff{1000, 2000, 5000, 10000};
        for (int attempt = 0; attempt < expectedBackoff.size(); ++attempt) {
            QCOMPARE(intents.noteFailure(toPeer(), QStringLiteral("transport-failed")), SessionIntents::Recovery::RetryAfter);
            QCOMPARE(intents.backoffMs(toPeer()), expectedBackoff.at(attempt));
        }

        QCOMPARE(intents.noteFailure(toPeer(), QStringLiteral("transport-failed")), SessionIntents::Recovery::GiveUp);
        QVERIFY(!intents.isActive(toPeer()));
    }

    /** A link that flaps four times over an evening must not give up on the fifth. */
    void testReachingAStreamRefreshesTheBudget()
    {
        SessionIntents intents;
        intents.set(toPeer(), SessionIntents::Origin::User, epochA());

        for (int i = 0; i < 3; ++i) {
            QCOMPARE(intents.noteFailure(toPeer(), QStringLiteral("transport-failed")), SessionIntents::Recovery::RetryAfter);
        }
        intents.noteStreaming(toPeer());

        // Back to a full budget, and back to the shortest backoff.
        QCOMPARE(intents.noteFailure(toPeer(), QStringLiteral("transport-failed")), SessionIntents::Recovery::RetryAfter);
        QCOMPARE(intents.backoffMs(toPeer()), 1000);
    }

    void testFailureOnADirectionNobodyWantsIsNotRecovery()
    {
        SessionIntents intents;
        QCOMPARE(intents.noteFailure(toPeer(), QStringLiteral("transport-failed")), SessionIntents::Recovery::GiveUp);
    }

    /** One direction failing must not spend the other's budget. */
    void testBudgetsDoNotLeakBetweenDirections()
    {
        SessionIntents intents;
        intents.set(toPeer(), SessionIntents::Origin::User, epochA());
        intents.set(fromPeer(), SessionIntents::Origin::User, epochA());

        for (int i = 0; i < 4; ++i) {
            intents.noteFailure(toPeer(), QStringLiteral("transport-failed"));
        }
        QCOMPARE(intents.noteFailure(toPeer(), QStringLiteral("transport-failed")), SessionIntents::Recovery::GiveUp);

        QVERIFY(intents.isActive(fromPeer()));
        QCOMPARE(intents.noteFailure(fromPeer(), QStringLiteral("transport-failed")), SessionIntents::Recovery::RetryAfter);
        QCOMPARE(intents.backoffMs(fromPeer()), 1000);
    }

    /** Re-asking resets the budget: a user pressing start again is not attempt five. */
    void testSettingAnIntentAgainRefreshesTheBudget()
    {
        SessionIntents intents;
        intents.set(toPeer(), SessionIntents::Origin::User, epochA());
        intents.noteFailure(toPeer(), QStringLiteral("transport-failed"));
        intents.noteFailure(toPeer(), QStringLiteral("transport-failed"));

        intents.set(toPeer(), SessionIntents::Origin::User, epochA());
        QCOMPARE(intents.noteFailure(toPeer(), QStringLiteral("transport-failed")), SessionIntents::Recovery::RetryAfter);
        QCOMPARE(intents.backoffMs(toPeer()), 1000);
    }
};

QTEST_GUILESS_MAIN(TestSessionIntent)

#include "sessionintenttest.moc"
